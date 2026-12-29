#pragma once
#include "native-window-motion.h"
#include <future>
#if defined(_M_X64) && !defined(_M_ARM64EC)
#include <emmintrin.h>
#endif

// Observe caption actions without swallowing or replaying input. Capture off
// the input and UI threads, then suppress DWM only for a verified release and
// start the matching effect only after the real window changes state.
#include <cstring>
#include "native-window-state-motion.h"
#include "native-window-motion-r1.h"

namespace NativeWindowClose {
inline constexpr unsigned DurationMs=400,ConfirmMs=400,ClickMs=1000;
inline constexpr unsigned FrameAgeMs=1200,HoverMessageMs=16;
inline constexpr size_t FrameLimit=8*1024*1024;
inline float Clamp(float p){return std::clamp(p,0.f,1.f);}
inline float Height(float p){return std::max(.0025f,std::pow(1-Clamp(p),6.f));}
inline float Content(float p){return Clamp(1-(p-.14f)/.38f);}
inline float Opacity(float p){return p<=.5f?1:Clamp(2-2*p);}
inline float Line(float p){return Clamp((p-.58f)/.2f)*Clamp((1-p)/.14f)*Opacity(p);}
inline bool ReleaseMatches(RECT const &button,POINT down,POINT up,DWORD elapsed){
    return elapsed<=ClickMs&&PtInRect(&button,down)&&PtInRect(&button,up);
}
inline bool Recent(DWORD from,DWORD to,DWORD limit){return static_cast<DWORD>(to-from)<=limit;}
enum class Action { Close, Minimize };
struct Frame {
    HWND source=nullptr,topmostBehind=nullptr;DWORD pid=0;RECT rect{},windowRect{},sourceBounds{},button{},placement{};POINT down{};
    NativeWindowMotion::WindowIdentity identity;
    Action action=Action::Close;
    bool accessibleButton=false,topmost=false,clientHint=false,zoomed=false;
    UINT width=0,height=0;float radius=0;std::vector<BYTE> pixels;
    bool shellOverlap=false,completeWindow=false,windowSurface=false;
};
inline bool SameWindow(HWND source,DWORD pid){DWORD current=0;return IsWindow(source)&&GetWindowThreadProcessId(source,&current)&&current==pid;}
inline bool Alive(Frame const &f){DWORD pid=0;GetWindowThreadProcessId(f.source,&pid);return pid==f.pid&&IsWindowVisible(f.source)&&!IsIconic(f.source);}
inline bool CaptionArea(RECT const &r,POINT point,float dpi,bool approach=false){
    return PtInRect(&r,point)&&point.x>=r.right-static_cast<LONG>(244*dpi)&&point.y<=r.top+static_cast<LONG>((approach?96:64)*dpi);
}
inline bool CaptionWarmCandidate(RECT const &bounds,POINT point,float dpi,bool maximizedApproach){
    auto inset=bounds.right-point.x;
    // Keep the existing maximized approach. Restrict other speculative
    // reads to the minimize corridor, away from close and tab controls.
    return dpi>0&&CaptionArea(bounds,point,dpi,true)&&inset>48*dpi&&
        (maximizedApproach||(inset>=80*dpi&&inset<=176*dpi&&point.y<=bounds.top+72*dpi));
}
inline bool NearCaptionButton(RECT button,POINT point,float dpi){
    int ahead=static_cast<int>(48*dpi);
    InflateRect(&button,ahead,ahead);
    return PtInRect(&button,point)!=FALSE;
}
// Keep a warmed hit while approaching from below. A broad horizontal
// margin would also keep the wrong job while crossing adjacent buttons.
inline bool KeepCaptionProbe(Frame const &frame,POINT point,float dpi){
    RECT area=frame.button;
    InflateRect(&area,static_cast<int>(8*dpi),static_cast<int>(48*dpi));
    return PtInRect(&area,point)!=FALSE;
}
inline bool CloseIdentity(std::wstring const &id,std::wstring const &name){
    auto lower=[](std::wstring value){for(auto &c:value)if(c>=L'A'&&c<=L'Z')c=static_cast<wchar_t>(c+(L'a'-L'A'));return value;};
    std::wstring key=lower(id),caption=lower(name);
    for(auto v:{L"close",L"closebutton",L"closewindow",L"windowclosebutton",L"part_closebutton"})if(key==v)return true;
    for(auto v:{L"close",L"close window",L"关闭",L"關閉",L"关闭窗口",L"關閉視窗"})if(caption==v)return true;
    return caption.ends_with(L')')&&(caption.starts_with(L"close (")||caption.starts_with(L"close window (")||caption.starts_with(L"关闭 (")||caption.starts_with(L"关闭窗口 ("));
}
inline bool MinimizeIdentity(std::wstring const &id,std::wstring const &name){
    auto matches=[](std::wstring const &value,std::initializer_list<wchar_t const*> options){
        return std::any_of(options.begin(),options.end(),[&](auto option){return _wcsicmp(value.c_str(),option)==0;});
    };
    return matches(id,{L"Minimize",L"MinimizeButton",L"MinimizeWindow",L"WindowMinimizeButton",L"PART_MinimizeButton",L"minimize-button"})||
        matches(name,{L"Minimize",L"Minimize window",L"最小化",L"最小化窗口",L"最小化視窗"});
}
// Called only from the short-lived MTA preparation thread. No Invoke(), UIA
// subscriptions, input injection or position-only guessing of client buttons.
inline bool AccessibleCaption(Frame &f,bool allowMinimize,bool preferMinimize=false){
    com_ptr<IUIAutomation2> automation;
    if(FAILED(CoCreateInstance(__uuidof(CUIAutomation8),nullptr,CLSCTX_INPROC_SERVER,__uuidof(IUIAutomation2),automation.put_void())))return false;
    automation->put_ConnectionTimeout(80);automation->put_TransactionTimeout(80);automation->put_AutoSetFocus(FALSE);
    com_ptr<IUIAutomationCacheRequest> cache;if(FAILED(automation->CreateCacheRequest(cache.put())))return false;
    for(auto p:{UIA_ControlTypePropertyId,UIA_AutomationIdPropertyId,UIA_NamePropertyId,UIA_BoundingRectanglePropertyId,UIA_NativeWindowHandlePropertyId,UIA_IsEnabledPropertyId,UIA_IsOffscreenPropertyId})cache->AddProperty(p);
    com_ptr<IUIAutomationElement> element;if(FAILED(automation->ElementFromPointBuildCache(f.down,cache.get(),element.put()))||!element)return false;
    com_ptr<IUIAutomationTreeWalker> walker;if(FAILED(automation->get_RawViewWalker(walker.put())))return false;
    float dpi=GetDpiForWindow(f.source)/96.f;
    auto until=GetTickCount64()+240;
    RECT button{};bool found=false,minimized=false;
    // A client title bar may expose a glyph or text below the button.
    // Verify its semantic action, physical bounds and owning HWND in one walk.
    for(int i=0;i<40&&element&&GetTickCount64()<=until;i++){
        CONTROLTYPEID type=0;element->get_CachedControlType(&type);
        if(!found && (type==UIA_ButtonControlTypeId||type==UIA_CustomControlTypeId)){
            BOOL enabled=FALSE,offscreen=TRUE;BSTR id=nullptr,name=nullptr;
            element->get_CachedIsEnabled(&enabled);element->get_CachedIsOffscreen(&offscreen);
            element->get_CachedBoundingRectangle(&button);
            element->get_CachedAutomationId(&id);element->get_CachedName(&name);
            std::wstring identifier=id?id:L"",label=name?name:L"";SysFreeString(id);SysFreeString(name);
            minimized=allowMinimize&&MinimizeIdentity(identifier,label);
            if(!(minimized||(!preferMinimize&&i<=3&&CloseIdentity(identifier,label)))||!enabled||offscreen||
               !PtInRect(&button,f.down)||button.left<f.sourceBounds.right-244*dpi||button.right>f.windowRect.right||
               button.top<f.windowRect.top||button.bottom>f.rect.top+64*dpi)return false;
            found=true;
        }
        UIA_HWND handle=nullptr;element->get_CachedNativeWindowHandle(&handle);
        if(handle&&reinterpret_cast<HWND>(handle)==f.source){
            if(!found||GetAncestor(WindowFromPoint(f.down),GA_ROOT)!=f.source)return false;
            f.button=button;f.action=minimized?Action::Minimize:Action::Close;f.accessibleButton=true;return true;
        }
        com_ptr<IUIAutomationElement> parent;
        if(FAILED(walker->GetParentElementBuildCache(element.get(),cache.get(),parent.put())))break;
        element=std::move(parent);
    }
    return false;
}
inline bool OverlapsWindow(HWND window,RECT const &area,RECT &overlap){
    RECT bounds{};
    if(!NativeWindowMotion::VisualRect(window,bounds)||!IntersectRect(&overlap,&bounds,&area))return false;
    RECT outer{};
    if(GetWindowRect(window,&outer)){
        auto region=CreateRectRgn(0,0,0,0);
        if(region){
            int kind=GetWindowRgn(window,region);
            RECT local=overlap;
            OffsetRect(&local,-outer.left,-outer.top);
            bool outside=kind!=ERROR&&!RectInRegion(region,&local);
            DeleteObject(region);
            if(outside)return false;
        }
    }
    return true;
}
inline bool TrimEdgeOcclusion(RECT &area,RECT const &overlap,RECT const &original){
    RECT best{};
    long long largest=0;
    auto consider=[&](RECT candidate){
        LONG width=candidate.right-candidate.left,height=candidate.bottom-candidate.top;
        // Limit the total crop across all overlays, including opposite edges.
        if(width<original.right-original.left-(original.right-original.left)/5||
           height<original.bottom-original.top-(original.bottom-original.top)/5)return;
        auto pixels=static_cast<long long>(width)*height;
        if(pixels>largest){best=candidate;largest=pixels;}
    };
    if(overlap.top==area.top)consider({area.left,overlap.bottom,area.right,area.bottom});
    if(overlap.bottom==area.bottom)consider({area.left,area.top,area.right,overlap.top});
    if(overlap.left==area.left)consider({overlap.right,area.top,area.right,area.bottom});
    if(overlap.right==area.right)consider({area.left,area.top,overlap.left,area.bottom});
    if(!largest)return false;
    area=best;
    return true;
}
inline bool IsLocalCaptureOverlay(HWND window){
    DWORD pid=0;
    GetWindowThreadProcessId(window,&pid);
    if(pid!=GetCurrentProcessId())return false;
    if(GetPropW(window,NativeSharedPreview::CaptureOverlayProperty))return true;
    wchar_t name[48]{};
    return GetClassNameW(window,name,static_cast<int>(std::size(name)))&&
        (!wcscmp(name,NativeWindowMotion::ShellBarClass)||!wcscmp(name,L"MagicDesktopCornerMask"));
}
inline bool VisibleCrop(HWND source,RECT &rect,bool allowEdgeCrop,bool *shellOverlap=nullptr,
                        bool maximizedMinimize=false){
    // A screen capture must exclude all occluders. An overlapping Magic bar
    // or a small floating indicator selects a window-only read instead.
    struct Query {
        HWND source;RECT original,rect;bool crop;bool *shellOverlap;
        long long indicatorBudget;
        bool clear=true,found=false;
    };
    if(shellOverlap)*shellOverlap=false;
    long long budget=maximizedMinimize&&shellOverlap?
        static_cast<long long>(rect.right-rect.left)*(rect.bottom-rect.top)/16:0;
    Query q{source,rect,rect,allowEdgeCrop,shellOverlap,budget};
    EnumWindows([](HWND hwnd,LPARAM value)->BOOL{
        auto &query=*reinterpret_cast<Query*>(value);
        if(hwnd==query.source){query.found=true;return FALSE;}
        if(!IsWindowVisible(hwnd)||IsIconic(hwnd))return TRUE;
        DWORD cloaked=0;
        if(SUCCEEDED(DwmGetWindowAttribute(hwnd,DWMWA_CLOAKED,&cloaked,sizeof(cloaked)))&&cloaked)return TRUE;
        RECT overlap{};
        if(!OverlapsWindow(hwnd,query.rect,overlap))return TRUE;
        if(query.shellOverlap&&IsLocalCaptureOverlay(hwnd)){
            *query.shellOverlap=true;
            return TRUE;
        }
        constexpr LONG_PTR floating=WS_EX_TOPMOST|WS_EX_NOACTIVATE;
        if(query.crop&&(GetWindowLongPtrW(hwnd,GWL_EXSTYLE)&floating)==floating){
            if(TrimEdgeOcclusion(query.rect,overlap,query.original))return TRUE;
            // Input indicators often sit just inside the work area. They do
            // not take focus and may have separate surfaces for the shadow.
            // Never read screen pixels through them. Keep checking windows
            // lower in Z order and reject substantial or activating covers.
            const LONG w=overlap.right-overlap.left,h=overlap.bottom-overlap.top;
            const long long pixels=static_cast<long long>(w)*h;
            if(query.shellOverlap&&pixels>0&&pixels<=query.indicatorBudget&&
               w<=(query.original.right-query.original.left)/4&&h<=(query.original.bottom-query.original.top)/4){
                *query.shellOverlap=true;
                query.indicatorBudget-=pixels;
                return TRUE;
            }
        }
        query.clear=false;
        return FALSE;
    },reinterpret_cast<LPARAM>(&q));
    if(!q.clear||!q.found)return false;
    rect=q.rect;
    return true;
}
inline bool Source(Frame &f){
    if(!f.source||GetAncestor(f.source,GA_ROOT)!=f.source||!IsWindowEnabled(f.source)||!IsWindowVisible(f.source)||IsIconic(f.source))return false;
    f.identity=NativeWindowMotion::WindowIdentity::Read(f.source);
    f.pid=f.identity.pid;
    if(!f.pid||f.pid==GetCurrentProcessId())return false;
    auto ex=GetWindowLongPtrW(f.source,GWL_EXSTYLE);
    if(ex&(WS_EX_NOACTIVATE|WS_EX_LAYOUTRTL))return false;
    f.topmost=(ex&WS_EX_TOPMOST)!=0;
    DWORD affinity=0;
    if(GetWindowDisplayAffinity(f.source,&affinity)&&affinity!=WDA_NONE)return false;
    DWORD cloaked=0;
    if(SUCCEEDED(DwmGetWindowAttribute(f.source,DWMWA_CLOAKED,&cloaked,sizeof(cloaked)))&&cloaked)return false;
    if(!NativeWindowMotion::MotionRect(f.source,f.sourceBounds)||!GetWindowRect(f.source,&f.windowRect))return false;
    f.rect=f.sourceBounds;
    WINDOWPLACEMENT placement{sizeof(placement)};
    if(GetWindowPlacement(f.source,&placement))f.placement=placement.rcNormalPosition;
    return true;
}
inline bool DisplayCoverage(RECT const &rect,bool &complete){
    complete=false;
    MONITORINFO info{sizeof(info)};
    auto monitor=MonitorFromRect(&rect,MONITOR_DEFAULTTONULL);
    if(!monitor||!GetMonitorInfoW(monitor,&info))return false;
    RECT overlap{};
    if(IntersectRect(&overlap,&rect,&info.rcMonitor)&&EqualRect(&overlap,&rect)){complete=true;return true;}
    // The virtual-screen bounding box includes gaps between displays. Keep the
    // full motion geometry, but request a window surface for any missing pixels.
    struct Regions {
        HRGN missing=nullptr,display=nullptr;
        ~Regions(){if(missing)DeleteObject(missing);if(display)DeleteObject(display);}
    } regions{CreateRectRgnIndirect(&rect),CreateRectRgn(0,0,0,0)};
    if(!regions.missing||!regions.display)return false;
    struct Query {Regions &regions;bool ok=true;} query{regions};
    if(!EnumDisplayMonitors(nullptr,nullptr,[](HMONITOR monitor,HDC,LPRECT,LPARAM value)->BOOL{
        auto &q=*reinterpret_cast<Query*>(value);MONITORINFO display{sizeof(display)};
        if(!GetMonitorInfoW(monitor,&display)||!SetRectRgn(q.regions.display,display.rcMonitor.left,
            display.rcMonitor.top,display.rcMonitor.right,display.rcMonitor.bottom)||
            CombineRgn(q.regions.missing,q.regions.missing,q.regions.display,RGN_DIFF)==ERROR){q.ok=false;return FALSE;}
        return TRUE;
    },reinterpret_cast<LPARAM>(&query))||!query.ok)return false;
    RECT remaining{};
    int kind=GetRgnBox(regions.missing,&remaining);
    if(kind==ERROR)return false;
    complete=kind==NULLREGION;
    return true;
}
inline bool CaptureArea(Frame &f){
    bool minimize=f.action==Action::Minimize;
    if(minimize&&!NativeWindowMotion::TopLevelCandidate(f.source))return false;
    MONITORINFO monitor{sizeof(monitor)};
    bool coversDisplay=GetMonitorInfoW(MonitorFromWindow(f.source,MONITOR_DEFAULTTONULL),&monitor)&&
        EqualRect(&f.sourceBounds,&monitor.rcMonitor);
    f.zoomed=IsZoomed(f.source)!=FALSE;
    f.radius=f.zoomed||coversDisplay?0:8*GetDpiForWindow(f.source)/96.f;
    auto &r=f.rect;
    bool complete=false;
    if(!DisplayCoverage(r,complete))return false;
    f.windowSurface=!complete;
    if(!f.identity.Live()||!Alive(f)||GetForegroundWindow()!=f.source||!VisibleCrop(f.source,r,true,&f.shellOverlap,minimize&&IsZoomed(f.source)))return false;
    // A cropped minimize capture would also become the restore destination.
    // Read the full window surface whenever an edge occluder would trim it.
    if((minimize||f.completeWindow)&&!EqualRect(&r,&f.sourceBounds)){
        r=f.sourceBounds;
        f.shellOverlap=true;
    }
    return true;
}
inline bool ReadCaptionRectangle(Frame &f,int index,bool requirePoint=true){
    TITLEBARINFOEX title{};
    title.cbSize=sizeof(title);
    DWORD_PTR ignored=0;
    if(!SendMessageTimeoutW(f.source,WM_GETTITLEBARINFOEX,0,reinterpret_cast<LPARAM>(&title),
        SMTO_ABORTIFHUNG|SMTO_BLOCK|SMTO_ERRORONEXIT,25,&ignored)||
       (title.rgstate[index]&(STATE_SYSTEM_INVISIBLE|STATE_SYSTEM_UNAVAILABLE))||
       IsRectEmpty(&title.rgrect[index])||(requirePoint&&!PtInRect(&title.rgrect[index],f.down)))return false;
    f.button=title.rgrect[index];
    return true;
}
inline bool InDwmCaptionButtons(Frame const &f,POINT point){
    RECT buttons{};
    if(FAILED(DwmGetWindowAttribute(f.source,DWMWA_CAPTION_BUTTON_BOUNDS,&buttons,sizeof(buttons))))return false;
    OffsetRect(&buttons,f.windowRect.left,f.windowRect.top);
    return PtInRect(&buttons,point)!=FALSE;
}
// A few client-drawn title bars expose neither a UIA button nor a title
// rectangle. A corridor by itself is never a hit. Require a recent native
// minimize from this exact window and live adjacent caption hit tests.
struct ClientCaptionHint {
    NativeWindowMotion::WindowIdentity owner{};
    RECT bounds{};
    UINT dpi=0;
    ULONGLONG until=0;
    bool zoomed=false;
    static RECT Corridor(RECT const &r,UINT dpi){
        return {r.right-MulDiv(134,dpi,96),r.top+MulDiv(2,dpi,96),
                r.right-MulDiv(96,dpi,96),r.top+MulDiv(29,dpi,96)};
    }
    static bool Click(RECT const &region,POINT down,POINT up,DWORD elapsed){
        return ReleaseMatches(region,down,up,elapsed)&&
            std::abs(down.x-up.x)<=4&&std::abs(down.y-up.y)<=4;
    }
    bool Matches(Frame const &f,UINT scale,ULONGLONG now)const{
        return until>now&&zoomed==f.zoomed&&dpi&&dpi==scale&&owner.hwnd==f.source&&owner.pid==f.pid&&
            owner.thread==f.identity.thread&&EqualRect(&bounds,&f.windowRect);
    }
    template<class Test> bool Verify(Frame &f,UINT scale,ULONGLONG now,Test hit,bool approach=false)const{
        if(!Matches(f,scale,now))return false;
        RECT region=Corridor(bounds,dpi);
        bool inside=PtInRect(&region,f.down)!=FALSE;
        if(!inside&&(!approach||!NearCaptionButton(region,f.down,scale/96.f)))return false;
        LONG y=inside?f.down.y:(region.top+region.bottom)/2;
        auto at=[&](int offset){return hit(POINT{bounds.right-MulDiv(offset,dpi,96),y});};
        if(at(69)!=HTMAXBUTTON||at(152)!=HTCAPTION||at(115)!=HTCLIENT)return false;
        f.button=region;f.action=Action::Minimize;f.clientHint=true;
        return true;
    }
    bool ProbeCurrent(Frame &f,bool approach)const{
        if(!until||GetTickCount64()>=until)return false;
        // Executed on the preparation worker only. A timeout or an occluding
        // window returns to normal accessibility verification.
        return Verify(f,GetDpiForWindow(f.source),GetTickCount64(),[&](POINT p)->int{
            DWORD_PTR code=0;
            if(GetAncestor(WindowFromPoint(p),GA_ROOT)!=f.source||
               !SendMessageTimeoutW(f.source,WM_NCHITTEST,0,MAKELPARAM(p.x,p.y),
                 SMTO_ABORTIFHUNG|SMTO_BLOCK|SMTO_ERRORONEXIT,5,&code))return HTNOWHERE;
            return static_cast<int>(code);
        },approach);
    }
};
inline bool Probe(Frame &f,bool allowMinimize=false,bool approach=false,ClientCaptionHint const &hint={}){
    if(!Source(f))return false;
    auto style=GetWindowLongPtrW(f.source,GWL_STYLE);
    float dpi=GetDpiForWindow(f.source)/96.f;
    if(!CaptionArea(f.windowRect,f.down,dpi,approach))return false;
    if(hint.owner.hwnd==f.source&&hint.until>GetTickCount64())f.zoomed=IsZoomed(f.source)!=FALSE;
    DWORD_PTR hit=0;
    if(!SendMessageTimeoutW(f.source,WM_NCHITTEST,0,MAKELPARAM(f.down.x,f.down.y),SMTO_ABORTIFHUNG|SMTO_BLOCK|SMTO_ERRORONEXIT,25,&hit))return false;
    bool supportsMinimize=allowMinimize&&(style&WS_MINIMIZEBOX);
    bool minimize=supportsMinimize&&hit==HTMINBUTTON;
    bool close=hit==HTCLOSE&&(style&WS_SYSMENU);
    if(close||minimize){
        f.action=minimize?Action::Minimize:Action::Close;
        if(!ReadCaptionRectangle(f,minimize?2:5)&&!(close&&AccessibleCaption(f,false))){
            int tolerance=std::max(2,static_cast<int>(4*dpi));
            f.button={f.down.x-tolerance,f.down.y-tolerance,f.down.x+tolerance+1,f.down.y+tolerance+1};
        }
    }else if(approach&&(style&WS_SYSMENU)&&f.windowRect.right-f.down.x<64*dpi&&
             ReadCaptionRectangle(f,5,false)&&KeepCaptionProbe(f,f.down,dpi)&&[&]{
                 POINT center{(f.button.left+f.button.right)/2,(f.button.top+f.button.bottom)/2};
                 DWORD_PTR actual=0;
                 return GetAncestor(WindowFromPoint(center),GA_ROOT)==f.source&&
                     SendMessageTimeoutW(f.source,WM_NCHITTEST,0,MAKELPARAM(center.x,center.y),
                         SMTO_ABORTIFHUNG|SMTO_BLOCK|SMTO_ERRORONEXIT,25,&actual)&&actual==HTCLOSE;
             }()){
        f.action=Action::Close;
    }else if(hit==HTCLIENT&&supportsMinimize&&(style&WS_MAXIMIZEBOX)&&hint.ProbeCurrent(f,approach)){
        // Still require the original press, release, foreground and iconic checks.
    }else if(approach&&supportsMinimize&&ReadCaptionRectangle(f,2,false)&&NearCaptionButton(f.button,f.down,dpi)&&
             [&]{
                 POINT center{(f.button.left+f.button.right)/2,(f.button.top+f.button.bottom)/2};
                 DWORD_PTR actual=0;
                 return GetAncestor(WindowFromPoint(center),GA_ROOT)==f.source&&
                     SendMessageTimeoutW(f.source,WM_NCHITTEST,0,MAKELPARAM(center.x,center.y),
                         SMTO_ABORTIFHUNG|SMTO_BLOCK|SMTO_ERRORONEXIT,25,&actual)&&
                         (actual==HTMINBUTTON||(actual==HTCAPTION&&InDwmCaptionButtons(f,center)));
             }()){
        f.action=Action::Minimize;
    }else if(hit==HTCAPTION&&supportsMinimize){
        // DWM can own the caption buttons even when a forwarded NCHITTEST
        // reports a generic caption. Require both the DWM button band and
        // the accessible system minimize rectangle, or a positive UIA match.
        if(InDwmCaptionButtons(f,f.down)&&ReadCaptionRectangle(f,2))f.action=Action::Minimize;
        else if(!AccessibleCaption(f,true,true))return false;
    }else if(hit!=HTCLIENT||!AccessibleCaption(f,allowMinimize))return false;
    return CaptureArea(f);
}
struct CaptureRegion {
    HRGN clip=nullptr,part=nullptr;
    ~CaptureRegion(){if(part)DeleteObject(part);if(clip)DeleteObject(clip);}
    static RECT Project(RECT r,RECT const &frame,double sx,double sy){
        return {static_cast<LONG>(std::ceil((r.left-frame.left)*sx)),static_cast<LONG>(std::ceil((r.top-frame.top)*sy)),
            static_cast<LONG>(std::floor((r.right-frame.left)*sx)),static_cast<LONG>(std::floor((r.bottom-frame.top)*sy))};
    }
    bool Add(RECT const &rect,int operation){
        return IsRectEmpty(&rect)||(SetRectRgn(part,rect.left,rect.top,rect.right,rect.bottom)&&
            CombineRgn(clip,clip,part,operation)!=ERROR);
    }
    bool Build(Frame const &frame){
        clip=CreateRectRgn(0,0,0,0);
        part=CreateRectRgn(0,0,0,0);
        if(!clip||!part)return false;
        auto const &r=frame.rect;
        double sx=static_cast<double>(frame.width)/(r.right-r.left),sy=static_cast<double>(frame.height)/(r.bottom-r.top);
        // Union in screen coordinates first, so adjacent displays share a seam
        // before downsampling. Any gap in the desktop stays transparent.
        struct Displays {CaptureRegion &region;RECT rect;bool ok=true;};
        Displays displays{*this,r};
        if(!EnumDisplayMonitors(nullptr,&r,[](HMONITOR,HDC,LPRECT display,LPARAM context)->BOOL{
            auto &entry=*reinterpret_cast<Displays*>(context);
            RECT visible{};
            if(IntersectRect(&visible,display,&entry.rect))entry.ok=entry.region.Add(visible,RGN_OR);
            return entry.ok;
        },reinterpret_cast<LPARAM>(&displays))||!displays.ok)return false;
        DWORD bytes=GetRegionData(clip,0,nullptr);
        if(!bytes)return false;
        std::vector<BYTE> data(bytes);
        auto regions=reinterpret_cast<RGNDATA*>(data.data());
        if(!GetRegionData(clip,bytes,regions)||!SetRectRgn(clip,0,0,0,0))return false;
        auto rects=reinterpret_cast<RECT const*>(regions->Buffer);
        for(DWORD i=0;i<regions->rdh.nCount;i++)
            if(!Add(Project(rects[i],r,sx,sy),RGN_OR))return false;
        RECT bounds{};
        auto status=GetRgnBox(clip,&bounds);
        return status!=ERROR&&status!=NULLREGION;
    }
    bool MakeOpaque(std::vector<BYTE> &pixels,UINT width)const{
        DWORD bytes=GetRegionData(clip,0,nullptr);
        if(!bytes)return false;
        std::vector<BYTE> data(bytes);
        auto regions=reinterpret_cast<RGNDATA*>(data.data());
        if(!GetRegionData(clip,bytes,regions))return false;
        auto rects=reinterpret_cast<RECT const*>(regions->Buffer);
        for(DWORD i=0;i<regions->rdh.nCount;i++){
            auto const &r=rects[i];
            for(LONG row=r.top;row<r.bottom;row++){
                size_t pixel=(static_cast<size_t>(row)*width+r.left)*4+3;
                for(LONG col=r.left;col<r.right;col++,pixel+=4)pixels[pixel]=255;
            }
        }
        return true;
    }
};
struct CaptureBitmap {
    HDC dc=nullptr;
    HBITMAP bitmap=nullptr;
    HGDIOBJ original=nullptr;
    BYTE *pixels=nullptr;
    ~CaptureBitmap(){
        if(original&&original!=HGDI_ERROR)SelectObject(dc,original);
        if(bitmap)DeleteObject(bitmap);
        if(dc)DeleteDC(dc);
    }
    bool Open(HDC compatible,UINT width,UINT height){
        dc=CreateCompatibleDC(compatible);
        if(!dc)return false;
        BITMAPINFO info{};
        info.bmiHeader={sizeof(BITMAPINFOHEADER),static_cast<LONG>(width),-static_cast<LONG>(height),1,32,BI_RGB,0,0,0,0,0};
        void *data=nullptr;
        bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&data,nullptr,0);
        if(!bitmap)return false;
        pixels=static_cast<BYTE*>(data);
        original=SelectObject(dc,bitmap);
        return original&&original!=HGDI_ERROR;
    }
};

