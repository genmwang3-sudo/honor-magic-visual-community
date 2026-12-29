#pragma once
#include "../system-native/desktop-parking-bridge.h"

// Only reachable after the existing parent, pipe, sequence, session, SID,
// package, HWND, PID, creation time and image checks in Serve. The helper
// never creates desktops or switches the user's current desktop.
namespace magic::window_action {
class FullscreenParking {
    using Windows=magic::system::DesktopShortcutWindows;
    using Bridge=magic::system::parking::Bridge;
    using Phase=magic::system::parking::Flow::Phase;
    struct Entry {
        magic::system::DesktopIsolationInput input;
        Bridge bridge;
        Windows::Identity id;
        std::optional<Bridge::Ticket> ticket;
        ULONGLONG receipt=0;
        bool returning=false;
        ~Entry(){
            if(ticket&&bridge.Live(*ticket))bridge.EraseJournal(*ticket);
            if(id.hwnd)bridge.Release(id);
        }
    };
    std::array<std::unique_ptr<Entry>,magic::system::DesktopParkingGroup<Bridge>::capacity> entries{};
    static bool ReadGuid(winrt::hstring const&s,GUID&g){
        return s.size()==38&&s[0]==L'{'&&s[37]==L'}'&&SUCCEEDED(CLSIDFromString(s.c_str(),&g))&&g!=GUID_NULL;
    }
public:
    // Only on explicit authenticated shutdown, never EOF, crash or timeout.
    // The whole group shares one budget. A desktop change cancels the unwind.
    unsigned Close(winrt::Windows::Data::Json::JsonArray const&tokens,ULONGLONG queued){
        LASTINPUTINFO last{sizeof(last)};
        if(!tokens.Size()||tokens.Size()>entries.size()||GetTickCount64()-queued>=250||
           !GetLastInputInfo(&last)||!last.dwTime)return 0;
        unsigned submitted=0;
        for(auto const&slot:entries){
            if(!slot||slot->returning||!slot->ticket)continue;
            bool owned=false;
            for(auto const&token:tokens)
                if(token.GetString()==std::to_wstring(slot->receipt)){owned=true;break;}
            if(!owned)continue;
            auto&e=*slot;
            e.input.Begin(last.dwTime,false);e.bridge.queued=queued;
            if(!e.bridge.InputValid()||!e.bridge.Context(*e.ticket)||!e.bridge.AtParking(*e.ticket)||
               !e.bridge.Suppressed(*e.ticket)||!e.bridge.WriteJournal(*e.ticket,Phase::Returning))continue;
            if(e.bridge.MoveToOrigin(*e.ticket))++submitted;
        }
        return submitted;
    }
    // A return can only refer to our own live receipt, including the window
    // property installed at the higher integrity level. Never trust a request
    // to specify a new destination for a previously parked window.
    template<class Number> bool Apply(winrt::Windows::Data::Json::JsonObject const&request,
                    HWND hwnd,HANDLE target,bool back,bool&submitted,Number integer){
        GUID source{},reserved{};
        auto receipt=integer(request,L"receipt"),queued=integer(request,L"queued");
        auto input=integer(request,L"input");
        auto thread=integer(request,L"thread");
        DWORD pid=0;
        if(!receipt||!input||input>MAXDWORD||!thread||GetTickCount64()-queued>=250||
            !ReadGuid(request.GetNamedString(L"origin"),source)||
            !ReadGuid(request.GetNamedString(L"reserved"),reserved)||source==reserved||
            Windows::Integrity(target)!=DWORD(SECURITY_MANDATORY_HIGH_RID)||
            GetWindowThreadProcessId(hwnd,&pid)!=thread||pid!=integer(request,L"pid")||
            !Windows::HasClass(hwnd,request.GetNamedString(L"windowClass").c_str()))return false;
        auto bind=[&](Entry&e){
            e.input.Begin(DWORD(input),false);
            e.bridge.intent=&e.input;e.bridge.queued=queued;
            return e.bridge.InputValid()&&WaitForSingleObject(target,0)==WAIT_TIMEOUT;
        };
        std::unique_ptr<Entry>*empty=nullptr;
        for(auto&slot:entries){
            if(slot&&(!slot->bridge.Live(*slot->ticket)||
                ((slot->returning||GetTickCount64()-slot->bridge.queued>=250)&&slot->bridge.Restored(*slot->ticket))))slot.reset();
            if(!slot){if(!empty)empty=&slot;continue;}
            auto&e=*slot;
            if(e.id.hwnd!=hwnd&&e.receipt!=receipt)continue;
            if(!back||!magic::system::parking::Flow::ReturnWindowOpen(e.returning,e.bridge.queued,queued)||
                e.receipt!=receipt||e.id.hwnd!=hwnd||e.id.pid!=pid||e.id.thread!=thread||
                e.bridge.shell.source!=source||e.bridge.shell.destination!=reserved||
                !bind(e)||!e.bridge.Context(*e.ticket)||!e.bridge.AtParking(*e.ticket)||
                !e.bridge.Suppressed(*e.ticket)||!e.bridge.WriteJournal(*e.ticket,Phase::Returning))return false;
            // A Move HRESULT alone cannot establish that a window arrived.
            e.bridge.submitted=false;
            bool ok=e.bridge.MoveToOrigin(*e.ticket);
            submitted=e.returning=e.bridge.submitted;
            if(ok&&e.bridge.Restored(*e.ticket))slot.reset();
            return ok;
        }
        if(back||!empty)return false;
        auto fresh=std::make_unique<Entry>();auto&e=*fresh;
        if(!bind(e))return false;
        magic::system::DesktopShortcutPress press;
        press.at=queued;press.foreground=hwnd;press.pid=pid;press.thread=DWORD(thread);
        press.monitor=MonitorFromWindow(hwnd,MONITOR_DEFAULTTONULL);
        MONITORINFO info{sizeof(info)};RECT client{};
        if(!press.monitor||!GetMonitorInfoW(press.monitor,&info)||!GetClientRect(hwnd,&client))return false;
        MapWindowPoints(hwnd,nullptr,reinterpret_cast<POINT*>(&client),2);
        press.bounds=info.rcMonitor;
        press.fullscreen=magic::shell::NativeTrueFullscreen(client,press.bounds,
            IsZoomed(hwnd)&&(GetWindowLongPtrW(hwnd,GWL_STYLE)&WS_CAPTION)==WS_CAPTION);
        auto captured=e.bridge.windows.Capture(press);
        if(!captured)return false;
        e.id=std::move(*captured);e.receipt=receipt;
        auto created=(ULONGLONG(e.id.created.dwHighDateTime)<<32)|e.id.created.dwLowDateTime;
        if(created!=integer(request,L"created")||WaitForSingleObject(target,0)!=WAIT_TIMEOUT||
           !e.bridge.Open(e.id,reserved)||e.bridge.shell.source!=source)return false;
        e.ticket=e.bridge.Prepare(e.id);
        if(!e.ticket||!e.bridge.WriteJournal(*e.ticket,Phase::Parking))return false;
        // Reserve the slot before calling the shell. A lost/late response must
        // never cause another outbound request to replace this receipt.
        *empty=std::move(fresh);
        bool ok=e.bridge.MoveToParking(*e.ticket);
        submitted=e.bridge.submitted;
        if(!submitted)empty->reset();
        else if(ok&&e.bridge.AtParking(*e.ticket)&&e.bridge.Suppressed(*e.ticket))
            e.bridge.WriteJournal(*e.ticket,Phase::Parked);
        return ok;
    }
};
}
