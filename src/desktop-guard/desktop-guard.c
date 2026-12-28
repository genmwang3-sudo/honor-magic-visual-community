#define UNICODE
#define _UNICODE
#include <windows.h>
#include <shellapi.h>
#include <stdlib.h>
#include <wchar.h>
#include <stdio.h>
#include <objbase.h>
#include <dwmapi.h>
#include "../shared/desktop-show-intent.h"

/* One message wait, no polling. This process owns hiding/restoring the original
   list window and exits on adapter/host/Explorer exit or owned view destruction. */
#define MAGIC_LAYER_PHYSICAL_GEOMETRY 1
/* DWM frame bounds are physical while USER32 rectangles are virtualized for
   unaware callers. Initialize this geometry thread before any target queries;
   no foreign window or system scaling preference is changed. */
static int initialize_geometry_dpi(void) {
    DPI_AWARENESS_CONTEXT wanted=DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2;
    if(AreDpiAwarenessContextsEqual(GetThreadDpiAwarenessContext(),wanted))return 1;
    (void)SetProcessDpiAwarenessContext(wanted);
    if(!AreDpiAwarenessContextsEqual(GetThreadDpiAwarenessContext(),wanted)&&!SetThreadDpiAwarenessContext(wanted))return 0;
    return AreDpiAwarenessContextsEqual(GetThreadDpiAwarenessContext(),wanted)!=FALSE;
}
static const wchar_t *diagnostics;
static void trace_guard(const wchar_t *phase,int code,HWND view,DWORD host) {
    if(!diagnostics)return;
    HANDLE file=CreateFileW(diagnostics,FILE_APPEND_DATA,FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
    if(file==INVALID_HANDLE_VALUE)return;
    SYSTEMTIME now;GetSystemTime(&now);char line[512];DWORD owner=0;GetWindowThreadProcessId(view,&owner);
    int size=_snprintf_s(line,sizeof(line),_TRUNCATE,"%04u-%02u-%02uT%02u:%02u:%02u.%03uZ pid=%lu phase=%ls code=%d hwnd=%llu valid=%d visible=%d actualPid=%lu expectedPid=%lu error=%lu\r\n",now.wYear,now.wMonth,now.wDay,now.wHour,now.wMinute,now.wSecond,now.wMilliseconds,GetCurrentProcessId(),phase,code,(unsigned long long)(UINT_PTR)view,IsWindow(view),IsWindowVisible(view),owner,host,GetLastError());
    DWORD written;if(size>0)WriteFile(file,line,(DWORD)size,&written,NULL);CloseHandle(file);
}
static HWND original, views[64];
static HWND shownDesktopOwner;
static ULONGLONG consumedShowIntent[64];
static DWORD explorerPid, guardHostPid, threadId;
static int viewCount, originallyVisible, layerQueued;
/* A reveal is a generation, not an indefinitely sticky HWND. Records are only
   lifecycle witnesses; never write a cookie/style to a foreign application.
   Unknown instances and exhausted budgets retain the foreground-only fallback. */
#define LAYER_WINDOW_LIMIT 128
static struct LayerWindowRecord {
    HWND window;
    DWORD pid,tid;
    ULONGLONG seededAt,minimizeAt;
    FILETIME processCreated;
    ULONGLONG reveal;
    int pending;
} layerWindowRecords[LAYER_WINDOW_LIMIT];
static ULONGLONG revealGeneration, revealSerial, revealMarkers[64];
static ULONGLONG revealStartedAt, lastApplicationReturnAt;
static int requireNewShowIntent;
static int lifecycleSeedBudget;
/* WinEvent timestamps use the low DWORD of uptime. Expand relative to the
   receive clock; never compare a decades-old seed using signed DWORD deltas.
   Future/ambiguous events fail closed without periodic timers or reseeding. */
static int event_uptime(DWORD eventTime,ULONGLONG *at) {
    ULONGLONG now=GetTickCount64();DWORD age=(DWORD)((DWORD)now-eventTime);
    if(!eventTime||age>0x7fffffffu||now<age)return 0;
    *at=now-age;return 1;
}
static void end_reveal(ULONGLONG at) {
    shownDesktopOwner=NULL;revealGeneration=0;revealStartedAt=0;
    lastApplicationReturnAt=at;requireNewShowIntent=1;
    for(int i=0;i<LAYER_WINDOW_LIMIT;i++){
        layerWindowRecords[i].reveal=0;
        layerWindowRecords[i].pending=0;
    }
}
static struct LayerWindowRecord *tracked_window(HWND window) {
    for(int i=0;i<LAYER_WINDOW_LIMIT;i++)if(layerWindowRecords[i].window==window)return &layerWindowRecords[i];
    return NULL;
}
static void forget_window(HWND window) {
    struct LayerWindowRecord *record=tracked_window(window);
    if(record)ZeroMemory(record,sizeof(*record));
}
static int restore_kind(HWND window) {
    DWORD pid=0;wchar_t cls[80];
    GetWindowThreadProcessId(window,&pid);
    if(!pid||pid==guardHostPid||GetAncestor(window,GA_ROOT)!=window||
       (GetWindowLongPtrW(window,GWL_STYLE)&WS_DISABLED)||
       (GetWindowLongPtrW(window,GWL_EXSTYLE)&(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW)))return 0;
    return GetClassNameW(window,cls,80)&&wcscmp(cls,L"Progman")&&wcscmp(cls,L"WorkerW")&&
        wcscmp(cls,L"Shell_TrayWnd")&&wcscmp(cls,L"Shell_SecondaryTrayWnd");
}
static int read_process_created(DWORD pid,FILETIME *created) {
    HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
    FILETIME exit,kernel,user;int ok=process&&GetProcessTimes(process,created,&exit,&kernel,&user);
    if(process)CloseHandle(process);return ok;
}
static int tracked_identity(struct LayerWindowRecord *record,int processIdentity) {
    DWORD pid=0;FILETIME created;
    if(!record||!record->window||!IsWindow(record->window)||
       GetWindowThreadProcessId(record->window,&pid)!=record->tid||pid!=record->pid)return 0;
    return !processIdentity||(read_process_created(pid,&created)&&
        CompareFileTime(&created,&record->processCreated)==0);
}
static void remember_window(HWND window,ULONGLONG at) {
    if(tracked_window(window)||(!IsWindowVisible(window)&&!IsIconic(window))||!restore_kind(window))return;
    for(int i=0;i<LAYER_WINDOW_LIMIT;i++)if(!layerWindowRecords[i].window){
        struct LayerWindowRecord record={0};record.window=window;record.seededAt=at;
        record.tid=GetWindowThreadProcessId(window,&record.pid);
        if(!record.tid||!read_process_created(record.pid,&record.processCreated))return;
        layerWindowRecords[i]=record;return;
    }
}
static BOOL CALLBACK seed_lifecycle(HWND window,LPARAM context) {
    (void)context;if(--lifecycleSeedBudget<0)return FALSE;
    remember_window(window,GetTickCount64());return TRUE;
}
static void begin_reveal(HWND owner,ULONGLONG at) {
    shownDesktopOwner=owner;requireNewShowIntent=0;revealGeneration=++revealSerial;
    if(!revealGeneration)revealGeneration=++revealSerial;
    revealStartedAt=at;
    for(int i=0;i<viewCount;i++)revealMarkers[i]=MagicDesktopShowRead(views[i]);
    for(int i=0;i<LAYER_WINDOW_LIMIT;i++){
        struct LayerWindowRecord *record=&layerWindowRecords[i];
        record->reveal=0;record->pending=0;
        if(tracked_identity(record,0)&&
           (IsIconic(record->window)||(record->minimizeAt&&
             record->minimizeAt<=at&&at-record->minimizeAt<=1000u)))
            record->reveal=revealGeneration;
    }
}

#define CHECK_LAYER (WM_APP+1)
static void queue_layer(void) {
    if(!layerQueued){layerQueued=1;if(!PostThreadMessageW(threadId,CHECK_LAYER,0,0))layerQueued=0;}
}
/* Owned top-level surfaces preserve DWM alpha and Show Desktop, but Explorer
   activation can raise an owned group. Correct only an actual inversion, on
   window events; never activate or restack an application window. Let Windows
   lower the verified Explorer owner with its owned surfaces, so the surfaces
   cannot be stranded below the native desktop. */
/* Do not use WS_CAPTION as an application identity: borderless games and
   custom frames have no caption. Ignore noninteractive overlays and desktops. */
static int current_foreground_family(HWND window,HWND foreground) {
    HWND familyChain[16],owners[16];DWORD threads[16],pid=0,foregroundPid=0;
    GetWindowThreadProcessId(window,&pid);GetWindowThreadProcessId(foreground,&foregroundPid);
    if(!foreground||pid!=foregroundPid||foreground!=GetAncestor(GetForegroundWindow(),GA_ROOT))return 0;
    HWND current=window;
    for(int i=0;current&&i<16;i++){
        for(int j=0;j<i;j++)if(familyChain[j]==current)return 0;
        DWORD currentPid=0;threads[i]=GetWindowThreadProcessId(current,&currentPid);
        if(!threads[i]||currentPid!=pid)return 0;
        familyChain[i]=current;owners[i]=GetWindow(current,GW_OWNER);
        if(current==foreground){
            for(int j=0;j<=i;j++){
                DWORD samePid=0;
                if(GetWindowThreadProcessId(familyChain[j],&samePid)!=threads[j]||samePid!=pid||
                   GetWindow(familyChain[j],GW_OWNER)!=owners[j])return 0;
            }
            return 1;
        }
        current=owners[i];
    }
    return 0;
}
static int application_window(HWND hwnd,HWND foreground) {
    DWORD pid=0,cloaked=0;wchar_t cls[80];
    GetWindowThreadProcessId(hwnd,&pid);
    if(!pid||pid==guardHostPid||!IsWindowVisible(hwnd)||IsIconic(hwnd)||GetAncestor(hwnd,GA_ROOT)!=hwnd)return 0;
    if(SUCCEEDED(DwmGetWindowAttribute(hwnd,DWMWA_CLOAKED,&cloaked,sizeof(cloaked)))&&cloaked)return 0;
    LONG_PTR ex=GetWindowLongPtrW(hwnd,GWL_EXSTYLE);
    /* NOACTIVATE is a default mouse-activation policy, not proof that a window
       cannot be explicitly foreground. Keep background overlays excluded; only
       the verified current, enabled foreground root can end the reveal latch. */
    if((ex&WS_EX_NOACTIVATE)&&
        ((GetWindowLongPtrW(hwnd,GWL_STYLE)&WS_DISABLED)||!current_foreground_family(hwnd,foreground)))return 0;
    if((ex&WS_EX_TOOLWINDOW)&&!current_foreground_family(hwnd,foreground))return 0;
    if(GetClassNameW(hwnd,cls,80)&&(!wcscmp(cls,L"Progman")||!wcscmp(cls,L"WorkerW")||
        !wcscmp(cls,L"Shell_TrayWnd")||!wcscmp(cls,L"Shell_SecondaryTrayWnd")))return 0;
    return 1;
}
static int desktop_view(HWND hwnd,HWND owner) {
    for(int i=0;i<viewCount;i++)if(hwnd==views[i]) {
        DWORD pid=0;GetWindowThreadProcessId(hwnd,&pid);
        return pid==guardHostPid&&GetParent(hwnd)==owner;
    }
    return 0;
}
static int explorer_taskbar(HWND hwnd) {
    DWORD pid=0;wchar_t cls[80];
    GetWindowThreadProcessId(hwnd,&pid);
    return pid==explorerPid&&GetClassNameW(hwnd,cls,80)&&
        (!wcscmp(cls,L"Shell_TrayWnd")||!wcscmp(cls,L"Shell_SecondaryTrayWnd"));
}
/* Win+D raises Explorer's desktop over windows without WS_MINIMIZEBOX. That
   ordering is intentional, not an inversion. Remember only a foreground
   transition to our verified Explorer owner; clicking a Magic desktop alone
   must not suppress the late Settings/uncloak repair. No shortcut interception,
   game messages, timer or foreground stealing is needed. */
static void observe_desktop_foreground(HWND foreground) {
    HWND desktopOwner=GetAncestor(original,GA_ROOT);
    DWORD pid=0;GetWindowThreadProcessId(desktopOwner,&pid);
    if(!desktopOwner||pid!=explorerPid){shownDesktopOwner=NULL;return;}
    HWND shell=GetShellWindow();DWORD shellPid=0;GetWindowThreadProcessId(shell,&shellPid);
    if(foreground==desktopOwner||(shell&&foreground==shell&&shellPid==explorerPid)){
        if(!requireNewShowIntent&&shownDesktopOwner!=desktopOwner)begin_reveal(desktopOwner,GetTickCount64());return;
    }
    /* WinEvent delivery can trail the next reveal. An old application event
       must not consume a newer marker after foreground is already our view. */
    if(application_window(foreground,foreground)&&
       foreground==GetAncestor(GetForegroundWindow(),GA_ROOT)){
        /* An explicit return to an application ends the whole reveal. Consume
           all group markers, including ones received while it was latched. */
        for(int i=0;i<viewCount;i++)consumedShowIntent[i]=MagicDesktopShowRead(views[i]);
        /* Idle app snapshots must not advance an end barrier: the next real
           Shell transition can legitimately share this coarse system tick. */
        if(shownDesktopOwner)end_reveal(GetTickCount64());
    }
}
static int fullscreen_behind_desktop(HWND window,RECT bounds) {
    if(GetWindowLongPtrW(window,GWL_STYLE)&WS_MINIMIZEBOX)return 0;
    MONITORINFO display={sizeof(display)};
    HMONITOR monitor=MonitorFromWindow(window,MONITOR_DEFAULTTONULL);
    if(!monitor||!GetMonitorInfoW(monitor,&display))return 0;
    RECT screen=display.rcMonitor;
    RECT visible;
    if(SUCCEEDED(DwmGetWindowAttribute(window,DWMWA_EXTENDED_FRAME_BOUNDS,&visible,sizeof(visible)))&&!IsRectEmpty(&visible))
        bounds=visible;
    /* Use physical monitor edges, excluding ordinary maximized and spanning windows. */
    return labs(bounds.left-screen.left)<=2&&labs(bounds.top-screen.top)<=2&&
           labs(bounds.right-screen.right)<=2&&labs(bounds.bottom-screen.bottom)<=2;
}
static int show_intent_view(HWND view,HWND owner) {
    wchar_t cls[80];DWORD pid=0;GetWindowThreadProcessId(view,&pid);
    return pid==guardHostPid&&GetParent(view)==owner&&IsWindowVisible(view)&&!IsIconic(view)&&
        GetClassNameW(view,cls,80)&&!wcscmp(cls,L"MagicCompositionTrialWindow");
}
static int fresh_group_show_intent(HWND owner) {
    ULONGLONG now=MagicDesktopShowNow();
    for(int i=0;i<viewCount;i++){
        if(!show_intent_view(views[i],owner))continue;
        ULONGLONG epoch=MagicDesktopShowRead(views[i]);
        if(epoch!=consumedShowIntent[i]&&MagicDesktopShowFresh(epoch,now))return 1;
    }
    return 0;
}
static void consume_group_show_intent(void) {
    for(int i=0;i<viewCount;i++)consumedShowIntent[i]=MagicDesktopShowRead(views[i]);
}
static int lower_surfaces(void) {
    HWND desktopOwner=GetAncestor(original,GA_ROOT);
    HWND foreground=GetAncestor(GetForegroundWindow(),GA_ROOT);
    if(!desktopOwner)return 0;
    for(int i=0;i<viewCount;i++) {
        DWORD pid=0;GetWindowThreadProcessId(views[i],&pid);
        if(!IsWindow(views[i])||pid!=guardHostPid||GetParent(views[i])!=desktopOwner)return 0;
    }
    observe_desktop_foreground(foreground);
    if(shownDesktopOwner==desktopOwner){
        /* Read a new own-window generation before any pending old restore. A
           pointer clear is not an exit signal: clicking desktop may keep it shown. */
        int newer=0;
        for(int i=0;i<viewCount;i++){
            if(!show_intent_view(views[i],desktopOwner))continue;
            ULONGLONG marker=MagicDesktopShowRead(views[i]);
            if(marker!=revealMarkers[i]&&marker&&MagicDesktopShowFresh(marker,MagicDesktopShowNow()))newer=1;
        }
        if(!revealGeneration||newer)begin_reveal(desktopOwner,GetTickCount64());
        for(int i=0;i<LAYER_WINDOW_LIMIT;i++){
            struct LayerWindowRecord *record=&layerWindowRecords[i];
            if(record->reveal!=revealGeneration||!record->pending||
               !tracked_identity(record,1)||!restore_kind(record->window)||
               !application_window(record->window,foreground))continue;
            RECT restored,overlap;int covered=0;
            if(!GetWindowRect(record->window,&restored))continue;
            for(int j=0;j<viewCount;j++){
                RECT surface;
                if(IsWindowVisible(views[j])&&GetWindowRect(views[j],&surface)&&IntersectRect(&overlap,&surface,&restored)){covered=1;break;}
            }
            if(covered){consume_group_show_intent();end_reveal(GetTickCount64());break;}
        }
        if(shownDesktopOwner==desktopOwner)return 1;
    }
    DWORD ownerPid=0;GetWindowThreadProcessId(desktopOwner,&ownerPid);
    int canObserveShow=ownerPid==explorerPid&&
        (!foreground||desktop_view(foreground,desktopOwner)||explorer_taskbar(foreground));
    int directIntent=canObserveShow&&fresh_group_show_intent(desktopOwner);
    HWND lower=NULL;
    /* A changing GetWindow chain can cycle. One shared budget bounds the entire
       event, including multimonitor views; partial scans never prove absence.
       No calls into a game's window procedure, activation or periodic polling. */
    int remaining=2048;
    for(int i=0;i<viewCount;i++) {
        HWND view=views[i],seen[2048];int count=0,ownerBelow=0,firstOverlap=0,directFullscreen=0;
        RECT surface;if(!GetWindowRect(view,&surface))continue;
        HWND below=GetWindow(view,GW_HWNDNEXT);
        for(;below;below=GetWindow(below,GW_HWNDNEXT)) {
            if(--remaining<0)return 1;
            for(int j=0;j<count;j++)if(seen[j]==below)return 1;
            seen[count++]=below;
            if(below==desktopOwner){
                ownerBelow=1;
                /* Shell can promote only the renderer views while its Explorer
                   owner stays below the game. A fresh non-pointer request from
                   this exact renderer/owner group, plus the complete prefix
                   view -> first strict fullscreen -> owner, proves the bounded
                   intent; foreground on its other display is allowed. */
                if(directIntent&&directFullscreen){
                    consume_group_show_intent();begin_reveal(desktopOwner,GetTickCount64());
                    trace_guard(L"show-desktop-direct-intent",0,view,guardHostPid);return 1;
                }
                continue;
            }
            if(!application_window(below,foreground))continue;
            RECT rect,overlap;
            if(!GetWindowRect(below,&rect)||!IntersectRect(&overlap,&surface,&rect))continue;
            if(!firstOverlap){
                firstOverlap=1;
                directFullscreen=!ownerBelow&&directIntent&&show_intent_view(view,desktopOwner)&&fullscreen_behind_desktop(below,rect)&&
                    MonitorFromWindow(view,MONITOR_DEFAULTTONULL)==MonitorFromWindow(below,MONITOR_DEFAULTTONULL);
            }
            /* Explorer can raise its desktop before its foreground event is
               delivered, with a Magic view or the taskbar already focused.
               The verified owner above a full-screen, non-minimizable app is
               evidence of Show Desktop even without that foreground event. */
            if(!requireNewShowIntent&&canObserveShow&&ownerBelow&&fullscreen_behind_desktop(below,rect)){
                begin_reveal(desktopOwner,GetTickCount64());
                trace_guard(L"show-desktop-order",0,view,guardHostPid);
                return 1;
            }
            if(!lower)lower=view;
            if(!canObserveShow)break;
        }
        if(!lower&&!below&&!ownerBelow)lower=view;
        if(lower&&!canObserveShow)break;
    }
    /* Queue only our verified surface's owned group. ASYNC avoids blocking
       the guard on a stalled renderer and keeps the owner with its views. */
    if(lower&&!SetWindowPos(lower,HWND_BOTTOM,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_ASYNCWINDOWPOS))
        trace_guard(L"layer-deferred",0,lower,guardHostPid);
    return 1;
}
static int same_time(HANDLE process, unsigned long long expected) {
    FILETIME created,exit,kernel,user;
    if(!GetProcessTimes(process,&created,&exit,&kernel,&user)) return 0;
    return (((unsigned long long)created.dwHighDateTime<<32)|created.dwLowDateTime)==expected;
}
static int original_valid(void) {
    wchar_t cls[80],path[32768],expected[32768]; DWORD pid=0,size=32768;
    if(!IsWindow(original)||!GetClassNameW(original,cls,80)||wcscmp(cls,L"SysListView32")) return 0;
    HWND parent=GetParent(original);
    if(!parent||!GetClassNameW(parent,cls,80)||wcscmp(cls,L"SHELLDLL_DefView")) return 0;
    GetWindowThreadProcessId(original,&pid); if(pid!=explorerPid) return 0;
    HANDLE p=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid); if(!p) return 0;
    int ok=QueryFullProcessImageNameW(p,0,path,&size); CloseHandle(p);
    if(!ok||!GetWindowsDirectoryW(expected,32750)) return 0;
    wcscat_s(expected,32768,L"\\explorer.exe");
    return !_wcsicmp(path,expected);
}
static void restore(void) {
    for(int i=0;i<viewCount;i++) {DWORD pid=0;GetWindowThreadProcessId(views[i],&pid);if(pid==guardHostPid&&IsWindow(views[i]))ShowWindow(views[i],SW_HIDE);}
    if(original_valid()) ShowWindow(original,originallyVisible?SW_SHOWNA:SW_HIDE);
}
static void CALLBACK changed(HWINEVENTHOOK hook,DWORD event,HWND hwnd,LONG object,LONG child,DWORD eventThread,DWORD time) {
    (void)hook;(void)eventThread;ULONGLONG eventAt=0;int knownTime=event_uptime(time,&eventAt);
    /* Lifetime invalidation must precede visibility/application filtering. A
       destroyed HWND may already be invalid or reused when this callback runs. */
    if((event==EVENT_OBJECT_CREATE||event==EVENT_OBJECT_DESTROY)&&object==OBJID_WINDOW&&child==CHILDID_SELF){
        forget_window(hwnd);
        if(event==EVENT_OBJECT_CREATE)remember_window(hwnd,GetTickCount64());
    }
    if(event==EVENT_SYSTEM_MINIMIZESTART||event==EVENT_SYSTEM_MINIMIZEEND){
        struct LayerWindowRecord *record=tracked_window(hwnd);
        if(!record||!knownTime||eventAt<=record->seededAt||!tracked_identity(record,1))return;
        if(event==EVENT_SYSTEM_MINIMIZESTART){
            record->minimizeAt=eventAt;record->pending=0;
            record->reveal=shownDesktopOwner&&eventAt>revealStartedAt?revealGeneration:0;
        }else if(shownDesktopOwner&&record->reveal==revealGeneration&&eventAt>revealStartedAt){
            record->pending=1;
        }
        queue_layer();return;
    }
    if(event==EVENT_SYSTEM_FOREGROUND){
        HWND owner=GetAncestor(original,GA_ROOT),shell=GetShellWindow();
        if(hwnd==owner||hwnd==shell){
            if(requireNewShowIntent&&(!knownTime||eventAt<=lastApplicationReturnAt))return;
            requireNewShowIntent=0;
        }
        /* Capture the transition before the coalesced check: focus may already
           have moved from Explorer to one of our desktop views by then. */
        observe_desktop_foreground(GetAncestor(hwnd,GA_ROOT));queue_layer();return;
    }
    /* Top-level Z-order changes are reported on the desktop's CLIENT object,
       not necessarily on either reordered window. Settings can activate while
       still cloaked and be reordered again after its frame is revealed. */
    if(event==EVENT_OBJECT_REORDER&&hwnd==GetDesktopWindow()&&object==OBJID_CLIENT&&child==CHILDID_SELF){queue_layer();return;}
    if(object!=OBJID_WINDOW||child!=CHILDID_SELF)return;
    for(int i=0;i<viewCount;i++)if(hwnd==views[i]){
        if(event==EVENT_OBJECT_DESTROY){trace_guard(L"window-destroyed",0,hwnd,guardHostPid);PostThreadMessageW(threadId,WM_QUIT,0,0);}
        else if(event==EVENT_OBJECT_REORDER||event==EVENT_OBJECT_SHOW)queue_layer();
        return;
    }
    if(event==EVENT_OBJECT_SHOW||event==EVENT_OBJECT_REORDER||event==EVENT_OBJECT_UNCLOAKED){
        if(event==EVENT_OBJECT_SHOW)remember_window(hwnd,GetTickCount64());
        if(hwnd==GetAncestor(original,GA_ROOT)){queue_layer();return;}
        if(application_window(hwnd,GetAncestor(GetForegroundWindow(),GA_ROOT)))queue_layer();
    }
}
/* Session notification lease: a second instance of this existing tiny guard
   waits on process handles. No timer, hooks, notification deletion or registry policy. */