// Area-filter a validated, top-down window DIB directly into the snapshot.
// Each output interval covers all intersecting pixels, including fractional
// edges. Cumulative weights make each axis sum to 256 even for odd sizes.
struct CaptureAxis {
    struct Tap { int index; unsigned weight; };
    std::vector<Tap> taps;
    std::vector<size_t> offsets;
    CaptureAxis(int input,UINT output){
        taps.reserve(input+output);
        offsets.reserve(output+1);
        for(UINT i=0;i<output;i++){
            offsets.push_back(taps.size());
            const auto left=static_cast<long long>(i)*input,right=left+input;
            unsigned prior=0;
            for(auto j=left/output;j*output<right;j++){
                const auto covered=std::min(right,(j+1)*output)-left;
                const auto weight=static_cast<unsigned>((covered*256+input/2)/input);
                if(weight!=prior)taps.push_back({static_cast<int>(j),weight-prior});
                prior=weight;
            }
        }
        offsets.push_back(taps.size());
    }
};
inline std::vector<BYTE> ScaleWindowPixels(DWORD const *source,int stride,RECT crop,UINT width,UINT height){
    if(!width||!height||width>static_cast<UINT>(crop.right-crop.left)||
       height>static_cast<UINT>(crop.bottom-crop.top))return {};
    CaptureAxis columns(crop.right-crop.left,width),rows(crop.bottom-crop.top,height);
    std::vector<BYTE> result(static_cast<size_t>(width)*height*4);
    auto out=result.data();
#if defined(_M_X64) && !defined(_M_ARM64EC)
    // Bounded scratch, 24 bytes per destination column, no retained buffers.
    if(width<=4096){
        // x64 SSE2. Each horizontal BGRA channel fits an unsigned 16-bit
        // lane (255 * 256). Widen before vertical accumulation. A row split
        // across two output rows is computed only once, with no early rounding.
        std::vector<std::uint64_t> horizontal(width);
        std::vector<__m128i> sum(width);
        int prior=-1;
        for(UINT y=0;y<height;y++){
            std::fill(sum.begin(),sum.end(),_mm_set1_epi32(32768));
            for(size_t j=rows.offsets[y];j<rows.offsets[y+1];j++){
                auto row=rows.taps[j];
                if(row.index!=prior){
                    prior=row.index;
                    auto pixels=source+static_cast<size_t>(row.index+crop.top)*stride+crop.left;
                    for(UINT x=0;x<width;x++){
                        __m128i channels=_mm_setzero_si128();
                        for(size_t i=columns.offsets[x];i<columns.offsets[x+1];i++){
                            auto col=columns.taps[i];
                            auto pixel=_mm_unpacklo_epi8(_mm_cvtsi32_si128(pixels[col.index]),_mm_setzero_si128());
                            channels=_mm_add_epi16(channels,_mm_mullo_epi16(pixel,_mm_set1_epi16(static_cast<short>(col.weight))));
                        }
                        horizontal[x]=_mm_cvtsi128_si64(channels);
                    }
                }
                auto v=_mm_set1_epi16(static_cast<short>(row.weight));
                for(UINT x=0;x<width;x++){
                    auto p=_mm_cvtsi64_si128(horizontal[x]);
                    sum[x]=_mm_add_epi32(sum[x],_mm_unpacklo_epi16(_mm_mullo_epi16(p,v),_mm_mulhi_epu16(p,v)));
                }
            }
            for(auto p:sum){
                auto shifted=_mm_srli_epi32(p,16);
                auto halves=_mm_packs_epi32(shifted,shifted);
                auto pixel=_mm_cvtsi128_si32(_mm_packus_epi16(halves,halves))|0xff000000;
                std::memcpy(out,&pixel,sizeof(pixel));out+=sizeof(pixel);
            }
        }
        return result;
    }
#endif
    for(UINT y=0;y<height;y++){
        for(UINT x=0;x<width;x++){
            unsigned b=32768,g=32768,r=32768;
            for(size_t j=rows.offsets[y];j<rows.offsets[y+1];j++){
                auto row=rows.taps[j];
                auto pixels=source+static_cast<size_t>(row.index+crop.top)*stride+crop.left;
                for(size_t i=columns.offsets[x];i<columns.offsets[x+1];i++){
                    auto col=columns.taps[i];
                    auto pixel=pixels[col.index];
                    auto weight=row.weight*col.weight;
                    b+=(pixel&255)*weight;g+=((pixel>>8)&255)*weight;r+=((pixel>>16)&255)*weight;
                }
            }
            *out++=static_cast<BYTE>(b>>16);*out++=static_cast<BYTE>(g>>16);
            *out++=static_cast<BYTE>(r>>16);*out++=255;
        }
    }
    return result;
}

inline std::vector<BYTE> PrintPixels(NativeWindowMotion::WindowIdentity identity,RECT rect,RECT outer,UINT outputWidth,UINT outputHeight,float radius){
    const auto window=identity.hwnd;
    RECT current{};
    if(!identity.Live()||!GetWindowRect(window,&current)||!EqualRect(&outer,&current))return {};
    RECT crop{};
    if(!IntersectRect(&crop,&outer,&rect)||!EqualRect(&crop,&rect))return {};
    OffsetRect(&crop,-outer.left,-outer.top);
    const int width=outer.right-outer.left,height=outer.bottom-outer.top;
    constexpr size_t PrintLimit=64*1024*1024;
    if(width<=0||height<=0||static_cast<size_t>(width)*height>PrintLimit/4)return {};
    CaptureBitmap image;
    if(!image.Open(nullptr,width,height))return {};
    constexpr DWORD unpainted=0x7dab3c91;
    auto data=reinterpret_cast<DWORD*>(image.pixels);
    std::fill_n(data,static_cast<size_t>(width)*height,unpainted);
    if(!PrintWindow(window,image.dc,PW_RENDERFULLCONTENT))return {};
    GdiFlush();
    // Some apps report success while their client area did not render.
    // Allow untouched rounded corners and reject an incomplete interior.
    const LONG corner=std::min({static_cast<LONG>(std::ceil(radius)),(crop.right-crop.left)/4,(crop.bottom-crop.top)/4});
    bool paintedColor=false;
    for(int row=crop.top;row<crop.bottom;row++){
        auto begin=data+static_cast<size_t>(row)*width+crop.left,end=begin+(crop.right-crop.left);
        for(auto p=std::find(begin,end,unpainted);p!=end;p=std::find(p+1,end,unpainted)){
            const bool cornerX=p-begin<corner||end-p<=corner;
            const bool cornerY=row<crop.top+corner||row>=crop.bottom-corner;
            if(!cornerX||!cornerY)return {};
            *p=0;
        }
        if(!paintedColor)paintedColor=std::any_of(begin,end,[](DWORD pixel){return (pixel&0x00ffffff)!=0;});
    }
    if(!paintedColor)return {};
    if(outputWidth!=static_cast<UINT>(crop.right-crop.left)||outputHeight!=static_cast<UINT>(crop.bottom-crop.top))
        return ScaleWindowPixels(data,width,crop,outputWidth,outputHeight);
    std::vector<BYTE> result(static_cast<size_t>(outputWidth)*outputHeight*4);
    for(UINT row=0;row<outputHeight;++row){
        const auto line=data+static_cast<size_t>(row+crop.top)*width+crop.left;
        auto out=result.data()+static_cast<size_t>(row)*outputWidth*4;
        for(UINT i=0;i<outputWidth;++i){
            auto pixel=line[i]|0xff000000u;
            std::memcpy(out+4*i,&pixel,sizeof(pixel));
        }
    }
    return result;
}

