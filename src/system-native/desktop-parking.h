#pragma once
#include "desktop-parking-bridge.h"

// One private STA only when explicitly opted in. The hotkey callback never
// waits for COM or for the user's shell. No polling while the view is parked.
namespace magic::system {
class DesktopParking {
    using Identity=DesktopShortcutWindows::Identity;
    using Flow=parking::Flow;
    using Reason=Flow::ReturnReason;
    using Group=DesktopParkingGroup<parking::Bridge>;
    GUID destination{};
    std::shared_ptr<ChangeState> wake;
    Group group;
    Handle signal{CreateEventW(nullptr,FALSE,FALSE,nullptr)};
    std::thread worker;

    static DWORD Input(){
        LASTINPUTINFO last{sizeof(last)};
        return GetLastInputInfo(&last)?last.dwTime:0;
    }
    static void Pump(DWORD ms,HANDLE signal){
        if(MsgWaitForMultipleObjectsEx(1,&signal,ms,QS_ALLINPUT,MWMO_INPUTAVAILABLE)==WAIT_OBJECT_0+1){
            MSG msg{};
            for(int n=0;n<32&&PeekMessageW(&msg,nullptr,0,0,PM_REMOVE);++n){
                TranslateMessage(&msg);DispatchMessageW(&msg);
            }
        }
    }
    void Loop(){
        HRESULT hr=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
        if(FAILED(hr)){
            group.Stop(GetTickCount64(),0);
            bool ignored=false;
            group.Advance(destination,ignored); // no flow opened before COM initialization
            return;
        }
        for(;;){
            bool notify=false;
            auto wait=group.Advance(destination,notify);
            if(notify)wake->Notify();
            if(wait==Group::Wait::Done)break;
            Pump(wait==Group::Wait::Confirm?12:INFINITE,signal.value);
        }
        CoUninitialize();
    }
public:
    bool Matches(GUID const&id)const{return destination==id;}
    bool CloseIfIdle(){return group.CloseIfIdle();}
    bool LateReply(ULONGLONG request,bool declined){
        if(!group.LateReply(request,declined))return false;
        if(declined)SetEvent(signal.value);
        return true;
    }
    static std::shared_ptr<DesktopParking> Create(std::shared_ptr<ChangeState> const&state,GUID const&id){
        if(id==GUID_NULL||!parking::Shell::Supported())return {};
        try{
            auto client=std::make_shared<DesktopParking>();
            if(!client->signal.value)return {};
            client->destination=id;client->wake=state;
            client->worker=std::thread([self=client.get()]{self->Loop();});
            return client;
        }catch(...){return {};}
    }
    ~DesktopParking(){
        group.Stop(GetTickCount64(),Input());
        SetEvent(signal.value);
        if(worker.joinable())worker.join();
    }
    bool Begin(Identity const&id,DWORD verifiedInput){
        // Do not adopt unrelated input arriving after IntentCurrent().
        // The STA verifies this chord again before any shell transaction.
        auto token=std::to_wstring(reinterpret_cast<UINT_PTR>(id.cookie));
        auto status=group.Begin(id,std::move(token),GetTickCount64(),verifiedInput);
        if(status==Group::Admission::Closed)return false;
        id.Trace(status==Group::Admission::Queued?L"queued":status==Group::Admission::Duplicate?L"duplicate":L"queue_rejected");
        if(status==Group::Admission::Queued)SetEvent(signal.value);
        // Refusing a duplicate HWND or a full batch must not race the original
        // operation with a fallback minimize, or release the original cookie.
        if(status==Group::Admission::Rejected)parking::Bridge::Release(id);
        return true;
    }
    void Disarm(){group.Disarm();}
    void KeyReleased(DWORD previous,DWORD current){group.KeyReleased(previous,current);}
    bool Return(Reason reason,std::wstring const&token={},DWORD chordTime=0){
        auto input=Input();
        if(reason==Reason::WinD&&input!=chordTime)return false;
        if(!group.Return(reason,token,GetTickCount64(),input))return false;
        SetEvent(signal.value);return true;
    }
    void WindowChanged(HWND hwnd,bool replaced){
        if(group.WindowChanged(hwnd,replaced))SetEvent(signal.value);
    }
    void Snapshot(JsonObject &snapshot){
        auto records=group.Snapshot();
        if(records.empty())return;
        JsonArray rows;
        for(auto const&record:records){
            JsonObject row;
            Text(row,L"token",record.token);Text(row,L"image",record.image);
            Number(row,L"slot",double(record.slot));Flag(row,L"recovery",record.recovery);
            Flag(row,L"confirmed",record.confirmed);
            rows.Append(row);
        }
        snapshot.Insert(L"desktopParking",rows);
    }
};
}