typedef struct QuietSettings QuietSettings;
typedef struct QuietVtable {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(QuietSettings*,REFIID,void**);
    ULONG (STDMETHODCALLTYPE *AddRef)(QuietSettings*);
    ULONG (STDMETHODCALLTYPE *Release)(QuietSettings*);
    HRESULT (STDMETHODCALLTYPE *GetProfile)(QuietSettings*,LPWSTR*);
    HRESULT (STDMETHODCALLTYPE *SetProfile)(QuietSettings*,LPCWSTR);
} QuietVtable;
struct QuietSettings { const QuietVtable *lpVtbl; };
static const GUID quietClass={0xf53321fa,0x34f8,0x4b7f,{0xb9,0xa3,0x36,0x18,0x77,0xcb,0x94,0xcf}};
static const GUID quietInterface={0x6bff4732,0x81ec,0x4ffb,{0xae,0x67,0xb6,0xc1,0xbc,0x29,0x63,0x1f}};
static const wchar_t quietProfile[]=L"Microsoft.QuietHoursProfile.AlarmsOnly";
static int notification_guard(int argc,LPWSTR *argv) {
    if(argc!=9)return 20;
    HANDLE waits[3]={OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,(DWORD)wcstoul(argv[2],NULL,10)),
        OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,(DWORD)wcstoul(argv[4],NULL,10)),
        OpenEventW(SYNCHRONIZE,FALSE,argv[6])};
    HANDLE ready=OpenEventW(EVENT_MODIFY_STATE,FALSE,argv[7]);
    int valid=waits[0]&&waits[1]&&waits[2]&&ready&&
        same_time(waits[0],_wcstoui64(argv[3],NULL,10))&&same_time(waits[1],_wcstoui64(argv[5],NULL,10));
    int result=21;
    HRESULT initialized=CoInitializeEx(NULL,COINIT_APARTMENTTHREADED);
    QuietSettings *settings=NULL;
    if(valid&&SUCCEEDED(initialized)&&SUCCEEDED(CoCreateInstance(&quietClass,NULL,
        CLSCTX_INPROC_SERVER|CLSCTX_LOCAL_SERVER,&quietInterface,(void**)&settings))) {
        LPWSTR before=NULL;
        HRESULT hr=settings->lpVtbl->GetProfile(settings,&before);
        int matches=SUCCEEDED(hr)&&before&&!wcscmp(before,argv[8]);
        CoTaskMemFree(before);
        if(matches&&WaitForMultipleObjects(3,waits,FALSE,0)==WAIT_TIMEOUT&&
            SUCCEEDED(settings->lpVtbl->SetProfile(settings,quietProfile))) {
            SetEvent(ready);
            WaitForMultipleObjects(3,waits,FALSE,INFINITE);
            LPWSTR current=NULL;result=22;
            if(SUCCEEDED(settings->lpVtbl->GetProfile(settings,&current))) {
                /* A later explicit user change wins over our temporary choice. */
                result=current&&!wcscmp(current,quietProfile)?
                    (SUCCEEDED(settings->lpVtbl->SetProfile(settings,argv[8]))?0:23):0;
            }
            CoTaskMemFree(current);
        }
        settings->lpVtbl->Release(settings);
    }
    if(SUCCEEDED(initialized))CoUninitialize();
    if(ready)CloseHandle(ready);
    for(int i=0;i<3;i++)if(waits[i])CloseHandle(waits[i]);
    return result;
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE previous,PWSTR command,int show) {
    (void)instance;(void)previous;(void)command;(void)show;
    int argc=0; LPWSTR *argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    if(argv&&argc>1&&!wcscmp(argv[1],L"--notifications")){int result=notification_guard(argc,argv);LocalFree(argv);return result;}
    if(!initialize_geometry_dpi()){if(argv)LocalFree(argv);return 27;}
    if(argv&&argc==2&&!wcscmp(argv[1],L"--geometry-context-check")){
        fputs("{\"allPass\":true,\"perMonitorV2\":true,\"takeoverStarted\":false,\"hooksInstalled\":false}\n",stdout);
        LocalFree(argv);return 0;
    }
    if(argv&&argc>3&&!wcscmp(argv[argc-2],L"--diagnostics")){diagnostics=argv[argc-1];argc-=2;}
    int validateOnly=argv&&argc>1&&!wcscmp(argv[argc-1],L"--validate-only");if(validateOnly)argc--;
    if(!argv||argc<12) {if(argv)LocalFree(argv);return 2;}
    DWORD adapter=(DWORD)wcstoul(argv[1],NULL,10),host=(DWORD)wcstoul(argv[3],NULL,10);
    guardHostPid=host;
    explorerPid=(DWORD)wcstoul(argv[5],NULL,10);
    original=(HWND)(UINT_PTR)_wcstoui64(argv[7],NULL,10);
    originallyVisible=wcstol(argv[8],NULL,10)==1;
    viewCount=argc-11; if(viewCount<1||viewCount>64){LocalFree(argv);return 2;}
    HANDLE processes[4]={OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,adapter),OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,host),OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,explorerPid),OpenEventW(SYNCHRONIZE,FALSE,argv[9])};
    HANDLE ready=OpenEventW(EVENT_MODIFY_STATE,FALSE,argv[10]);
    int valid=ready&&processes[0]&&processes[1]&&processes[2]&&processes[3]&&adapter!=host&&host!=explorerPid;
    int failure=3;
    if(valid){failure=4;valid=same_time(processes[0],_wcstoui64(argv[2],NULL,10))&&same_time(processes[1],_wcstoui64(argv[4],NULL,10))&&same_time(processes[2],_wcstoui64(argv[6],NULL,10));}
    if(valid){failure=5;valid=original_valid();}
    for(int i=0;i<viewCount&&valid;i++) {
        views[i]=(HWND)(UINT_PTR)_wcstoui64(argv[11+i],NULL,10);DWORD pid=0;
        GetWindowThreadProcessId(views[i],&pid);
        if(validateOnly){wchar_t cls[80]=L"";GetClassNameW(GetParent(views[i]),cls,80);fwprintf(stdout,L"view=%llu parent=%llu expected=%llu class=%ls style=%llx visible=%d\n",(unsigned long long)(UINT_PTR)views[i],(unsigned long long)(UINT_PTR)GetParent(views[i]),(unsigned long long)(UINT_PTR)((GetWindowLongPtrW(views[i],GWL_STYLE)&WS_CHILD)?GetParent(original):GetAncestor(original,GA_ROOT)),cls,(unsigned long long)GetWindowLongPtrW(views[i],GWL_STYLE),IsWindowVisible(views[i]));fflush(stdout);}
        HWND expectedParent=(GetWindowLongPtrW(views[i],GWL_STYLE)&WS_CHILD)?GetParent(original):GetAncestor(original,GA_ROOT);
        DWORD ownerPid=0;GetWindowThreadProcessId(expectedParent,&ownerPid);
        trace_guard(L"validate-window",0,views[i],host);
        failure=60;valid=IsWindow(views[i]);
        if(valid){failure=61;valid=IsWindowVisible(views[i]);}
        if(valid){failure=62;valid=pid==host;}
        if(valid){failure=63;valid=ownerPid==explorerPid&&GetParent(views[i])==expectedParent;}
    }
    threadId=GetCurrentThreadId(); MSG message; PeekMessageW(&message,NULL,0,0,PM_NOREMOVE);
    HWINEVENTHOOK hook=NULL,foregroundHook=NULL,orderHook=NULL,revealHook=NULL,lifecycleHook=NULL,minimizeHook=NULL;
    if(valid) {failure=7;hook=SetWinEventHook(EVENT_OBJECT_DESTROY,EVENT_OBJECT_REORDER,NULL,changed,host,0,WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS);valid=hook!=NULL;}
    if(!validateOnly&&valid){
        failure=8;foregroundHook=SetWinEventHook(EVENT_SYSTEM_FOREGROUND,EVENT_SYSTEM_FOREGROUND,NULL,changed,0,0,WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS);
        /* Cross-process app frames and desktop-container reorder notifications
           are required even without a new foreground transition. Coalesce them
           into a check, then lower only our verified surfaces on an inversion.
           No timer, foreground activation, or foreign-window restacking. */
        orderHook=SetWinEventHook(EVENT_OBJECT_SHOW,EVENT_OBJECT_REORDER,NULL,changed,0,0,WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS);
        revealHook=SetWinEventHook(EVENT_OBJECT_UNCLOAKED,EVENT_OBJECT_UNCLOAKED,NULL,changed,0,0,WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS);
        lifecycleHook=SetWinEventHook(EVENT_OBJECT_CREATE,EVENT_OBJECT_DESTROY,NULL,changed,0,0,WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS);
        minimizeHook=SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART,EVENT_SYSTEM_MINIMIZEEND,NULL,changed,0,0,WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS);
        lifecycleSeedBudget=2048;EnumWindows(seed_lifecycle,0);
        valid=foregroundHook&&orderHook&&revealHook&&lifecycleHook&&minimizeHook&&lower_surfaces();
    }
    if(!validateOnly&&valid&&WaitForMultipleObjects(4,processes,FALSE,0)==WAIT_TIMEOUT) {
        ShowWindow(original,SW_HIDE);
        if(!IsWindowVisible(original)) {
            trace_guard(L"ready",0,views[0],host);SetEvent(ready);
            for(;;) {
                DWORD result=MsgWaitForMultipleObjects(4,processes,FALSE,INFINITE,QS_ALLINPUT);
                if(result!=WAIT_OBJECT_0+4){trace_guard(L"wait-ended",(int)result,views[0],host);break;}
                int quit=0;while(PeekMessageW(&message,NULL,0,0,PM_REMOVE)){if(message.message==WM_QUIT){quit=1;break;}if(message.message==CHECK_LAYER){layerQueued=0;if(!lower_surfaces()){trace_guard(L"layer-invalid",0,views[0],host);quit=1;break;}continue;}TranslateMessage(&message);DispatchMessageW(&message);}
                if(quit)break;
            }
        }
        restore();
    }
    if(hook)UnhookWinEvent(hook);
    if(foregroundHook)UnhookWinEvent(foregroundHook);
    if(orderHook)UnhookWinEvent(orderHook);
    if(revealHook)UnhookWinEvent(revealHook);
    if(lifecycleHook)UnhookWinEvent(lifecycleHook);
    if(minimizeHook)UnhookWinEvent(minimizeHook);
    if(ready)CloseHandle(ready);
    for(int i=0;i<4;i++)if(processes[i])CloseHandle(processes[i]);
    trace_guard(L"exit",valid?0:failure,viewCount?views[0]:NULL,host);
    LocalFree(argv);return valid?0:failure;
}