inline bool CaptureWindowPixels(Frame &frame,ULONGLONG deadline){
    // PrintWindow is synchronous and can stall in the target's window proc.
    // Keep at most one independent print call alive, with no controller state
    // captured by the thread. A late result is never presented.
    static std::atomic<bool> printing=false;
    if(GetTickCount64()>=deadline||printing.exchange(true))return false;
    std::future<std::vector<BYTE>> pixels;
    try{
        std::packaged_task<std::vector<BYTE>()> print([identity=frame.identity,rect=frame.rect,
            outer=frame.windowRect,width=frame.width,height=frame.height,radius=frame.radius]{
            return PrintPixels(identity,rect,outer,width,height,radius);
        });
        pixels=print.get_future();
        std::thread([print=std::move(print)]() mutable {print();printing=false;}).detach();
    }catch(...){printing=false;return false;}
    auto now=GetTickCount64();
    if(now>=deadline||pixels.wait_for(std::chrono::milliseconds(deadline-now))!=std::future_status::ready)return false;
    frame.pixels=pixels.get();
    return !frame.pixels.empty();
}

template<class Verify> bool CaptureScreenPixels(Frame &frame,Verify verify){
    auto const &r=frame.rect;
    int w=r.right-r.left,h=r.bottom-r.top;
    size_t bytes=static_cast<size_t>(frame.width)*frame.height*4;
    struct Screen {
        HDC dc=GetDC(nullptr);
        ~Screen(){if(dc)ReleaseDC(nullptr,dc);}
    } screen;
    CaptureBitmap canvas;
    if(!screen.dc||!canvas.Open(screen.dc,frame.width,frame.height))return false;
    MONITORINFO display{sizeof(display)};
    auto monitor=MonitorFromRect(&r,MONITOR_DEFAULTTONULL);
    bool masked=!monitor||!GetMonitorInfoW(monitor,&display)||
        r.left<display.rcMonitor.left||r.right>display.rcMonitor.right||r.top<display.rcMonitor.top||r.bottom>display.rcMonitor.bottom;
    CaptureRegion region;
    if(masked){
        if(!region.Build(frame)||SelectClipRgn(canvas.dc,region.clip)==ERROR)return false;
        std::fill_n(canvas.pixels,bytes,static_cast<BYTE>(0));
    }
    SetStretchBltMode(canvas.dc,masked?COLORONCOLOR:HALFTONE);
    SetBrushOrgEx(canvas.dc,0,0,nullptr);
    if(!StretchBlt(canvas.dc,0,0,frame.width,frame.height,screen.dc,r.left,r.top,w,h,SRCCOPY|CAPTUREBLT))return false;
    GdiFlush();
    if(!verify())return false;
    frame.pixels.assign(canvas.pixels,canvas.pixels+bytes);
    if(masked)return region.MakeOpaque(frame.pixels,frame.width);
    for(size_t i=3;i<bytes;i+=4)frame.pixels[i]=255;
    return true;
}
inline bool Capture(Frame &f,wchar_t const **failure=nullptr,ULONGLONG deadline=0){
    if(!Alive(f))return false;
    const int width=f.rect.right-f.rect.left,height=f.rect.bottom-f.rect.top;
    if(width<=0||height<=0)return false;
    const auto limit=f.action==Action::Minimize?NativeWindowMotion::SnapshotLimit:FrameLimit;
    const double scale=std::min(1.,std::sqrt(static_cast<double>(limit)/(static_cast<double>(width)*height*4)));
    f.width=std::max(1u,static_cast<UINT>(width*scale));
    f.height=std::max(1u,static_cast<UINT>(height*scale));
    if(static_cast<size_t>(f.width)*f.height*4>limit)return false;

    auto sameWindow=[&]{
        RECT after{},outer{};
        const bool same=NativeWindowMotion::MotionRect(f.source,after)&&f.identity.Live()&&Alive(f)&&
            EqualRect(&after,&f.sourceBounds)&&GetWindowRect(f.source,&outer)&&EqualRect(&outer,&f.windowRect)&&
            GetForegroundWindow()==f.source;
        if(!same&&failure)*failure=L"frame-changed";
        return same;
    };
    if(f.shellOverlap||f.windowSurface){
        if(!CaptureWindowPixels(f,deadline?deadline:GetTickCount64()+100)){
            if(failure)*failure=L"capture-window-unavailable";
            return false;
        }
        if(!sameWindow())return false;
    }else if(!CaptureScreenPixels(f,[&]{
        if(!sameWindow())return false;
        RECT safe=f.rect;
        const bool visible=VisibleCrop(f.source,safe,false)&&EqualRect(&safe,&f.rect);
        if(!visible&&failure)*failure=L"visibility-changed";
        return visible;
    }))return false;
    if(f.topmost&&f.action==Action::Close){
        auto behind=GetWindow(f.source,GW_HWNDNEXT);
        for(int index=0;behind&&index<32;++index,behind=GetWindow(behind,GW_HWNDNEXT)){
            if(!(GetWindowLongPtrW(behind,GWL_EXSTYLE)&WS_EX_TOPMOST))break;
            RECT overlap{};
            if(IsWindowVisible(behind)&&!IsIconic(behind)&&OverlapsWindow(behind,f.rect,overlap)){
                f.topmostBehind=behind;
                break;
            }
        }
    }
    return true;
}
struct Effect {
    HWND hwnd=nullptr,source=nullptr,topmostBehind=nullptr;
    Windows::UI::Composition::Desktop::DesktopWindowTarget target{nullptr};
    bool topmost=false;
    ContainerVisual root{nullptr},body{nullptr};SpriteVisual content{nullptr},line{nullptr};CompositionDrawingSurface surface{nullptr};size_t bytes=0;
    ~Effect(){Reset();}
    void Reset(){if(target)target.Root(nullptr);root=nullptr;body=nullptr;content=nullptr;line=nullptr;surface=nullptr;target=nullptr;bytes=0;source=nullptr;if(hwnd){DestroyWindow(hwnd);hwnd=nullptr;}}
    static LRESULT CALLBACK Proc(HWND h,UINT m,WPARAM w,LPARAM l){if(m==WM_NCHITTEST)return HTTRANSPARENT;if(m==WM_MOUSEACTIVATE)return MA_NOACTIVATE;if(m==WM_ERASEBKGND)return 1;return DefWindowProcW(h,m,w,l);}
    void Start(Graphics &g,Frame const &f){
        Reset();source=f.source;topmost=f.topmost;topmostBehind=f.topmostBehind;
        float w=static_cast<float>(f.rect.right-f.rect.left),h=static_cast<float>(f.rect.bottom-f.rect.top);
        WNDCLASSW wc{};wc.hInstance=GetModuleHandleW(nullptr);wc.lpfnWndProc=Proc;wc.lpszClassName=L"MagicNativeCaptionClose";RegisterClassW(&wc);
        hwnd=CreateWindowExW(WS_EX_TOPMOST|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_TRANSPARENT|WS_EX_NOREDIRECTIONBITMAP,wc.lpszClassName,L"",WS_POPUP,f.rect.left,f.rect.top,static_cast<int>(w),static_cast<int>(h),nullptr,nullptr,wc.hInstance,nullptr);if(!hwnd)throw_last_error();
        BOOL disable=TRUE;DwmSetWindowAttribute(hwnd,DWMWA_TRANSITIONS_FORCEDISABLED,&disable,sizeof(disable));
        check_hresult(g.compositor.as<abiComposition::Desktop::ICompositorDesktopInterop>()->CreateDesktopWindowTarget(hwnd,FALSE,reinterpret_cast<abiComposition::Desktop::IDesktopWindowTarget**>(put_abi(target))));
        auto c=g.compositor;root=c.CreateContainerVisual();root.Size({w,h});target.Root(root);body=c.CreateContainerVisual();body.Size({w,h});body.CenterPoint({w/2,h/2,0});root.Children().InsertAtTop(body);
        auto geometry=c.CreateRoundedRectangleGeometry();geometry.Size({w,h});geometry.CornerRadius({f.radius,f.radius});body.Clip(c.CreateGeometricClip(geometry));
        auto base=c.CreateSpriteVisual();base.Size({w,h});auto fill=c.CreateLinearGradientBrush();fill.StartPoint({0,0});fill.EndPoint({0,1});fill.ColorStops().Append(c.CreateColorGradientStop(0,{255,255,255,255}));fill.ColorStops().Append(c.CreateColorGradientStop(1,{255,244,245,248}));base.Brush(fill);body.Children().InsertAtBottom(base);
        surface=g.composition.CreateDrawingSurface({static_cast<float>(f.width),static_cast<float>(f.height)},Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,Windows::Graphics::DirectX::DirectXAlphaMode::Premultiplied);
        auto drawing=surface.as<abiComposition::ICompositionDrawingSurfaceInterop>();com_ptr<ID2D1DeviceContext> dc;POINT offset{};check_hresult(drawing->BeginDraw(nullptr,__uuidof(ID2D1DeviceContext),dc.put_void(),&offset));
        try{dc->SetDpi(96,96);dc->SetTransform(D2D1::Matrix3x2F::Translation(static_cast<float>(offset.x),static_cast<float>(offset.y)));dc->Clear(D2D1::ColorF(0,0));auto props=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED));com_ptr<ID2D1Bitmap1> bitmap;
            check_hresult(dc->CreateBitmap({f.width,f.height},f.pixels.data(),f.width*4,&props,bitmap.put()));dc->DrawBitmap(bitmap.get());check_hresult(drawing->EndDraw());}catch(...){drawing->EndDraw();throw;}
        bytes=f.pixels.size();content=c.CreateSpriteVisual();content.Size({w,h});auto brush=c.CreateSurfaceBrush(surface);brush.Stretch(CompositionStretch::Fill);content.Brush(brush);body.Children().InsertAtTop(content);
        auto sheen=c.CreateSpriteVisual();sheen.Size({w,h});auto shine=c.CreateLinearGradientBrush();shine.StartPoint({0,0});shine.EndPoint({0,1});
        struct ShineStop{float at;BYTE alpha;};
        for(auto stop:{ShineStop{0.f,153},ShineStop{.16f,0},ShineStop{.84f,0},ShineStop{1.f,77}})shine.ColorStops().Append(c.CreateColorGradientStop(stop.at,{stop.alpha,255,255,255}));sheen.Brush(shine);body.Children().InsertAtTop(sheen);
        line=c.CreateSpriteVisual();line.Size({w,2});line.Offset({0,h/2-1,0});line.CenterPoint({w/2,1,0});auto band=c.CreateLinearGradientBrush();band.StartPoint({0,0});band.EndPoint({1,0});
        band.ColorStops().Append(c.CreateColorGradientStop(0,{0,226,239,255}));band.ColorStops().Append(c.CreateColorGradientStop(.12f,{217,226,239,255}));band.ColorStops().Append(c.CreateColorGradientStop(.5f,{250,255,255,255}));band.ColorStops().Append(c.CreateColorGradientStop(.88f,{217,226,239,255}));band.ColorStops().Append(c.CreateColorGradientStop(1,{0,226,239,255}));line.Brush(band);root.Children().InsertAtTop(line);
        auto glow=c.CreateDropShadow();glow.Color({255,190,220,255});glow.BlurRadius(14);glow.Opacity(.6f);glow.SourcePolicy(CompositionDropShadowSourcePolicy::InheritFromVisualContent);line.Shadow(glow);
        auto linear=c.CreateLinearEasingFunction();auto scale=c.CreateVector3KeyFrameAnimation();auto alpha=c.CreateScalarKeyFrameAnimation(),contentAlpha=c.CreateScalarKeyFrameAnimation(),lineAlpha=c.CreateScalarKeyFrameAnimation(),sheenAlpha=c.CreateScalarKeyFrameAnimation();auto lineScale=c.CreateVector3KeyFrameAnimation();
        // A finite keyframe table follows the approved HTML curve. The compositor
        // owns all frames; the process only wakes once to release the surface.
        for(int i=0;i<=40;i++){float p=i/40.f;scale.InsertKeyFrame(p,{1,Height(p),1},linear);alpha.InsertKeyFrame(p,Opacity(p),linear);contentAlpha.InsertKeyFrame(p,Content(p),linear);sheenAlpha.InsertKeyFrame(p,(1-Content(p))*.85f,linear);lineAlpha.InsertKeyFrame(p,Line(p),linear);lineScale.InsertKeyFrame(p,{.72f+.28f*Clamp((p-.58f)/.24f),1,1},linear);}
        for(auto a:{alpha,contentAlpha,lineAlpha,sheenAlpha})a.Duration(std::chrono::milliseconds(DurationMs));scale.Duration(std::chrono::milliseconds(DurationMs));lineScale.Duration(std::chrono::milliseconds(DurationMs));
        body.StartAnimation(L"Scale",scale);body.StartAnimation(L"Opacity",alpha);content.StartAnimation(L"Opacity",contentAlpha);sheen.StartAnimation(L"Opacity",sheenAlpha);line.StartAnimation(L"Opacity",lineAlpha);line.StartAnimation(L"Scale",lineScale);
        if(!SetWindowPos(hwnd,topmost?HWND_TOPMOST:NativeWindowMotion::AboveApplicationWindows(hwnd),0,0,0,0,
                         SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER|SWP_SHOWWINDOW))throw_last_error();
    }
    void PreserveAbove(HWND foreground){
        // The exposed window may move to the front after WinEvent reports the close.
        if(!hwnd||!topmost||foreground!=topmostBehind||foreground==source||foreground!=GetForegroundWindow())return;
        RECT area{},overlap{};
        if(GetWindowRect(hwnd,&area)&&OverlapsWindow(foreground,area,overlap))
            SetWindowPos(hwnd,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER);
    }
};
struct Controller {
    static constexpr UINT InputMessage=WM_APP+201,ReadyMessage=WM_APP+202,ConfirmMessage=WM_APP+203,MoveMessage=WM_APP+204,InterruptMessage=WM_APP+205,R1FrameMessage=WM_APP+206;
    static constexpr UINT_PTR ConfirmTimer=1,CloseTimer=2,ProbeTimer=3,MotionTimer=4,DockTimer=5,StateTimer=6,
        ForegroundFrameTimer=7,ForegroundExpiryTimer=8,R1ConfirmTimer=9,CaptionSettleTimer=10;
    static constexpr unsigned DockPrepareMs=80,DockPrepareAfterPreviewMs=100;
    static constexpr size_t WatchLimit=64;
    struct Job {
        Frame frame;std::uint64_t r1Epoch=0;unsigned generation=0;DWORD capturedAt=0,downTime=0,upTime=0,hiddenTime=0;POINT down{},up{};
        bool pressed=false,released=false,hidden=false,valid=false,command=false,ownedClose=false,flushBeforeCapture=false;
        bool retriedCapture=false,shellRequest=false,awaitingCover=false;
        Windows::Foundation::IAsyncAction coverCommit{nullptr};
        unsigned confirmPasses=0;
        ULONGLONG queuedAt=0,dispatchDeadline=0,coverLimit=0;
        std::atomic<ULONGLONG> coverCompletedAt=0;
        // UI-thread request identity stays immutable while the capture worker fills Frame.
        NativeWindowMotion::WindowIdentity requestWindow;
        wchar_t const *captureResult=L"pending";
        std::function<void()> dispatch;
        std::optional<NativeWindowMotion::DockPoint> anchor;
        std::optional<float> origin;
        // A rapid reverse can reuse this same live scene's verified texture.
        // This shares its existing surface; it does not add a capture/cache.
        std::shared_ptr<NativeWindowMotion::Snapshot> transitionPicture;
        RECT queuedRect{};
        // Only a speculative foreground capture owns this signal. A matching
        // Dock worker can reuse it without putting a wait on either UI thread.
        std::shared_future<void> foregroundReady;
        // The capture worker publishes this after the semantic caption hit
        // test. frame.button is immutable thereafter, even as pixels arrive.
        std::atomic<bool> captionHit=false;
        std::atomic<bool> canceled=false,ready=false,suppressed=false;
        enum class FrameUse { None, NativeHandoff, Revoked };
        std::atomic<FrameUse> restoreFrameUse=FrameUse::None;
        HRESULT restoreResult=S_OK,suppressResult=S_OK;
        std::mutex transitionMutex;
        // The DWM flag is documented as set-only. FALSE returns the surviving
        // window to system-managed transitions; it does not change a global
        // animation preference. Never hold this lease during hover/preparation.
        bool Suppress(){
            std::unique_lock lock(transitionMutex,std::try_to_lock);
            if(!lock||canceled||!ready||!valid||!frame.identity.Live()||!Alive(frame))return false;
            BOOL disable=TRUE;
            suppressResult=DwmSetWindowAttribute(frame.source,DWMWA_TRANSITIONS_FORCEDISABLED,&disable,sizeof(disable));
            if(FAILED(suppressResult))return false;
            suppressed=true;return true;
        }
        void Restore(){
            std::lock_guard lock(transitionMutex);
            if(suppressed.exchange(false)&&frame.identity.Live()){
                BOOL disable=FALSE;restoreResult=DwmSetWindowAttribute(frame.source,DWMWA_TRANSITIONS_FORCEDISABLED,&disable,sizeof(disable));
            }
        }
        void Cancel(bool nativeFrame=false){
            if(nativeFrame){
                auto expected=FrameUse::None;
                restoreFrameUse.compare_exchange_strong(expected,FrameUse::NativeHandoff);
            }else restoreFrameUse=FrameUse::Revoked;
            canceled=true;Restore();
        }
        ~Job(){Restore();}
    };
    // Correlate the last caption release only with an existing native
    // minimize outcome. No new log events, pointer data, or hook-thread I/O.
    struct CaptionMiss {
        std::atomic<HWND> window=nullptr;
        std::atomic<DWORD> when=0;
        std::atomic<wchar_t const*> reason=nullptr;
        std::atomic<HRESULT> result=S_OK;
        void Record(HWND source,DWORD tick,wchar_t const *why,HRESULT error=S_OK){
            when=tick;reason=why;result=error;window=source;
        }
    } captionMiss;
    RECT hookClientRegion{}; // observer thread only
    std::atomic<DWORD> clientRelease=0;
    ClientCaptionHint clientHint{}; // renderer thread only, copied to workers
    struct Input{POINT point;DWORD time;bool down;std::shared_ptr<Job> release{};};
    // The renderer may receive a newer button position while a canceled UIA
    // probe is still returning. Keep only the newest preparation request.
    // This slot cannot dispatch or replay an input event.
    struct CaptionProbe { NativeWindowMotion::WindowIdentity source; Input input; unsigned generation; };
    std::optional<CaptionProbe> waitingProbe;
    App &app;HWND receiver=nullptr;std::thread observer,worker;DWORD observerId=0;HHOOK hook=nullptr;std::atomic<bool> stop=false,workerDone=true;
    static inline thread_local Controller *hookOwner=nullptr;
    std::shared_ptr<Job> pending;std::atomic<std::shared_ptr<Job>> armed;std::atomic<bool> gateEnabled=false;
    // The input observer alone owns these three fields. The fixture drives the
    // same methods without installing the observer; no synthetic global clicks.
    POINT hookDown{};DWORD hookDownTime=0,lastMoveTime=0;HWND hookSource=nullptr;
    std::atomic<HWND> captionPressTarget=nullptr;
    std::atomic<DWORD> captionPressTime=0;
    bool hookNearCaption=false;
    POINT lastCaptionMove{}; // renderer thread only
    UINT shellMotionMessage=0;
    unsigned generation=0;bool locked=false;Effect effect;unsigned played=0;HWND lastProbeTarget=nullptr;DWORD lastProbeTime=0;POINT lastProbePoint{};
    std::atomic<unsigned> prepared=0,notReadyAtRelease=0,suppressionFailed=0;
    std::atomic<long long> maxReleaseUs=0;
    unsigned dockQueued=0,dockLease=0,dockFallback=0;
    NativeWindowMotion::Player player;
    NativeWindowMotionR1::Bridge r1;
    std::unique_ptr<NativeWindowMotion::Scene> r1Staged;
    MagicMotionR1::Ticket r1Ticket{},r1Ready{};
    std::weak_ptr<NativeWindowMotion::Snapshot> r1Remembered;
    std::weak_ptr<NativeWindowMotionR1::Binding> r1RememberedBinding;
    unsigned r1Prepared=0,r1Played=0,r1Fallback=0,r1LegacyRestore=0,r1ResearchRestore=0;
    bool r1ResearchRestoreEnabled=false;
    std::unique_ptr<NativeWindowMotion::Scene> stagedMinimize;
    HWND foregroundFrameTarget=nullptr,captionWarmTarget=nullptr;
    bool foregroundCaptionWarm=false;
    ULONGLONG captionWarmAt=0;
    std::shared_ptr<Job> foregroundFrame;
    std::thread foregroundCapture;
    std::atomic<bool> foregroundCaptureDone=true;
    using DockPoint=NativeWindowMotion::DockPoint;
    std::map<HWND,NativeWindowMotion::SystemMinimizeWatch> watchedWindows;
    bool stateTimerPending=false;
    std::map<HWND,std::pair<DWORD,bool>> publishedWindows;
    std::function<std::optional<DockPoint>(HWND,RECT const &)> dockAnchor;
    std::function<void(HWND,RECT const &)> dockPulse;
    std::function<bool()> finishDockPreview;
    struct RestoreIntent {
        NativeWindowMotion::WindowIdentity window;
        std::function<void()> dispatch;
        ULONGLONG revealAt=0;
        bool suppressed=false,confirmed=false;
        bool Suppress(){
            if(!window.Live()||!IsIconic(window.hwnd))return false;
            BOOL disable=TRUE;
            suppressed=SUCCEEDED(DwmSetWindowAttribute(window.hwnd,DWMWA_TRANSITIONS_FORCEDISABLED,&disable,sizeof(disable)));
            return suppressed;
        }
        void Reveal(){
            auto send=std::exchange(dispatch,{});
            if(!send||!window.Live()||!IsIconic(window.hwnd))return;
            send();
        }
        void Restore()noexcept{
            if(suppressed&&window.Live()){
                // Set-only attribute: release our override to system-managed
                // transitions, as Job does. A failed Get has no prior value.
                BOOL disable=FALSE;
                DwmSetWindowAttribute(window.hwnd,DWMWA_TRANSITIONS_FORCEDISABLED,&disable,sizeof(disable));
            }
            suppressed=false;
        }
        ~RestoreIntent(){Restore();}
    };
    std::vector<std::unique_ptr<RestoreIntent>> restoring;
    explicit Controller(App &a,bool observe=true):app(a){
        WNDCLASSW wc{};wc.hInstance=GetModuleHandleW(nullptr);wc.lpfnWndProc=Proc;wc.lpszClassName=L"MagicCaptionCloseObserver";RegisterClassW(&wc);
        receiver=CreateWindowExW(0,wc.lpszClassName,L"",0,0,0,0,0,HWND_MESSAGE,nullptr,wc.hInstance,this);if(!receiver)return;WTSRegisterSessionNotification(receiver,NOTIFY_FOR_THIS_SESSION);
        r1.ConfigureEnvironment(receiver);
        if(!observe)return;
        if(RegisterShellHookWindow(receiver))shellMotionMessage=RegisterWindowMessageW(L"SHELLHOOK");
        HANDLE ready=CreateEventW(nullptr,TRUE,FALSE,nullptr);if(!ready)return;
        try{observer=std::thread([this,ready]{MSG message{};PeekMessageW(&message,nullptr,WM_USER,WM_USER,PM_NOREMOVE);observerId=GetCurrentThreadId();hookOwner=this;hook=SetWindowsHookExW(WH_MOUSE_LL,Mouse,GetModuleHandleW(nullptr),0);SetEvent(ready);
            while(!stop&&GetMessageW(&message,nullptr,0,0)>0){TranslateMessage(&message);DispatchMessageW(&message);}if(hook)UnhookWindowsHookEx(hook);hook=nullptr;hookOwner=nullptr;
        });WaitForSingleObject(ready,INFINITE);}catch(...){ }CloseHandle(ready);
    }
    ~Controller(){if(shellMotionMessage)DeregisterShellHookWindow(receiver);stop=true;if(observerId)PostThreadMessageW(observerId,WM_QUIT,0,0);if(observer.joinable())observer.join();Reset(false);if(worker.joinable())worker.join();if(foregroundCapture.joinable())foregroundCapture.join();if(receiver){MSG msg{};for(auto id:{InputMessage,MoveMessage})while(PeekMessageW(&msg,receiver,id,id,PM_REMOVE))delete reinterpret_cast<Input*>(msg.lParam);WTSUnRegisterSessionNotification(receiver);DestroyWindow(receiver);}}
    void BeforePress(POINT point,DWORD time){
        hookDown=point;hookDownTime=time;hookSource=GetAncestor(WindowFromPoint(point),GA_ROOT);
        RECT bounds{};
        bool caption=hookSource&&hookSource==GetForegroundWindow()&&GetWindowRect(hookSource,&bounds);
        UINT scale=caption?GetDpiForWindow(hookSource):0;
        caption=caption&&CaptionArea(bounds,point,scale/96.f);
        hookClientRegion=caption?ClientCaptionHint::Corridor(bounds,scale):RECT{};
        clientRelease=0;
        captionMiss.window=nullptr;
        captionPressTime=time;captionPressTarget=caption?hookSource:nullptr;
    }
    std::shared_ptr<Job> BeforeRelease(POINT point,DWORD time){
        // This is the ONLY synchronous work added to a matching release: cheap
        // cached geometry checks and a single per-window DWM attribute update.
        // UIA, hit-test IPC, capture and compositor work never run in the hook.
        auto started=std::chrono::steady_clock::now();auto job=armed.load();HWND source=hookSource;hookSource=nullptr;
        if(r1.Matches(source))return {}; // The r1 target thread owns its early lease.
        auto miss=[&](wchar_t const *why,HRESULT error=S_OK){
            if(source&&source==captionPressTarget.load())captionMiss.Record(source,time,why,error);
            return std::shared_ptr<Job>{};
        };
        if(!job||!gateEnabled||job->canceled||!job->ready||!job->valid||job->frame.source!=source){
            if(source)++notReadyAtRelease;
            if(source&&source==captionPressTarget.load()&&ClientCaptionHint::Click(hookClientRegion,hookDown,point,time-hookDownTime))
                clientRelease=time;
            return miss(L"not-armed");
        }
        if(!CaptionFrameCurrent(*job,time)){++notReadyAtRelease;return miss(L"frame-age");}
        if(!ReleaseMatches(job->frame.button,hookDown,point,time-hookDownTime)||
           (job->frame.clientHint&&!ClientCaptionHint::Click(job->frame.button,hookDown,point,time-hookDownTime)))
            {++notReadyAtRelease;return miss(L"button-mismatch");}
        RECT current{};
        if(GetForegroundWindow()!=source||GetAncestor(WindowFromPoint(point),GA_ROOT)!=source||!GetWindowRect(source,&current)||!EqualRect(&current,&job->frame.windowRect))
            return miss(L"window-changed");
        if(job->frame.clientHint&&(!EqualRect(&hookClientRegion,&job->frame.button)||
           (IsZoomed(source)!=FALSE)!=job->frame.zoomed))return miss(L"client-changed");
        bool ok=job->Suppress();
        auto us=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-started).count();
        auto old=maxReleaseUs.load();while(us>old&&!maxReleaseUs.compare_exchange_weak(old,us)){}
        if(!ok){++suppressionFailed;return miss(L"suppress-failed",job->suppressResult);}return job;
    }
    static LRESULT CALLBACK Mouse(int code,WPARAM w,LPARAM l){
        auto self=hookOwner;
        if(code==HC_ACTION&&self&&(w==WM_RBUTTONDOWN||w==WM_MBUTTONDOWN)){
            auto data=reinterpret_cast<MSLLHOOKSTRUCT*>(l);
            if(!(data->flags&(LLMHF_INJECTED|LLMHF_LOWER_IL_INJECTED)))
                PostMessageW(self->receiver,InterruptMessage,static_cast<WPARAM>(data->pt.x),static_cast<LPARAM>(data->pt.y));
        }
        if(code==HC_ACTION&&self&&(w==WM_MOUSEMOVE||w==WM_LBUTTONDOWN||w==WM_LBUTTONUP)){
            auto data=reinterpret_cast<MSLLHOOKSTRUCT*>(l);
            if(!(data->flags&(LLMHF_INJECTED|LLMHF_LOWER_IL_INJECTED))){
                if(w==WM_MOUSEMOVE&&Recent(self->lastMoveTime,data->time,HoverMessageMs-1))return CallNextHookEx(nullptr,code,w,l);
                if(w==WM_MOUSEMOVE){
                    self->lastMoveTime=data->time;
                    HWND foreground=GetForegroundWindow();RECT bounds{};
                    bool nearCaption=foreground&&GetWindowRect(foreground,&bounds)&&CaptionArea(bounds,data->pt,GetDpiForWindow(foreground)/96.f,true);
                    if(!std::exchange(self->hookNearCaption,nearCaption)&&!nearCaption)return CallNextHookEx(nullptr,code,w,l);
                }
                if(w==WM_LBUTTONDOWN)self->BeforePress(data->pt,data->time);
                auto release=w==WM_LBUTTONUP?self->BeforeRelease(data->pt,data->time):std::shared_ptr<Job>{};
                auto value=new(std::nothrow) Input{data->pt,data->time,w==WM_LBUTTONDOWN,release};
                if(!value||!PostMessageW(self->receiver,w==WM_MOUSEMOVE?MoveMessage:InputMessage,0,reinterpret_cast<LPARAM>(value))){if(release)release->Cancel();delete value;}
            }
        }
        return CallNextHookEx(nullptr,code,w,l);
    }
    bool R1FixturePolicy()const{
#ifdef MAGIC_WINDOW_MOTION_R1_TESTING
        if(r1.fixturePolicy){
            wchar_t own[256]{},inputName[256]{};DWORD bytes=0;auto input=OpenInputDesktop(0,FALSE,DESKTOP_READOBJECTS);
            bool privateDesktop=input&&GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()),UOI_NAME,own,sizeof(own),&bytes)&&
                GetUserObjectInformationW(input,UOI_NAME,inputName,sizeof(inputName),&bytes)&&wcscmp(own,inputName)!=0;
            if(input)CloseDesktop(input);
            return privateDesktop&&!NativeLowPower(app.model)&&Bool(app.model.preferences,L"windowAnimations",true);
        }
#endif
        return false;
    }
    bool Allowed()const{HIGHCONTRASTW high{sizeof(high)};SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(high),&high,0);return !locked&&!app.stopping&&!app.deviceRecoveryPending&&!app.graphics.warp&&app.model.preferences&&(NativeMotion(app.model)||R1FixturePolicy())&&!(high.dwFlags&HCF_HIGHCONTRASTON)&&!GetSystemMetrics(SM_REMOTESESSION);}
    static bool SystemWindowMotion(){
        ANIMATIONINFO settings{sizeof(settings)};
        return !SystemParametersInfoW(SPI_GETANIMATION,sizeof(settings),&settings,0)||settings.iMinAnimate!=0;
    }
    auto Profile(bool restore)const{return NativeWindowMotion::ReadProfile(app.model.preferences,restore);}
    bool MinimizeAllowed()const{return Profile(false)&&(SystemWindowMotion()||R1FixturePolicy());}
    bool RestoreAllowed()const{return Profile(true)&&(SystemWindowMotion()||R1FixturePolicy());}
    bool WantsWindowImages()const{return (Profile(false)||Profile(true))&&(SystemWindowMotion()||R1FixturePolicy());}
    bool DockOutcome(HWND target,wchar_t const *action,wchar_t const *result,bool custom,
                     std::shared_ptr<Job> const &job={},wchar_t const *frameReason=nullptr,HRESULT error=S_OK)noexcept{
        if(app.parent||!app.model.fixtureRoot.empty())try{
            JsonObject detail;
            Put(detail,L"action",std::wstring(action));
            Put(detail,L"result",std::wstring(result));
            detail.Insert(L"custom",JsonValue::CreateBooleanValue(custom));
            WINDOWPLACEMENT placement{sizeof(placement)};
            if(GetWindowPlacement(target,&placement)){
                bool maximized=IsZoomed(target)||(IsIconic(target)&&(placement.flags&WPF_RESTORETOMAXIMIZED));
                detail.Insert(L"maximized",JsonValue::CreateBooleanValue(maximized));
            }
            if(std::wstring_view(action)==L"system-minimize"&&target&&captionMiss.window.load()==target&&
               Recent(captionMiss.when.load(),GetTickCount(),ConfirmMs+150)){
                auto reason=captionMiss.reason.load();
                auto resultCode=captionMiss.result.load();
                if(reason&&captionMiss.window.load()==target){
                    Put(detail,L"captionFallback",std::wstring(reason));
                    if(FAILED(resultCode))Put(detail,L"captionHResult",static_cast<double>(resultCode));
                }
            }
            if(frameReason)Put(detail,L"frameReason",std::wstring(frameReason));
            if(FAILED(error))Put(detail,L"hresult",static_cast<double>(error));
            wchar_t windowClass[96]{};
            GetClassNameW(target,windowClass,static_cast<int>(std::size(windowClass)));
            if(wcsncmp(windowClass,L"HwndWrapper[",12)==0)windowClass[11]=0;
            Put(detail,L"windowClass",std::wstring(windowClass));
            DWORD pid=0;
            GetWindowThreadProcessId(target,&pid);
            Put(detail,L"pid",static_cast<double>(pid));
            if(job){
                if(job->ready.load(std::memory_order_acquire)&&job->frame.clientHint)
                    detail.Insert(L"observedClientCaption",JsonValue::CreateBooleanValue(true));
                Put(detail,L"requestId",static_cast<double>(job->generation));
                if(job->queuedAt)Put(detail,L"elapsedMs",static_cast<double>(GetTickCount64()-job->queuedAt));
                if(job->ready.load(std::memory_order_acquire)){
                    Put(detail,L"captureResult",std::wstring(job->captureResult));
                    detail.Insert(L"retried",JsonValue::CreateBooleanValue(job->retriedCapture));
                    Put(detail,L"captureMs",static_cast<double>(static_cast<DWORD>(job->capturedAt-static_cast<DWORD>(job->queuedAt))));
                }
            }
            app.Telemetry(L"window-motion",detail);
        }catch(...){}
        return custom;
    }
    void Cancel(bool dispatch=true,bool releaseTransition=true,bool nativeFrame=false){
        waitingProbe.reset();
        auto job=std::exchange(pending,{});
        armed.store(nullptr);
        stagedMinimize.reset();
        if(receiver){
            KillTimer(receiver,ConfirmTimer);
            KillTimer(receiver,ProbeTimer);
            KillTimer(receiver,DockTimer);
        }
        if(!job)return;
        if(job->released&&job->ready.load(std::memory_order_acquire)&&job->frame.clientHint&&
           clientHint.owner.hwnd==job->frame.source&&!IsIconic(job->frame.source))clientHint={};
        if(releaseTransition&&job->transitionPicture)Interrupt(job->frame.source);
        if(releaseTransition)job->Cancel(nativeFrame);
        else job->canceled=true;
        if(dispatch&&!app.stopping&&job->dispatch){
            if(!job->ownedClose)++dockFallback;
            auto send=std::move(job->dispatch);
            send();
            auto action=job->ownedClose?L"settings-close":L"dock-minimize";
            DockOutcome(job->frame.source,action,L"cancelled",false,job);
        }
    }
    void Reset(bool dispatch=true){
        R1Disable();
        gateEnabled=false;
        Cancel(dispatch);
        effect.Reset();
        player.Clear();
        foregroundFrameTarget=captionWarmTarget=nullptr;
        foregroundCaptionWarm=false;captionWarmAt=0;
        foregroundFrame.reset();
        watchedWindows.clear();
        clientHint={};clientRelease=0;
        publishedWindows.clear();
        stateTimerPending=false;
        if(receiver){KillTimer(receiver,StateTimer);KillTimer(receiver,ForegroundFrameTimer);KillTimer(receiver,ForegroundExpiryTimer);}
        auto abandoned=std::exchange(restoring,{});
        if(receiver){KillTimer(receiver,CloseTimer);KillTimer(receiver,MotionTimer);}
        if(dispatch&&!app.stopping)for(auto &intent:abandoned){intent->Restore();intent->Reveal();}
    }
    void PrepareOptedInTarget(HWND target){
        // This explicit request is distinct from title-bar foreground prefetch.
        // All target, identity, permission and consent gates precede any capture.
        if(!receiver||!r1.Matches(target)||!Allowed()||!WantsWindowImages()||!NativeWindowMotion::TopLevelCandidate(target))return;
        if(!r1.Ready()){r1.Bind(target);return;}
        if(MagicMotionR1::Window(r1.binding->data->config.source)!=target||!r1.binding->Live())return;
        if(r1Staged||r1Ready)return;
        if(FreshForegroundFrame(target)&&R1PrepareMinimize())return;
        foregroundFrameTarget=target;foregroundCaptionWarm=true;
        SetTimer(receiver,ForegroundFrameTimer,1,nullptr);
    }
    void WarmDockTarget(HWND target){
        // Called on an icon boundary, never on the Dock animation tick.
        // Don't warm background group members, an R1 target, or a live effect.
        if(!target||pending||r1.Matches(target)||target!=GetForegroundWindow()||
           IsIconic(target)||HasMotionOwner(target)||!MinimizeAllowed())return;
        QueueForegroundFrame(target,true);
        // Save a timer turn at the maximized icon boundary. The window read
        // still runs on the worker and is shared with an immediate click.
        if(foregroundFrameTarget==target&&foregroundCaptionWarm&&foregroundCaptureDone&&IsZoomed(target)){
            KillTimer(receiver,ForegroundFrameTimer);
            CaptureForegroundFrame();
        }
    }
    // Restored windows can overlap the Dock too. Reuse the existing single
    // capture slot while the semantic hit test runs. The point only schedules
    // preparation; it can never acquire the transition lease.
    void WarmCaption(HWND target,RECT const &bounds){
        if(!foregroundCaptureDone||pending||r1.Matches(target))return;
        if(auto image=FreshForegroundFrame(target);image&&EqualRect(&bounds,&image->frame.windowRect))return;
        if(captionWarmTarget==target&&GetTickCount64()-captionWarmAt<FrameAgeMs&&
           foregroundFrame&&foregroundFrame->frame.source==target&&
           (!foregroundFrame->ready.load(std::memory_order_acquire)||!foregroundFrame->valid||
            EqualRect(&bounds,&foregroundFrame->frame.windowRect)))return;
        KillTimer(receiver,ForegroundFrameTimer);
        captionWarmTarget=foregroundFrameTarget=target;
        captionWarmAt=GetTickCount64();
        foregroundCaptionWarm=true;
        CaptureForegroundFrame();
    }
    void QueueForegroundFrame(HWND target,bool caption=false){
        if(r1.Matches(target)){PrepareOptedInTarget(target);return;}
        if(!observerId||!receiver||!target||target!=GetForegroundWindow()||
           !Allowed()||!WantsWindowImages()||!NativeWindowMotion::TopLevelCandidate(target))return;
        // One capture after a foreground/resize event. Recent mouse gestures
        // keep their own worker and do not wait for this speculative frame.
        if(caption){
            auto now=GetTickCount64();
            if((target==captionWarmTarget&&now-captionWarmAt<FrameAgeMs)||FreshForegroundFrame(target))return;
            captionWarmTarget=target;captionWarmAt=now;
        }
        foregroundFrameTarget=target;foregroundCaptionWarm=caption;
        SetTimer(receiver,ForegroundFrameTimer,caption?1:120,nullptr);
    }
    void CaptureForegroundFrame(){
        auto target=std::exchange(foregroundFrameTarget,nullptr);
        bool caption=std::exchange(foregroundCaptionWarm,false);
        bool r1Target=r1.Matches(target);
        if(!target||(r1Target?(!r1.Ready()||MagicMotionR1::Window(r1.binding->data->config.source)!=target):target!=GetForegroundWindow())||pending||!foregroundCaptureDone||!Allowed()||!WantsWindowImages())return;
        // A foreground change can race the state timer. Let a confirmed
        // minimize consume its own pixels before replacing the single slot.
        if(foregroundFrame&&foregroundFrame->frame.source!=target){
            auto previous=foregroundFrame->frame.source;
            auto watch=watchedWindows.find(previous);
            if(watch!=watchedWindows.end()&&watch->second.confirmUntil&&IsIconic(previous)){
                if(NativeRenderScope::busy)return;
                ConfirmObservedMinimize();
            }
        }
        if(foregroundCapture.joinable())foregroundCapture.join();
        auto frame=std::make_shared<Job>();
        frame->frame.source=target;frame->frame.action=Action::Minimize;
        if(r1Target)frame->r1Epoch=r1.binding->data->config.epoch;
        foregroundFrame=frame;
        SetTimer(receiver,ForegroundExpiryTimer,FrameAgeMs+120,nullptr);
        foregroundCaptureDone=false;
        auto r1Binding=r1Target?r1.binding:std::shared_ptr<NativeWindowMotionR1::Binding>{};
        try{
            std::promise<void> done;
            frame->foregroundReady=done.get_future().share();
            foregroundCapture=std::thread([this,frame,caption,r1Target,r1Binding,done=std::move(done)]()mutable{
                try{
                    auto &source=frame->frame;
                    // A failed client-caption hit test can still produce real
                    // window pixels before the Shell request, off the UI thread.
                    if(r1Target)frame->valid=CaptureR1Window(source,r1Binding);
                    else if(Source(source)&&CaptureArea(source)){
                        if(caption||!source.shellOverlap){
                            frame->valid=Capture(source,&frame->captureResult);
                            if(frame->valid)frame->captureResult=L"ready";
                        }else frame->captureResult=L"overlay-skip";
                    }
                }catch(...){frame->valid=false;}
                frame->capturedAt=GetTickCount();
                frame->ready.store(true,std::memory_order_release);
                done.set_value();
                foregroundCaptureDone=true;
                if(r1Target)PostMessageW(receiver,R1FrameMessage,0,0);
            });
        }catch(...){foregroundFrame.reset();foregroundCaptureDone=true;}
    }
    static bool CaptureR1Window(Frame &source,std::shared_ptr<NativeWindowMotionR1::Binding> const &binding){
        // One explicitly opted-in target can be prefetched without changing
        // foreground ownership. Always use the real HWND, never screen pixels.
        if(!binding||!binding->Live()||!Source(source)||!NativeWindowMotion::TopLevelCandidate(source.source))return false;
        int width=source.rect.right-source.rect.left,height=source.rect.bottom-source.rect.top;
        if(width<=0||height<=0)return false;
        double scale=std::min(1.,std::sqrt(static_cast<double>(NativeWindowMotion::SnapshotLimit)/(static_cast<double>(width)*height*4)));
        source.width=std::max(1u,static_cast<UINT>(width*scale));source.height=std::max(1u,static_cast<UINT>(height*scale));
        source.radius=8*GetDpiForWindow(source.source)/96.f;source.shellOverlap=true;
        if(!CaptureWindowPixels(source,GetTickCount64()+100))return false;
        Frame after;after.source=source.source;after.action=Action::Minimize;
        return binding->Live()&&Source(after)&&source.identity.Live()&&EqualRect(&source.rect,&after.rect)&&EqualRect(&source.windowRect,&after.windowRect)&&
            EqualRect(&source.placement,&after.placement);
    }
    std::shared_ptr<Job> FreshForegroundFrame(HWND target)const{
        auto frame=foregroundFrame;
        if(r1.Matches(target)&&(!r1.Ready()||!frame||frame->r1Epoch!=r1.binding->data->config.epoch))return {};
        if(!frame||!frame->ready.load(std::memory_order_acquire)||!frame->valid||
           frame->frame.source!=target||!frame->frame.identity.Live()||
           !Recent(frame->capturedAt,GetTickCount(),FrameAgeMs))return {};
        return frame;
    }
    // Access to incomplete frames is limited to immutable fields until the
    // worker publishes ready. Dock and caption workers can join the same read.
    // No wait occurs on the UI or hook thread, or beyond a command deadline.
    static bool AwaitForeground(std::shared_ptr<Job> const &candidate,HWND target,ULONGLONG deadline){
        if(!candidate||candidate->frame.source!=target||candidate->canceled)return false;
        if(!candidate->ready.load(std::memory_order_acquire)){
            auto now=GetTickCount64();
            if(!candidate->foregroundReady.valid()||now>=deadline||
               candidate->foregroundReady.wait_for(std::chrono::milliseconds(deadline-now))!=std::future_status::ready||
               !candidate->ready.load(std::memory_order_acquire))return false;
        }
        return !candidate->canceled&&candidate->valid&&candidate->frame.identity.Live()&&
            Recent(candidate->capturedAt,GetTickCount(),FrameAgeMs);
    }
    static bool ReuseForegroundPixels(Frame &next,Frame const &previous){
        if(next.source!=previous.source||next.pid!=previous.pid||next.identity.thread!=previous.identity.thread||
           !EqualRect(&next.rect,&previous.rect)||!EqualRect(&next.windowRect,&previous.windowRect)||
           !EqualRect(&next.sourceBounds,&previous.sourceBounds)||!EqualRect(&next.placement,&previous.placement)||
           previous.pixels.empty())return false;
        next.width=previous.width;next.height=previous.height;next.pixels=previous.pixels;
        return true;
    }
    std::shared_ptr<NativeWindowMotion::Snapshot> UploadSnapshot(Frame const &frame){
        auto snapshot=std::make_shared<NativeWindowMotion::Snapshot>();
        snapshot->window=frame.identity;snapshot->visible=frame.sourceBounds;
        snapshot->outer=frame.windowRect;snapshot->frame=frame.rect;snapshot->placement=frame.placement;
        float radius=frame.radius*frame.width/(frame.rect.right-frame.rect.left);
        snapshot->image=NativeWindowMotion::Upload(app.graphics,frame.width,frame.height,frame.pixels,radius);
        return snapshot;
    }
    bool RetainForegroundFrame(HWND window,wchar_t const **reason=nullptr){
        auto fail=[&](wchar_t const *why){if(reason)*reason=why;return false;};
        auto candidate=foregroundFrame;
        if(!candidate)return fail(L"missing");
        // source is initialized before the worker starts; every other Frame
        // field is read only after its release/acquire ready publication.
        if(candidate->frame.source!=window)return fail(L"wrong-window");
        auto use=candidate->restoreFrameUse.load();
        if(use==Job::FrameUse::Revoked||(candidate->canceled&&use!=Job::FrameUse::NativeHandoff))
            return fail(L"cancelled");
        if(!candidate->ready.load(std::memory_order_acquire))return fail(L"capture-pending");
        auto frame=FreshForegroundFrame(window);
        if(!frame){
            if(!candidate->valid)return fail(std::wstring_view(candidate->captureResult)==L"overlay-skip"?L"overlay-skip":L"capture-failed");
            if(!candidate->frame.identity.Live())return fail(L"identity-changed");
            if(!Recent(candidate->capturedAt,GetTickCount(),FrameAgeMs))return fail(L"stale");
            return fail(L"unavailable");
        }
        if(!IsIconic(window))return fail(L"not-minimized");
        if(!NativeWindowMotion::TopLevelCandidate(window,true,true))return fail(L"ineligible");
        WINDOWPLACEMENT placement{sizeof(placement)};
        if(!GetWindowPlacement(window,&placement))return fail(L"placement-unavailable");
        if(!EqualRect(&frame->frame.placement,&placement.rcNormalPosition))return fail(L"placement-changed");
        // Restore already requires a complete destination. Never retain a
        // cropped/empty image that would fail that established handoff.
        if(!EqualRect(&frame->frame.rect,&frame->frame.sourceBounds))return fail(L"cropped");
        if(frame->frame.pixels.empty()||!frame->frame.width||!frame->frame.height||IsRectEmpty(&frame->frame.rect))
            return fail(L"empty");
        try{
            player.Remember(UploadSnapshot(frame->frame));
            if(foregroundFrame==frame){foregroundFrame.reset();KillTimer(receiver,ForegroundExpiryTimer);}
            ScheduleMotion();
            if(reason)*reason=L"retained";
            return true;
        }catch(...){return fail(L"upload-failed");}
    }
    bool RunFrame(std::shared_ptr<Job> const &job,bool allowMinimize,bool approach=false){
        if(!workerDone)return false;
        if(worker.joinable())worker.join();
        if(!job->command&&allowMinimize&&
           CaptionWarmCandidate(job->queuedRect,job->frame.down,GetDpiForWindow(job->frame.source)/96.f,
                                approach&&IsZoomed(job->frame.source)))
            WarmCaption(job->frame.source,job->queuedRect);
        auto previous=FreshForegroundFrame(job->frame.source);
        if(!previous&&(job->command||allowMinimize)&&!job->ownedClose&&!r1.Matches(job->frame.source)&&
           foregroundFrame&&foregroundFrame->frame.source==job->frame.source&&
           !foregroundFrame->r1Epoch&&foregroundFrame->foregroundReady.valid())previous=foregroundFrame;
        pending=job;
        job->queuedAt=GetTickCount64();
        workerDone=false;
        try{
            worker=std::thread([this,job,allowMinimize,approach,previous,hint=clientHint]{
                auto com=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
                try{
                    if(job->origin||job->flushBeforeCapture)DwmFlush();
                    auto capture=[&]{
                        if(job->canceled)return false;
                        job->captureResult=L"source-or-caption";
                        if(job->command){
                            if(!Source(job->frame))return false;
                            job->captureResult=L"capture-area";
                            if(!CaptureArea(job->frame))return false;
                        }else{
                            if(!Probe(job->frame,allowMinimize,approach,hint)||job->canceled)return false;
                            job->captionHit.store(true,std::memory_order_release);
                        }
                        if(previous&&job->frame.action==Action::Minimize&&
                           AwaitForeground(previous,job->frame.source,job->command?job->dispatchDeadline:job->queuedAt+DockPrepareAfterPreviewMs)&&
                           !job->canceled&&ReuseForegroundPixels(job->frame,previous->frame)){
                            job->captureResult=L"ready-foreground";
                            return !job->canceled;
                        }
                        job->captureResult=L"capture-pixels";
                        if(job->canceled||!Capture(job->frame,&job->captureResult,job->dispatchDeadline)||job->canceled)return false;
                        job->captureResult=(job->frame.shellOverlap||job->frame.windowSurface)?L"ready-window":L"ready";
                        return true;
                    };
                    job->valid=capture();
                    RECT still{};
                    if(!job->valid&&job->command&&!job->canceled&&GetTickCount64()+16<job->dispatchDeadline&&
                       GetForegroundWindow()==job->frame.source&&GetWindowRect(job->frame.source,&still)&&
                       EqualRect(&still,&job->queuedRect)){
                        // Just-restored windows and collapsing Dock surfaces may
                        // still be changing in DWM. Retry once off the UI thread.
                        job->retriedCapture=true;
                        DwmFlush();
                        if(GetTickCount64()<job->dispatchDeadline)job->valid=capture();
                    }
                }catch(...){job->valid=false;job->captureResult=L"capture-error";}
                if(SUCCEEDED(com))CoUninitialize();
                job->capturedAt=GetTickCount();
                job->ready.store(true,std::memory_order_release);
                if(job->valid&&!job->canceled&&!job->command&&job->frame.action==Action::Close){
                    armed.store(job);
                    if(job->canceled){
                        auto expected=job;
                        armed.compare_exchange_strong(expected,nullptr);
                    }else ++prepared;
                }
                workerDone=true;
                PostMessageW(receiver,ReadyMessage,job->generation,0);
            });
        }catch(...){
            workerDone=true;
            pending.reset();
            return false;
        }
        return true;
    }
    void Prepare(Input const &input,bool pressed){
        waitingProbe.reset();
        if(!Recent(input.time,GetTickCount(),150))return;
        HWND target=GetAncestor(WindowFromPoint(input.point),GA_ROOT);
        if(!target||target!=GetForegroundWindow())return;
        if(r1.Matches(target)){QueueForegroundFrame(target,true);return;}
        if(HasMotionOwner(target))return;
        RECT bounds{};
        float dpi=GetDpiForWindow(target)/96.f;
        if(!GetWindowRect(target,&bounds)||!CaptionArea(bounds,input.point,dpi,!pressed))return;
        if(!workerDone){
            if(!pending)waitingProbe=CaptionProbe{NativeWindowMotion::WindowIdentity::Read(target),
                                                {input.point,input.time,pressed},generation};
            return;
        }
        if(!pressed&&target==lastProbeTarget&&Recent(lastProbeTime,input.time,85)&&
           std::abs(lastProbePoint.x-input.point.x)<8*dpi&&std::abs(lastProbePoint.y-input.point.y)<8*dpi)return;
        gateEnabled=Allowed();
        if(!gateEnabled)return;
        lastProbeTarget=target;
        lastProbeTime=input.time;
        lastProbePoint=input.point;
        auto job=std::make_shared<Job>();
        job->frame.source=target;
        job->frame.down=input.point;
        job->queuedRect=bounds;
        job->pressed=pressed;
        job->down=input.point;
        job->downTime=input.time;
        job->generation=++generation;
        RECT visible{};
        if(MinimizeAllowed()&&dockAnchor&&NativeWindowMotion::MotionRect(target,visible))
            job->anchor=dockAnchor(target,visible);
        if(!RunFrame(job,job->anchor.has_value(),!pressed))return;
        if(!SetTimer(receiver,ConfirmTimer,pressed?ClickMs+ConfirmMs:FrameAgeMs,nullptr))Cancel();
    }
    std::optional<Input> TakeWaitingProbe(unsigned finished){
        if(!waitingProbe||waitingProbe->generation!=finished)return {};
        auto retry=std::exchange(waitingProbe,std::nullopt);
        auto const &input=retry->input;
        if(pending||generation!=finished||!workerDone||!Recent(input.time,GetTickCount(),150)||
           !retry->source.Live()||retry->source.hwnd!=GetForegroundWindow()||
           GetAncestor(WindowFromPoint(input.point),GA_ROOT)!=retry->source.hwnd)return {};
        return input;
    }
    bool QueueDockCapture(std::shared_ptr<Job> const &job){
        // Flush the preview removal off-thread so it cannot enter the window texture.
        job->flushBeforeCapture=finishDockPreview&&finishDockPreview();
        unsigned wait=job->flushBeforeCapture?DockPrepareAfterPreviewMs:DockPrepareMs;
        job->dispatchDeadline=GetTickCount64()+wait;
        if(job->transitionPicture){
            pending=job;job->queuedAt=GetTickCount64();job->capturedAt=GetTickCount();
            job->captureResult=L"ready-motion-picture";job->valid=true;
            job->ready.store(true,std::memory_order_release);
        }else if(!RunFrame(job,true))return false;
        if(!SetTimer(receiver,DockTimer,job->transitionPicture?1:wait,nullptr))Cancel();
        return true;
    }
    bool QueueOwnedClose(HWND target,ULONGLONG deadline,std::function<void()> reply){
        auto now=GetTickCount64();
        DWORD pid=0;
        GetWindowThreadProcessId(target,&pid);
        if(!app.parent||pid!=app.parent||!GetPropW(target,L"MagicCommunity.SettingsWindow")||
           !receiver||deadline<=now||!Allowed()||!workerDone||
           GetForegroundWindow()!=target||(pending&&pending->suppressed))return false;
        RECT visible{};
        if(!NativeWindowMotion::MotionRect(target,visible))return false;
        Cancel();
        Interrupt(target);
        auto job=std::make_shared<Job>();
        job->frame.source=target;
        job->frame.completeWindow=true;
        job->frame.action=Action::Close;
        job->command=true;
        job->ownedClose=true;
        job->generation=++generation;
        job->dispatch=std::move(reply);
        job->dispatchDeadline=std::min(deadline,now+128);
        if(!GetWindowRect(target,&job->queuedRect)||!RunFrame(job,false))return false;
        auto beforeTimer=GetTickCount64();
        if(beforeTimer>=job->dispatchDeadline||!SetTimer(receiver,DockTimer,static_cast<UINT>(job->dispatchDeadline-beforeTimer),nullptr))
            Cancel();
        return true;
    }
    bool DockMinimize(HWND target,DockPoint point,std::function<void()> const &send){
        if(r1.Matches(target)){
            R1PrepareMinimize();
            if(r1Staged&&r1Ticket.operation==MagicMotionR1::Operation::Minimize){send();return true;}
            ++r1Fallback;return false;
        }
        if(pending&&pending->command&&!pending->ownedClose&&!pending->shellRequest&&pending->requestWindow.hwnd==target){
            auto job=pending;
            bool current=job->released?Recent(job->upTime,GetTickCount(),ConfirmMs):
                GetTickCount64()<=job->dispatchDeadline;
            if(!job->canceled&&job->requestWindow.Live()&&current&&
               (!job->ready.load(std::memory_order_acquire)||job->valid)&&
               receiver&&Allowed()&&MinimizeAllowed()){
                // Same direction, same live transaction: keep its original dispatch,
                // prepared first frame and DWM owner. A reverse goes through DockRestore.
                DockOutcome(target,L"dock-minimize",L"coalesced",false,job);
                return true;
            }
            // A failed/expired request must not dispatch after the fresh native fallback.
            Cancel(false);
        }
        auto pose=player.ProgressBefore(target,false,Profile(false).style);
        auto previous=LiveMotionPicture(target);
        // A fallback still retires the old owner. An accepted reverse keeps its
        // cover until SendDock has staged the replacement, without a new capture.
        struct Retire {Controller &self;HWND target;bool accepted=false;
            ~Retire(){if(!accepted)self.Interrupt(target);}} retire{*this,target};
        if(!previous)Interrupt(target);
        if(!receiver||!Allowed()||!MinimizeAllowed())return false;
        if(!workerDone||(pending&&pending->suppressed)||(player.live.size()>=NativeWindowMotion::MaxScenes&&!previous))
            return DockOutcome(target,L"dock-minimize",L"busy",false);
        RECT rect{},captureWindow{};
        if(GetForegroundWindow()!=target)return DockOutcome(target,L"dock-minimize",L"foreground-changed",false);
        if(!GetWindowRect(target,&captureWindow)||!NativeWindowMotion::TopLevelCandidate(target)||
           IsIconic(target)||!NativeWindowMotion::MotionRect(target,rect))
            return DockOutcome(target,L"dock-minimize",L"window",false);
        if(!NativeWindowMotion::OnDockDisplay(rect,point))return DockOutcome(target,L"dock-minimize",L"display",false);
        Cancel();
        auto job=std::make_shared<Job>();
        job->frame.source=target;
        job->frame.action=Action::Minimize;
        job->command=true;
        job->queuedRect=captureWindow;
        job->anchor=point;
        job->origin=pose;
        if(previous){
            auto &frame=job->frame;
            if(!Source(frame)||!EqualRect(&frame.sourceBounds,&previous->visible)||
               !EqualRect(&frame.windowRect,&previous->outer)||!EqualRect(&frame.placement,&previous->placement))return false;
            frame.rect=previous->frame;job->transitionPicture=previous;
        }
        job->requestWindow=NativeWindowMotion::WindowIdentity::Read(target);
        job->generation=++generation;
        job->dispatch=send;
        if(!QueueDockCapture(job))return DockOutcome(target,L"dock-minimize",L"capture-start",false);
        ++dockQueued;
        retire.accepted=true;
        return true;
    }
    bool DockRestore(HWND target,DockPoint point,std::function<void()> const &send){
        if(r1.Matches(target)){
            if(R1ResearchRestoreAllowed()){
                ++r1ResearchRestore;
                if(R1PrepareFixtureRestore(target,point)){send();return true;}
                ++r1Fallback;return false;
            }
            // The production r1 contract supports early MINIMIZE only. Keep
            // the established delayed-Reveal restore path below. An unfinished
            // early lease must release before that path can own suppression;
            // a rapid reverse remains an immediate native fallback, no wait.
            ++r1LegacyRestore;
            bool earlyLease=r1.binding&&MagicMotionR1::Read(r1.binding->data->restorePending);
            R1Cancel();
            if(earlyLease){player.Interrupt(target);++r1Fallback;return false;}
        }
        if(std::any_of(restoring.begin(),restoring.end(),[&](auto const &intent){
            return intent->window.hwnd==target&&intent->window.Live();
        }))return true;
        if(pending&&pending->frame.source==target&&!pending->ownedClose&&pending->released&&
           pending->ready.load(std::memory_order_acquire)&&pending->valid&&pending->suppressed&&IsIconic(target))
            TryStart(); // Confirm the already-covered minimize before reversing it.
        if(pending&&pending->frame.source==target){
            // A newer restore supersedes a still-confirming minimize/caption
            // preparation. Do not dispatch that older command on cancellation.
            if(pending->ownedClose)return DockOutcome(target,L"dock-restore",L"close-pending",false);
            Cancel(false);
        }
        auto pose=player.ProgressBefore(target,true,Profile(true).style);
        // Keep the old visual through replacement preparation. Its transition
        // lease is released separately, before the new one is acquired.
        struct Retire {Controller &self;HWND target;bool accepted=false;
            ~Retire(){if(!accepted)self.Interrupt(target);}} retire{*this,target};
        if(!receiver||!Allowed()||!RestoreAllowed())return false;
        if(NativeRenderScope::busy)return DockOutcome(target,L"dock-restore",L"busy",false);
        if(!IsIconic(target)||!NativeWindowMotion::TopLevelCandidate(target,true,true))
            return DockOutcome(target,L"dock-restore",L"window",false);
        auto picture=player.Recall(target);
        WINDOWPLACEMENT placement{sizeof(placement)};
        if(!GetWindowPlacement(target,&placement))return DockOutcome(target,L"dock-restore",L"placement",false);
        wchar_t const *frameReason=L"missing";
        if(!picture){
            auto found=watchedWindows.find(target);
            if(found==watchedWindows.end())frameReason=L"observation-missing";
            else if(!found->second.confirmUntil)frameReason=L"observation-closed";
            else if(GetTickCount64()>found->second.confirmUntil)frameReason=L"observation-expired";
            else if(!found->second.identity.Live())frameReason=L"identity-changed";
            else if(RetainForegroundFrame(target,&frameReason)){
                // This click arrived before StateTimer. Consume only the same
                // live observation, without waiting or starting another capture.
                found->second.iconic=true;found->second.confirmUntil=0;
                picture=player.Recall(target);
            }
        }
        if(!picture)return DockOutcome(target,L"dock-restore",L"no-frame",false,{},frameReason);
        if(!EqualRect(&picture->frame,&picture->visible))
            return DockOutcome(target,L"dock-restore",L"no-frame",false,{},L"cropped");
        if(!EqualRect(&picture->placement,&placement.rcNormalPosition))
            return DockOutcome(target,L"dock-restore",L"no-frame",false,{},L"placement-changed");
        if(!NativeWindowMotion::OnDockDisplay(picture->visible,point))
            return DockOutcome(target,L"dock-restore",L"display",false);
        if(player.Conflicts(picture->frame,target))
            return DockOutcome(target,L"dock-restore",L"overlap",false);
        wchar_t const *phase=L"prepare";
        try{
            auto profile=Profile(true);
            auto view=player.Prepare(picture,point,profile,true,pose);
            if(!view)return DockOutcome(target,L"dock-restore",L"prepare",false);
            auto intent=std::make_unique<RestoreIntent>();
            intent->window=picture->window;
            intent->dispatch=send;
            ReleaseMotionTransitions(target);
            if(!intent->Suppress())return DockOutcome(target,L"dock-restore",L"suppression",false);
            phase=L"preview";
            if(finishDockPreview)finishDockPreview();
            restoring.reserve(restoring.size()+1);
            phase=L"animate-or-present";
            if(!player.Play(app.graphics,std::move(view)))return DockOutcome(target,L"dock-restore",L"play",false);
            auto &scene=*player.live.back();
            intent->revealAt=scene.deadline-20;
            scene.deadline=intent->revealAt+ConfirmMs;
            restoring.push_back(std::move(intent));
            player.Forget(target);
        }catch(winrt::hresult_error const &error){
            Interrupt(target);
            return DockOutcome(target,L"dock-restore",L"play-error",false,{},phase,static_cast<HRESULT>(error.code()));
        }catch(...){Interrupt(target);return DockOutcome(target,L"dock-restore",L"play-error",false,{},phase);}
        retire.accepted=true;
        ScheduleMotion();
        return DockOutcome(target,L"dock-restore",L"started",true);
    }
    std::shared_ptr<NativeWindowMotion::Snapshot> LiveMotionPicture(HWND window)const{
        if(!IsWindowVisible(window)||IsIconic(window))return {};
        RECT outer{},visible{};WINDOWPLACEMENT placement{sizeof(placement)};
        if(!GetWindowRect(window,&outer)||!NativeWindowMotion::MotionRect(window,visible)||
           !GetWindowPlacement(window,&placement))return {};
        for(auto const &view:player.live){
            auto const &picture=view->snapshot;
            if(view->opening&&!view->sourceClosed&&picture->window.hwnd==window&&picture->window.Live()&&
               Recent(view->began,GetTickCount(),FrameAgeMs)&&EqualRect(&picture->frame,&picture->visible)&&
               EqualRect(&picture->outer,&outer)&&EqualRect(&picture->visible,&visible)&&
               EqualRect(&picture->placement,&placement.rcNormalPosition))return picture;
        }
        return {};
    }
    void ReleaseMotionTransitions(HWND window){
        for(auto &view:player.live)if(view->snapshot->window.hwnd==window){
            auto release=std::exchange(view->releaseTransition,{});
            if(release)release();
        }
        std::erase_if(restoring,[&](auto const &intent){
            if(intent->window.hwnd!=window)return false;
            intent->dispatch={};intent->Restore();return true;
        });
    }
    bool HasMotionOwner(HWND window)const{
        return std::any_of(restoring.begin(),restoring.end(),[&](auto const &intent){
            return intent->window.hwnd==window&&intent->window.Live();
        })||std::any_of(player.live.begin(),player.live.end(),[&](auto const &scene){
            return scene->snapshot->window.hwnd==window&&scene->snapshot->window.Live();
        });
    }
    bool StageDockMotion(std::shared_ptr<Job> const &job){
        if(job->ready.load(std::memory_order_acquire)&&job->frame.clientHint&&
           !clientHint.Matches(job->frame,GetDpiForWindow(job->frame.source),GetTickCount64()))return false;
        if(job->ownedClose||job->frame.action!=Action::Minimize||job!=pending||!job->valid||job->canceled||!job->anchor||NativeRenderScope::busy||
           !Allowed()||!MinimizeAllowed())return false;
        if(player.live.size()>=NativeWindowMotion::MaxScenes&&(!job->transitionPicture||
           LiveMotionPicture(job->frame.source)!=job->transitionPicture))return false;
        auto &frame=job->frame;
        if(HasMotionOwner(frame.source)&&(!job->transitionPicture||
           LiveMotionPicture(frame.source)!=job->transitionPicture))return false;
        RECT current{};
        if(!frame.identity.Live()||GetForegroundWindow()!=frame.source||!GetWindowRect(frame.source,&current)||
           !EqualRect(&current,&frame.windowRect)||IsIconic(frame.source))return false;
        if(!stagedMinimize){
            try{
                auto snapshot=job->transitionPicture?job->transitionPicture:UploadSnapshot(frame);
                // Keep the pixels until this gesture is confirmed. If the
                // system wins the release, the image is still useful on restore.
                auto view=player.Prepare(std::move(snapshot),*job->anchor,Profile(false),false,job->origin);
                if(!view)return false;
                // Prepare the first frame without covering the source until a minimize is accepted.
                view->PrepareAnimation(app.graphics);
                if(pending!=job||job->canceled)return false;
                stagedMinimize=std::move(view);
            }catch(...){return false;}
        }
        if(pending!=job||job->canceled)return false;
        if(!job->command&&armed.load()!=job){armed.store(job);++prepared;}
        return true;
    }
    // The Shell can ask for the target rectangle before the window becomes iconic.
    // Prefer a prepared frame. For a cold request accept only fully visible
    // screen pixels; never send PrintWindow or wait on the minimizing application.
    void ShellMinimizeRequest(HWND window){
        if(r1.Matches(window))return;
        if(!window||window!=GetForegroundWindow()||IsIconic(window)||NativeRenderScope::busy||
           (GetAsyncKeyState(VK_LWIN)&0x8000)||(GetAsyncKeyState(VK_RWIN)&0x8000)||
           !Allowed()||!MinimizeAllowed()||!dockAnchor)return;
        // Keep keyboard Show Desktop, programmatic state changes, and clicks on
        // another window out of the title-bar path.
        if(captionPressTarget.load()!=window||!Recent(captionPressTime.load(),GetTickCount(),ClickMs)||
           (pending&&(pending->command||pending->suppressed||pending->released)))return;
        captionPressTarget=nullptr;
        RECT visible{};
        if(!NativeWindowMotion::MotionRect(window,visible))return;
        auto anchor=dockAnchor(window,visible);
        if(!anchor)return;
        auto cached=FreshForegroundFrame(window);
        if(pending && pending->ready.load(std::memory_order_acquire) && pending->valid &&
           pending->frame.source==window && pending->frame.action==Action::Minimize &&
           Recent(pending->capturedAt,GetTickCount(),FrameAgeMs))cached=pending;
        // A speculative hit test may still be running for a client-drawn title
        // bar. Its eventual ReadyMessage belongs to that job, not this request.
        Cancel(false);
        auto job=std::make_shared<Job>();
        auto &frame=job->frame;frame.source=window;frame.action=Action::Minimize;
        if(!Source(frame)||!CaptureArea(frame))return;
        if(!cached||!ReuseForegroundPixels(frame,cached->frame)){
            if(frame.shellOverlap||!Capture(frame))return;
        }
        if(pending)return;
        job->anchor=anchor;job->command=true;job->valid=true;job->ready=true;
        job->queuedAt=job->capturedAt=GetTickCount();pending=job;
        if(!StageDockMotion(job)||!job->Suppress()){
            Cancel(false);
            return;
        }
        job->shellRequest=true;job->released=true;job->upTime=GetTickCount();
        if(!SetTimer(receiver,ConfirmTimer,ConfirmMs,nullptr)){Cancel(false);return;}
        ProbeMinimize(job);
    }
    void PrepareCaptionMinimize(){
        if(!pending||!pending->ready.load(std::memory_order_acquire)||pending->released)return;
        const auto job=pending;
        if(NativeRenderScope::busy){SetTimer(receiver,ProbeTimer,10,nullptr);return;}
        if(!StageDockMotion(job))Cancel(false);
    }
    void SendDock(){
        if(!pending||!pending->dispatch)return;
        auto job=pending;
        bool captured=job->ready.load(std::memory_order_acquire)&&job->valid;
        wchar_t const *failure=nullptr;
        if(!job->awaitingCover&&GetTickCount64()>job->dispatchDeadline)failure=L"capture-deadline";
        else if(!captured)failure=L"capture";
        else if(!job->ownedClose&&!StageDockMotion(job))failure=L"prepare";
        if(!failure&&job->ownedClose){
            // The WPF Closing handshake is a close, independent of the Dock's
            // minimize preset. Keep the same identity/geometry commit checks.
            auto const &frame=job->frame;RECT current{};
            if(frame.action!=Action::Close||!frame.identity.Live()||GetForegroundWindow()!=frame.source||
               GetPropW(frame.source,L"MagicCommunity.SettingsWindow")!=reinterpret_cast<HANDLE>(1)||
               !GetWindowRect(frame.source,&current)||!EqualRect(&current,&frame.windowRect))
                failure=L"close-source-changed";
        }
        HRESULT error=S_OK;
        // Showing an HWND does not submit its visual tree. Keep the real
        // window unsuppressed until the static cover has committed. Re-enter
        // through the capture's generation check and revalidate geometry.
        if(!failure&&!job->ownedClose){
            try{
                using Windows::Foundation::AsyncStatus;
                constexpr unsigned commitMs=40;
                if(!job->coverCommit){
                    // Capture met its deadline. Charge staging overrun against
                    // the commit allowance, never extend the total budget.
                    job->coverLimit=job->dispatchDeadline+commitMs;
                    if(!stagedMinimize->ShowCover()){failure=L"cover";error=HRESULT_FROM_WIN32(GetLastError());}
                    else job->coverCommit=app.graphics.compositor.RequestCommitAsync();
                }
                if(!failure){
                    auto status=job->coverCommit.Status();
                    auto now=GetTickCount64();
                    auto completedAt=job->coverCompletedAt.load();
                    if(now>job->coverLimit)failure=L"cover-deadline";
                    else if(status==AsyncStatus::Started){
                        if(job->awaitingCover&&now<job->dispatchDeadline)return;
                        // Only an on-time capture can start this separate, one-shot
                        // commit budget. Duplicate ready messages cannot renew it.
                        auto until=std::min(job->coverLimit,now+commitMs);
                        if(!job->awaitingCover&&until>now&&SetTimer(receiver,DockTimer,static_cast<UINT>(until-now),nullptr)){
                            job->dispatchDeadline=until;
                            job->coverCommit.Completed([weak=std::weak_ptr<Job>(job),hwnd=receiver](auto const&,auto result){
                                if(auto current=weak.lock();current&&!current->canceled){
                                    if(result==AsyncStatus::Completed)current->coverCompletedAt.store(GetTickCount64());
                                    PostMessageW(hwnd,ReadyMessage,current->generation,0);
                                }
                            });
                            job->awaitingCover=true;
                            return;
                        }
                        failure=job->awaitingCover||until==now?L"cover-deadline":L"cover-timer";
                    }else if(status!=AsyncStatus::Completed)failure=L"cover-commit";
                    // A posted ReadyMessage may wait behind UI work after the
                    // compositor has already acknowledged the static frame.
                    else if(job->awaitingCover&&(completedAt?completedAt:now)>job->dispatchDeadline)
                        failure=L"cover-deadline";
                }
            }catch(winrt::hresult_error const &ex){failure=L"cover-commit";error=static_cast<HRESULT>(ex.code());}
            catch(...){failure=L"cover-commit";error=E_FAIL;}
        }
        auto send=std::move(job->dispatch);
        KillTimer(receiver,DockTimer);
        if(!failure&&job->transitionPicture)ReleaseMotionTransitions(job->frame.source);
        bool handoff=false;
        if(!failure&&!job->Suppress()){failure=L"suppression";error=job->suppressResult;}
        if(failure){
            // A complete frame may already exist when the dispatch budget
            // expires or staging fails. Only the original iconic observation
            // can claim it. Never wait for a late capture or replay minimize.
            RECT outer{},visible{};
            auto const &frame=job->frame;
            if(captured&&!job->ownedClose&&pending==job&&!job->canceled&&!job->transitionPicture&&
               frame.action==Action::Minimize&&RestoreAllowed()&&Allowed()&&frame.identity.Live()&&Alive(frame)&&
               GetForegroundWindow()==frame.source&&!frame.pixels.empty()&&
               GetWindowRect(frame.source,&outer)&&EqualRect(&outer,&frame.windowRect)&&
               NativeWindowMotion::MotionRect(frame.source,visible)&&EqualRect(&visible,&frame.sourceBounds)&&
               EqualRect(&frame.rect,&frame.sourceBounds)&&Recent(job->capturedAt,GetTickCount(),FrameAgeMs)&&
               SetTimer(receiver,ForegroundExpiryTimer,FrameAgeMs,nullptr)){
                foregroundFrame=job;handoff=true;
            }
            if(!job->ownedClose)++dockFallback;
            if(pending==job)Cancel(false,true,handoff);
            send();
            DockOutcome(job->frame.source,job->ownedClose?L"settings-close":L"dock-minimize",failure,false,job,nullptr,error);
            return;
        }
        if(!job->ownedClose)++dockLease;
        job->released=true;
        job->upTime=GetTickCount();
        if(!SetTimer(receiver,ConfirmTimer,ConfirmMs,nullptr))Cancel(false);
        send();
        if(pending==job&&!job->ownedClose)ProbeMinimize(job);
    }
    void Interrupt(HWND hwnd){
        bool removed=player.Interrupt(hwnd);
        if(std::erase_if(restoring,[&](auto const &intent){return intent->window.hwnd==hwnd;})||removed)
            ScheduleMotion();
    }
    void InterruptAt(POINT point){
        if(player.Interrupt(point)){ReleaseInactiveRestores();ScheduleMotion();}
    }
    void ReleaseInactiveRestores(){
        for(auto item=restoring.begin();item!=restoring.end();){
            const HWND hwnd=(*item)->window.hwnd;
            if(std::any_of(player.live.begin(),player.live.end(),[&](auto const &view){
                return view->opening&&view->snapshot->window.hwnd==hwnd;
            })){++item;continue;}
            auto unfinished=std::move(*item);
            item=restoring.erase(item);
            if(!app.stopping){unfinished->Restore();unfinished->Reveal();}
        }
    }
    void ScheduleMotion(){
        if(!receiver)return;
        KillTimer(receiver,MotionTimer);
        auto next=player.Next();
        for(auto const &intent:restoring)if(intent->dispatch&&(!next||intent->revealAt<next))next=intent->revealAt;
        if(!next)return;
        auto now=GetTickCount64();
        if(!SetTimer(receiver,MotionTimer,static_cast<UINT>(next>now?next-now:1),nullptr)){
            player.Clear();
            ReleaseInactiveRestores();
        }
    }
    void PruneMotion(){
        if(player.live.empty()&&player.retained.empty()&&restoring.empty())return;
        auto now=GetTickCount64();
        if(!Allowed())player.Clear();
        else{
            if(dockPulse&&MinimizeAllowed())for(auto const &view:player.live)
                if(!view->opening&&view->profile.style==NativeWindowMotion::Style::Funnel&&view->deadline<=now&&
                   view->snapshot->window.Live()&&IsIconic(view->snapshot->window.hwnd))
                    dockPulse(view->snapshot->window.hwnd,view->snapshot->visible);
            player.Prune(now);
            if(!RestoreAllowed())player.retained.clear();
            std::erase_if(player.live,[&](auto const &view){return view->opening?!RestoreAllowed():!MinimizeAllowed();});
        }
        ReleaseInactiveRestores();
        for(auto &intent:restoring)if(now>=intent->revealAt)intent->Reveal();
        ScheduleMotion();
    }
    bool ObserveRestored(HWND window){
        if(restoring.empty()||!IsWindowVisible(window)||IsIconic(window))return false;
        DWORD cloak=0;
        if(SUCCEEDED(DwmGetWindowAttribute(window,DWMWA_CLOAKED,&cloak,sizeof(cloak)))&&cloak)return false;
        for(auto &intent:restoring){
            if(intent->window.hwnd!=window||intent->confirmed)continue;
            if(intent->dispatch){
                // This HWND was restored outside the queued Dock handoff.
                intent->dispatch={};
                return player.Interrupt(window);
            }
            RECT outer{},visible{};
            if(!intent->window.Live()||!GetWindowRect(window,&outer)||!NativeWindowMotion::MotionRect(window,visible))return false;
            for(auto &view:player.live){
                if(!view->opening||view->snapshot->window.hwnd!=window)continue;
                if(!EqualRect(&outer,&view->snapshot->outer)||!EqualRect(&visible,&view->snapshot->visible))return false;
                intent->confirmed=true;
                view->deadline=std::min(view->deadline,GetTickCount64()+NativeWindowMotion::RestoreFrameSettleMs);
                return true;
            }
        }
        return false;
    }
    void ProbeMinimize(std::shared_ptr<Job> const &job){
        // IsIconic is authoritative. WinEvent may arrive early, late, or not
        // at all on a particular title bar. This short retry is gesture-only.
        if(pending!=job||!job->released)return;
        if(!job->frame.identity.Live()){Cancel(false);return;}
        if(IsIconic(job->frame.source)&&!NativeRenderScope::busy){TryStart();return;}
        if(job->confirmPasses++<5)SetTimer(receiver,ProbeTimer,16,nullptr);
    }
    void Move(Input const &input){
        if((waitingProbe&&waitingProbe->input.down)||(pending&&(pending->pressed||pending->command)))return;
        if(pending){
            float dpi=GetDpiForWindow(pending->frame.source)/96.f;
            if(!pending->ready){
                if(PreparingCaptionMatches(*pending,input.point,dpi,false))return;
            }else if(!pending->canceled&&pending->valid&&CaptionFrameCurrent(*pending,input.time)){
                if(KeepCaptionProbe(pending->frame,input.point,dpi))return;
            }
            Cancel();
        }
        Prepare(input,false);
    }
    static bool PreparingCaptionMatches(Job const &job,POINT point,float dpi,bool pressed){
        if(job.captionHit.load(std::memory_order_acquire))
            return pressed?PtInRect(&job.frame.button,point)!=FALSE:KeepCaptionProbe(job.frame,point,dpi);
        return std::abs(point.x-job.frame.down.x)<32*dpi&&std::abs(point.y-job.frame.down.y)<32*dpi;
    }
    static bool CaptionFrameCurrent(Job const &job,DWORD inputTime){
        if(Recent(job.capturedAt,inputTime,FrameAgeMs))return true;
        // Capture may finish after the queued move, press or release time,
        // before its callback runs. Both actions still require a verified
        // caption hit, unchanged source and matching press/release points.
        return job.captionHit.load(std::memory_order_acquire)&&Recent(inputTime,job.capturedAt,150)&&
            Recent(job.capturedAt,GetTickCount(),FrameAgeMs);
    }
    void Down(Input const &input){
        InterruptAt(input.point);
        if(pending&&pending->command)return;
        bool committed=pending&&pending->suppressed;
        gateEnabled=Allowed();if(!gateEnabled||!Recent(input.time,GetTickCount(),committed?ConfirmMs:150)){Cancel();return;}
        if(pending&&!pending->pressed&&!pending->canceled){
            bool ready=pending->ready.load(std::memory_order_acquire);
            float dpi=GetDpiForWindow(pending->frame.source)/96.f;
            // The hook can validate and forward a fast release before the renderer
            // drains button-down. The original window may already be hidden.
            if((committed||pending->frame.source==GetForegroundWindow())&&
               ((ready&&pending->valid&&PtInRect(&pending->frame.button,input.point)&&CaptionFrameCurrent(*pending,input.time))||
                (!ready&&CaptionArea(pending->queuedRect,input.point,dpi)&&
                    PreparingCaptionMatches(*pending,input.point,dpi,true)))){
                pending->pressed=true;pending->down=input.point;pending->downTime=input.time;
                if(!SetTimer(receiver,ConfirmTimer,ClickMs+ConfirmMs,nullptr)){Cancel();return;}
                if(ready&&pending->frame.action==Action::Minimize&&!stagedMinimize)PrepareCaptionMinimize();
                return;
            }
        }
        Cancel();Prepare(input,true);
    }
    void Up(Input const &input){
        if(pending&&pending->command)return;
        if(!pending||input.release!=pending||!pending->suppressed){
            if(input.release)input.release->Cancel();
            std::shared_ptr<Job> nativeFrame;
            if(pending&&!pending->canceled&&pending->pressed&&pending->ready.load(std::memory_order_acquire)&&pending->valid&&
               pending->frame.action==Action::Minimize&&!pending->frame.pixels.empty()&&
               ReleaseMatches(pending->frame.button,pending->down,input.point,input.time-pending->downTime)){
                // Cancel the caption gesture, but explicitly hand this already
                // verified image to native minimize observation without copying it.
                nativeFrame=pending;foregroundFrame=nativeFrame;
                SetTimer(receiver,ForegroundExpiryTimer,FrameAgeMs,nullptr);
            }
            Cancel(true,true,nativeFrame!=nullptr);return;
        }
        pending->released=true;pending->up=input.point;pending->upTime=input.time;
        if(!Recent(pending->downTime,input.time,ClickMs)){Cancel();return;}
        if(!SetTimer(receiver,ConfirmTimer,ConfirmMs,nullptr)){Cancel();return;}
        if(pending->frame.action==Action::Minimize){
            // Client-drawn caption buttons can finish hit-testing on mouse-up.
            // Keep the prepared host hidden until the source is actually iconic.
            ProbeMinimize(pending);
        }else TryStart();
    }
    void Event(DWORD event,HWND window,LONG object,LONG child,DWORD time){
        if(r1.binding&&MagicMotionR1::Window(r1.binding->data->config.source)==window){
            if(event==EVENT_OBJECT_DESTROY&&object==OBJID_WINDOW&&child==CHILDID_SELF)R1Disable();
            else if(r1Ready)R1Confirm();
        }
        bool windowObject=object==OBJID_WINDOW&&child==CHILDID_SELF;
        if((event==EVENT_OBJECT_LOCATIONCHANGE||event==EVENT_OBJECT_STATECHANGE)&&!windowObject)return;
        if(effect.source==window&&event==EVENT_OBJECT_SHOW&&windowObject){effect.Reset();KillTimer(receiver,CloseTimer);}
        if(event==EVENT_SYSTEM_FOREGROUND)effect.PreserveAbove(window);
        if(event==EVENT_SYSTEM_FOREGROUND||event==EVENT_SYSTEM_MOVESIZEEND)QueueForegroundFrame(window);
        bool changed=player.RelayWindowEvent(event,window,object,child,time);
        if(event==EVENT_SYSTEM_MINIMIZEEND||event==EVENT_SYSTEM_FOREGROUND||
           (windowObject&&(event==EVENT_OBJECT_SHOW||event==EVENT_OBJECT_LOCATIONCHANGE||event==EVENT_OBJECT_STATECHANGE)))
            changed=ObserveRestored(window)||changed;
        if(changed){ReleaseInactiveRestores();ScheduleMotion();}
        if(!pending)return;
        auto target=pending->frame.source;
        bool ready=pending->ready.load(std::memory_order_acquire);
        bool minimize=(pending->command&&!pending->ownedClose)||(ready&&pending->frame.action==Action::Minimize);
        if(event==EVENT_SYSTEM_MINIMIZESTART&&window==target){
            if(minimize){
                if(pending->released)PostMessageW(receiver,ConfirmMessage,0,0);
                else if(!pending->suppressed)Cancel(false);
                return;
            }
            Cancel();
            return;
        }
        if(event==EVENT_OBJECT_SHOW&&windowObject&&GetWindow(window,GW_OWNER)==target){Cancel();return;}
        if((event==EVENT_OBJECT_HIDE||event==EVENT_OBJECT_DESTROY)&&window==target&&windowObject){
            if(minimize){if(event==EVENT_OBJECT_DESTROY)Cancel();else if(pending->released)PostMessageW(receiver,ConfirmMessage,0,0);return;}
            pending->hidden=true;
            pending->hiddenTime=time;
            PostMessageW(receiver,ConfirmMessage,0,0);
        }
        // WinEvent is asynchronous. A previous restore can enqueue focus and
        // move notifications that are delivered during a fresh minimize press.
        if(event==EVENT_SYSTEM_FOREGROUND&&window!=target&&!pending->suppressed&&GetForegroundWindow()!=target){Cancel();return;}
        if(event==EVENT_OBJECT_STATECHANGE&&window==target&&windowObject&&minimize&&pending->released&&pending->suppressed){
            // Another existing WinEvent entry confirms only this prepared, leased action.
            // TryStart rechecks the real iconic state, identity and original deadline.
            PostMessageW(receiver,ConfirmMessage,0,0);
        }
        if(event==EVENT_OBJECT_LOCATIONCHANGE&&window==target&&windowObject){
            if(!pending->suppressed){
                RECT actual{};
                if(!GetWindowRect(target,&actual)||!EqualRect(&actual,&pending->queuedRect))Cancel();
            }else if(minimize&&pending->released)PostMessageW(receiver,ConfirmMessage,0,0);
        }
    }
    // Explicit r1 control. ConfigureEnvironment is default-off; the bridge
    // additionally refuses every target without the owned fixture's consent.
    void R1Cancel(){
        if(receiver)KillTimer(receiver,R1ConfirmTimer);
        r1.Cancel();r1Staged.reset();r1Ticket={};r1Ready={};
    }
    void R1Disable(){
        R1Cancel();
        if(r1.binding){
            auto source=MagicMotionR1::Window(r1.binding->data->config.source);
            player.Interrupt(source);player.Forget(source);
            if(foregroundFrame&&foregroundFrame->frame.source==source){foregroundFrame->canceled=true;foregroundFrame.reset();KillTimer(receiver,ForegroundExpiryTimer);}
            if(foregroundFrameTarget==source){foregroundFrameTarget=nullptr;KillTimer(receiver,ForegroundFrameTimer);}
        }
        r1Remembered.reset();r1RememberedBinding.reset();r1.Disable();r1.DropDetached();
    }
    bool R1ResearchRestoreAllowed()const{
#ifdef MAGIC_WINDOW_MOTION_R1_TESTING
        return r1ResearchRestoreEnabled&&R1FixturePolicy();
#else
        return false;
#endif
    }
    void R1EnableResearchRestore(bool enabled){
#ifdef MAGIC_WINDOW_MOTION_R1_TESTING
        r1ResearchRestoreEnabled=enabled;
#else
        (void)enabled;r1ResearchRestoreEnabled=false;
#endif
    }
    bool R1Stage(std::shared_ptr<NativeWindowMotion::Snapshot> picture,DockPoint point,bool opening){
        using namespace MagicMotionR1;
        if((opening&&!R1ResearchRestoreAllowed())||!r1.enabled||!r1.Ready()||!picture||!Allowed()||NativeRenderScope::busy||r1Staged||r1Ready)return false;
        auto profile=Profile(opening);
        // A long genie/slow preset is a native fallback in this first 400ms lease.
        if(!profile||profile.milliseconds+32>LeaseMs)return false;
        try{
            auto view=player.Prepare(picture,point,profile,opening);
            if(!view)return false;
            view->PrepareAnimation(app.graphics);
            auto ticket=r1.Arm(opening?Operation::Restore:Operation::Minimize,picture->placement,opening?nullptr:&picture->outer);
            if(!ticket)return false;
            r1Staged=std::move(view);r1Ticket=ticket;++r1Prepared;
            return true;
        }catch(...){r1.Cancel();return false;}
    }
    bool R1PrepareMinimize(){
        if(!r1.enabled||!r1.binding||!r1.Ready())return false;
        if(r1Staged)return r1Ticket.operation==MagicMotionR1::Operation::Minimize;
        auto target=MagicMotionR1::Window(r1.binding->data->config.source);
        auto frame=FreshForegroundFrame(target);
        if(!frame||!dockAnchor||IsIconic(target)||!MinimizeAllowed())return false;
        auto point=dockAnchor(target,frame->frame.sourceBounds);
        if(!point)return false;
        try{return R1Stage(UploadSnapshot(frame->frame),*point,false);}catch(...){return false;}
    }
    bool R1PrepareFixtureRestore(HWND target,DockPoint point){
        if(!r1.Ready()||!IsIconic(target)||!RestoreAllowed())return false;
        if(r1Staged||r1Ready){R1Cancel();return false;}
        auto picture=player.Recall(target);
        if(!picture||picture!=r1Remembered.lock()||r1RememberedBinding.lock()!=r1.binding||!EqualRect(&picture->frame,&picture->visible))return false;
        return R1Stage(std::move(picture),point,true);
    }
    void R1Notice(WPARAM epoch,LPARAM sequence){
        using namespace MagicMotionR1;
        if(!r1.binding||epoch!=r1.binding->data->config.epoch)return;
        auto &shared=*r1.binding->data;
        if(Read(shared.outcome)==static_cast<LONG>(Outcome::Bound)){PrepareOptedInTarget(MagicMotionR1::Window(shared.config.source));return;}
        if(Read(shared.destroyIntent)&&State(shared)!=Stage::Detached){R1Disable();return;}
        if(auto ticket=r1.TakeReady(epoch,sequence)){
            if(ticket!=r1Ticket||!r1Staged){r1.binding->Complete(ticket);return;}
            r1Ready=ticket;R1Confirm();return;
        }
        if(State(shared)!=Stage::Leased&&r1Ticket&&r1Ticket.sequence==static_cast<std::uint64_t>(sequence)){
            r1Staged.reset();r1Ticket={};r1Ready={};KillTimer(receiver,R1ConfirmTimer);
        }
        r1.DropDetached();
    }
    void R1Confirm(){
        using namespace MagicMotionR1;
        if(!r1Ready||!r1Staged||!r1.binding)return;
        auto &shared=*r1.binding->data;
        auto target=MagicMotionR1::Window(shared.config.source);
        auto const &picture=*r1Staged->snapshot;
        WINDOWPLACEMENT placement{sizeof(placement)};RECT outer{};
        bool opening=r1Ready.operation==Operation::Restore;
        bool valid=r1.binding->Live()&&r1Ready==r1.binding->Current()&&State(shared)==Stage::Leased&&
            Allowed()&&GetWindowPlacement(target,&placement)&&EqualRect(&placement.rcNormalPosition,&picture.placement);
        if(!valid||GetTickCount64()+r1Staged->profile.milliseconds+20>=shared.leaseDeadline){R1Cancel();++r1Fallback;return;}
        // The callback is pre-native. Confirmation remains authoritative and
        // bounded, independent of early/late/missing asynchronous WinEvents.
        if((opening?IsIconic(target):!IsIconic(target))||NativeRenderScope::busy){
            if(!SetTimer(receiver,R1ConfirmTimer,8,nullptr)){R1Cancel();++r1Fallback;}return;
        }
        if(opening&&(!GetWindowRect(target,&outer)||!EqualRect(&outer,&picture.outer))){R1Cancel();++r1Fallback;return;}
        auto weak=std::weak_ptr<NativeWindowMotionR1::Binding>(r1.binding);
        auto ticket=r1Ready;
        r1Staged->releaseTransition=[weak,ticket]{if(auto binding=weak.lock())binding->Complete(ticket);};
        auto retained=r1Staged->snapshot;
        bool playedNow=false;
        try{playedNow=player.Play(app.graphics,std::move(r1Staged));}catch(...){}
        r1Ticket={};r1Ready={};KillTimer(receiver,R1ConfirmTimer);
        if(playedNow){++r1Played;if(!opening&&RestoreAllowed()){r1Remembered=retained;r1RememberedBinding=r1.binding;player.Remember(std::move(retained));}ScheduleMotion();}
        else{r1.Cancel();++r1Fallback;}
    }
    void ScheduleObservedMotion(){
        if(!stateTimerPending&&receiver)stateTimerPending=SetTimer(receiver,StateTimer,20,nullptr)!=0;
    }
    void ObserveSystemMinimize(DWORD event,HWND window,LONG object,LONG child){
        using namespace NativeWindowMotion;
        if(!receiver||!window)return;
        bool windowObject=object==OBJID_WINDOW&&child==CHILDID_SELF;
        if(event==EVENT_OBJECT_DESTROY&&windowObject){
            if(clientHint.owner.hwnd==window)clientHint={};
            watchedWindows.erase(window);return;
        }
        bool start=event==EVENT_SYSTEM_MINIMIZESTART;
        bool foreground=event==EVENT_SYSTEM_FOREGROUND;
        bool restore=event==EVENT_SYSTEM_MINIMIZEEND;
        bool geometry=event==EVENT_SYSTEM_MOVESIZEEND||(windowObject&&(event==EVENT_OBJECT_LOCATIONCHANGE||
            event==EVENT_OBJECT_STATECHANGE||event==EVENT_OBJECT_HIDE||event==EVENT_OBJECT_SHOW));
        if(!start&&!foreground&&!restore&&!geometry)return;
        if(locked||!app.model.preferences||!NativeMotion(app.model)||!WantsWindowImages())return;
        auto found=watchedWindows.find(window);
        if(found==watchedWindows.end()&&!start&&!foreground)return;
        bool iconic=IsIconic(window)!=FALSE;
        if(!TopLevelCandidate(window,iconic,true)||(!iconic&&!IsWindowVisible(window))){
            watchedWindows.erase(window);
            return;
        }
        if(found!=watchedWindows.end()&&!found->second.identity.Live()){
            watchedWindows.erase(found);
            if(!start&&!foreground)return;
            found=watchedWindows.end();
        }
        if(found==watchedWindows.end()){
            if(watchedWindows.size()>=WatchLimit){
                auto oldest=std::min_element(watchedWindows.begin(),watchedWindows.end(),[](auto const &a,auto const &b){
                    return a.second.seenAt<b.second.seenAt;
                });
                watchedWindows.erase(oldest);
            }
            found=watchedWindows.emplace(window,SystemMinimizeWatch{WindowIdentity::Read(window)}).first;
            // Watching an already minimized window is not itself a transition.
            found->second.iconic=iconic&&!start;
        }
        auto &watch=found->second;
        if(watch.Observe(iconic,start,GetTickCount64()))ScheduleObservedMotion();
    }
    void ObservePublishedWindows(JsonArray const &windows,DWORD hostPid){
        if(!receiver||locked||!app.model.preferences||!NativeMotion(app.model)||!WantsWindowImages())return;
        if(publishedWindows.empty())QueueForegroundFrame(GetForegroundWindow());
        // The backend snapshot is another event-driven source. Seed a newly
        // seen window, but never animate one that was minimized before we saw it.
        std::map<HWND,std::pair<DWORD,bool>> current;
        for(auto const &value:windows){
            if(current.size()>=WatchLimit||value.ValueType()!=JsonValueType::Object)break;
            auto row=value.GetObject();
            auto window=reinterpret_cast<HWND>(static_cast<INT_PTR>(Num(row,L"hwnd")));
            auto pid=static_cast<DWORD>(Num(row,L"pid"));
            if(!window||!pid||pid==hostPid||pid==GetCurrentProcessId())continue;
            bool minimized=Bool(row,L"isIconic");
            current.emplace(window,std::pair{pid,minimized});
            auto previous=publishedWindows.find(window);
            if(previous!=publishedWindows.end()&&previous->second==std::pair{pid,minimized})continue;
            if(NativeWindowMotion::WindowIdentity::Read(window).pid!=pid)continue;
            if(previous==publishedWindows.end()||previous->second.first!=pid)
                ObserveSystemMinimize(EVENT_SYSTEM_FOREGROUND,window,OBJID_WINDOW,CHILDID_SELF);
            else{
                // The real HWND confirms the backend transition. Recurring
                // media/volume projections do not recreate the watch.
                ObserveSystemMinimize(EVENT_OBJECT_STATECHANGE,window,OBJID_WINDOW,CHILDID_SELF);
            }
        }
        publishedWindows=std::move(current);
    }
    void ObserveClientCaption(HWND window){
        auto released=clientRelease.load();
        if(!released||captionMiss.window.load()!=window||captionMiss.when.load()!=released||
           !Recent(released,GetTickCount(),240)||!MinimizeAllowed())return;
        auto image=FreshForegroundFrame(window);
        if(!image||image->canceled||!EqualRect(&image->frame.rect,&image->frame.sourceBounds))return;
        wchar_t name[64]{};
        if(!GetClassNameW(window,name,64)||std::wstring_view(name)!=L"Chrome_WidgetWin_1")return;
        clientHint={image->frame.identity,image->frame.windowRect,GetDpiForWindow(window),GetTickCount64()+60000,image->frame.zoomed};
    }
    void ConfirmObservedMinimize(){
        if(!Allowed()||!WantsWindowImages()){
            for(auto &[window,watch]:watchedWindows)if(watch.confirmUntil){
                watch.confirmUntil=0;
                DockOutcome(window,L"system-minimize",L"observation-ended",false,{},locked?L"locked":L"disabled");
            }
            return;
        }
        auto now=GetTickCount64();
        bool retry=false;
        for(auto &[window,watch]:watchedWindows){
            if(!watch.confirmUntil)continue;
            if(!watch.identity.Live()){
                watch.confirmUntil=0;
                DockOutcome(window,L"system-minimize",L"observation-ended",false,{},L"identity-changed");
                continue;
            }
            if(now>watch.confirmUntil){
                watch.confirmUntil=0;
                auto frame=foregroundFrame;
                bool pendingFrame=frame&&frame->frame.source==window&&!frame->canceled&&
                    !frame->ready.load(std::memory_order_acquire);
                DockOutcome(window,L"system-minimize",watch.iconic?L"native-transition":L"observation-ended",
                    false,{},pendingFrame?L"capture-pending-expired":L"observation-expired");
                continue;
            }
            if(!IsIconic(window)){
                if(watch.iconic){
                    watch.confirmUntil=0;
                    DockOutcome(window,L"system-minimize",L"observation-ended",false,{},L"restored");
                }else retry=true; // The original start event can precede iconic.
                continue;
            }
            watch.iconic=true;
            if(NativeRenderScope::busy||(pending&&pending->frame.source==window&&pending->suppressed)){
                retry=true;
                continue;
            }
            if(std::any_of(player.live.begin(),player.live.end(),[&](auto const &scene){
                return scene->snapshot->window.hwnd==window&&!scene->opening;
            })){watch.confirmUntil=0;continue;}
            auto frame=foregroundFrame;
            if(RestoreAllowed()&&frame&&frame->frame.source==window&&!frame->canceled&&
               !frame->ready.load(std::memory_order_acquire)){
                // Keep this already-running capture's original 240ms cutoff.
                // Do not inspect worker-written fields, wait, or take a new frame.
                retry=true;
                continue;
            }
            watch.confirmUntil=0;
            wchar_t const *reason=L"restore-disabled";
            // A completed native transition is never replayed. Preserve only
            // a verified, recent image taken while the real window was visible.
            ObserveClientCaption(window);
            bool retained=RestoreAllowed()&&RetainForegroundFrame(window,&reason);
            DockOutcome(window,L"system-minimize",retained?L"native-transition-frame-retained":L"native-transition",false,{},reason);
        }
        if(retry)ScheduleObservedMotion();
    }
    void TryStart(){
        auto job=pending;
        if(!job||!job->ready.load(std::memory_order_acquire)||!job->released)return;
        if(job->frame.action==Action::Minimize){
            if(!job->valid||job->canceled||!job->suppressed||!Allowed()||!MinimizeAllowed()||
               !job->frame.identity.Live()||!Recent(job->upTime,GetTickCount(),ConfirmMs)){Cancel();return;}
            if(!IsIconic(job->frame.source))return;
            if(NativeRenderScope::busy){if(job->confirmPasses++<5)SetTimer(receiver,ProbeTimer,16,nullptr);return;}
            std::vector<BYTE>().swap(job->frame.pixels);
            bool motionStarted=false;
            if(stagedMinimize){
                try{
                    auto picture=stagedMinimize->snapshot;
                    stagedMinimize->releaseTransition=[job]{job->Restore();};
                    motionStarted=player.Play(app.graphics,std::move(stagedMinimize));
                    if(motionStarted){
                        // An unchanged backend state can arrive after this
                        // scene finishes. Keep it from starting a second scene.
                        if(auto watch=watchedWindows.find(job->frame.source);watch!=watchedWindows.end()){
                            watch->second.iconic=true;
                            watch->second.confirmUntil=0;
                            watch->second.seenAt=GetTickCount64();
                        }
                        if(RestoreAllowed())player.Remember(std::move(picture));
                    }
                }catch(...){}
            }
            DockOutcome(job->frame.source,job->shellRequest?L"shell-minimize":job->command?L"dock-minimize":L"caption-minimize",motionStarted?L"started":L"play",motionStarted,job);
            Cancel(false,!motionStarted);
            ScheduleMotion();
            return;
        }
        if(!job->hidden)return;
        DWORD now=GetTickCount();
        DWORD pid=0;
        GetWindowThreadProcessId(job->frame.source,&pid);
        bool gone=!IsWindow(job->frame.source)||(pid==job->frame.pid&&!IsWindowVisible(job->frame.source)&&!IsIconic(job->frame.source));
        if(!job->valid||job->canceled||!job->suppressed||!Allowed()||!gone||
            (!job->ownedClose&&!ReleaseMatches(job->frame.button,job->down,job->up,job->upTime-job->downTime))||
            !Recent(job->upTime,job->hiddenTime,ConfirmMs)||!Recent(job->hiddenTime,now,150)){Cancel();return;}
        if(NativeRenderScope::busy){SetTimer(receiver,ProbeTimer,16,nullptr);return;}

        try{
            effect.Start(app.graphics,job->frame);
            ++played;
            if(!SetTimer(receiver,CloseTimer,DurationMs+16,nullptr))effect.Reset();
        }catch(...){effect.Reset();}
        DockOutcome(job->frame.source,job->ownedClose?L"settings-close":L"caption-close",effect.hwnd?L"started":L"play",effect.hwnd!=nullptr,job);
        Cancel(false);
    }
    static LRESULT CALLBACK Proc(HWND h,UINT m,WPARAM w,LPARAM l){auto self=reinterpret_cast<Controller*>(GetWindowLongPtrW(h,GWLP_USERDATA));if(m==WM_NCCREATE){self=static_cast<Controller*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);SetWindowLongPtrW(h,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));}
        if(self)try{
            if((self->r1.enabled||self->r1.binding)&&m==NativeWindowMotionR1::Bridge::NoticeMessage()){self->R1Notice(w,l);return 0;}
            if(m==R1FrameMessage){self->R1PrepareMinimize();return 0;}
            if(self->shellMotionMessage && m==self->shellMotionMessage && w==HSHELL_GETMINRECT){
                SHELLHOOKINFO info{};SIZE_T bytes=0;
                if(l && ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void const*>(l),&info,sizeof(info),&bytes) && bytes==sizeof(info))
                    self->ShellMinimizeRequest(info.hwnd);
                return 0;
            }
            if(m==InputMessage){KillTimer(h,CaptionSettleTimer);std::unique_ptr<Input> input(reinterpret_cast<Input*>(l));if(input->down)self->Down(*input);else self->Up(*input);return 0;}
            if(m==MoveMessage){
                std::unique_ptr<Input> input(reinterpret_cast<Input*>(l));
                self->Move(*input);
                // The 16 ms move coalescer may omit the final point before a
                // click. Recheck once after motion settles, never in the hook.
                self->lastCaptionMove=input->point;
                SetTimer(h,CaptionSettleTimer,HoverMessageMs,nullptr);
                return 0;
            }
            if(m==ReadyMessage){
                if(auto retry=self->TakeWaitingProbe(static_cast<unsigned>(w))){
                    self->Prepare(*retry,retry->down);
                    return 0;
                }
                if(self->pending&&self->pending->generation==w&&self->pending->ready.load(std::memory_order_acquire)){
                    if(self->pending->command)self->SendDock();
                    else if(!self->pending->valid){
                        auto target=self->pending->frame.source;
                        bool warm=self->pending->anchor.has_value()&&!self->pending->pressed;
                        self->Cancel();
                        if(warm)self->QueueForegroundFrame(target,true);
                    }
                    else if(self->pending->frame.action==Action::Minimize&&!self->pending->released)self->PrepareCaptionMinimize();
                    else self->TryStart();
                }
                return 0;
            }
            if(m==ConfirmMessage){self->TryStart();return 0;}
            if(m==InterruptMessage){self->InterruptAt({static_cast<LONG>(w),static_cast<LONG>(l)});return 0;}
            if(m==WM_TIMER){
                KillTimer(h,w);
                if(w==CaptionSettleTimer){
                    POINT point{};
                    if(!self->stop&&GetCursorPos(&point)&&(point.x!=self->lastCaptionMove.x||point.y!=self->lastCaptionMove.y))
                        self->Move(Input{point,GetTickCount(),false});
                    return 0;
                }
                if(w==ConfirmTimer){
                    auto job=self->pending;
                    if(job&&job->command&&job->released)
                        self->DockOutcome(job->frame.source,job->shellRequest?L"shell-minimize":job->ownedClose?L"settings-close":L"dock-minimize",L"state-timeout",false,job);
                    self->Cancel();
                }
                else if(w==CloseTimer)self->effect.Reset();
                else if(w==ProbeTimer&&self->pending){
                    if(self->pending->ready.load(std::memory_order_acquire)&&self->pending->frame.action==Action::Minimize){
                        if(self->pending->released)self->ProbeMinimize(self->pending);
                        else self->PrepareCaptionMinimize();
                    }else self->TryStart();
                }else if(w==MotionTimer)self->PruneMotion();
                else if(w==DockTimer)self->SendDock();
                else if(w==ForegroundFrameTimer)self->CaptureForegroundFrame();
                else if(w==ForegroundExpiryTimer){self->foregroundFrame.reset();if(self->r1Staged&&!self->r1Ready)self->R1Cancel();}
                else if(w==R1ConfirmTimer)self->R1Confirm();
                else if(w==StateTimer){
                    self->stateTimerPending=false;
                    self->ConfirmObservedMinimize();
                }
                return 0;
            }
            if(m==WM_WTSSESSION_CHANGE){self->locked=w==WTS_SESSION_LOCK;if(self->locked)self->Reset();return 0;}
            if(m==WM_DISPLAYCHANGE||m==WM_DPICHANGED){self->Reset();return 0;}
        }catch(...){self->Reset();}return DefWindowProcW(h,m,w,l);
    }
};
}
