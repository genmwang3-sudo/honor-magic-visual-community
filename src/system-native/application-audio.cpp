#include "providers.h"
#include <mmdeviceapi.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <appmodel.h>
#include <deque>

namespace magic::system {
namespace {
constexpr size_t AudioEndpointLimit=32,AudioSessionLimit=256;
std::wstring OwnedString(LPWSTR value,size_t limit=4096){
    std::unique_ptr<wchar_t,decltype(&CoTaskMemFree)> owned(value,CoTaskMemFree);
    if(!value)return {};size_t length=wcsnlen(value,limit+1);return length<=limit?std::wstring(value,length):L"";
}
std::wstring AudioDeviceId(IMMDevice *device){LPWSTR value=nullptr;winrt::check_hresult(device->GetId(&value));return OwnedString(value);}
std::wstring AudioInstanceId(IAudioSessionControl2 *session){LPWSTR value=nullptr;if(FAILED(session->GetSessionInstanceIdentifier(&value)))return {};return OwnedString(value);}
struct AudioSourceState{
    struct Pending{std::wstring device;winrt::com_ptr<IAudioSessionControl> control;};
    std::shared_ptr<ChangeState> wake;std::atomic<bool> active{false};std::atomic<uint64_t> events{0};std::mutex gate;std::deque<Pending> pending;
    explicit AudioSourceState(std::shared_ptr<ChangeState> value):wake(std::move(value)){}
    void Notify(){if(active){++events;wake->Notify(ApplicationAudioProvider::Topic);}}
    void Created(std::wstring const&device,IAudioSessionControl *control){
        if(!active||!control)return;
        {std::scoped_lock lock(gate);if(!active)return;if(pending.size()<AudioSessionLimit){winrt::com_ptr<IAudioSessionControl> own;own.copy_from(control);pending.push_back({device,std::move(own)});}}
        Notify();
    }
    std::deque<Pending> Drain(){std::scoped_lock lock(gate);std::deque<Pending> result;result.swap(pending);return result;}
};
// Callbacks only retain the bounded newly-created control and wake the existing
// broker event channel. Enumeration and COM retirement remain on its MTA owner.
struct AudioSourceEvents final:IAudioSessionEvents,IAudioSessionNotification,IMMNotificationClient{
    std::atomic<ULONG> references{1};std::atomic<bool> active{true};std::shared_ptr<AudioSourceState> state;std::wstring device;
    AudioSourceEvents(std::shared_ptr<AudioSourceState> s,std::wstring d={}):state(std::move(s)),device(std::move(d)){}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void**out)override{if(!out)return E_POINTER;*out=nullptr;if(id==__uuidof(IUnknown)||id==__uuidof(IAudioSessionEvents))*out=static_cast<IAudioSessionEvents*>(this);else if(id==__uuidof(IAudioSessionNotification))*out=static_cast<IAudioSessionNotification*>(this);else if(id==__uuidof(IMMNotificationClient))*out=static_cast<IMMNotificationClient*>(this);else return E_NOINTERFACE;AddRef();return S_OK;}
    ULONG STDMETHODCALLTYPE AddRef()override{return ++references;}ULONG STDMETHODCALLTYPE Release()override{auto n=--references;if(!n)delete this;return n;}
    HRESULT Notify(){if(active)state->Notify();return S_OK;}
    HRESULT STDMETHODCALLTYPE OnDisplayNameChanged(LPCWSTR,LPCGUID)override{return Notify();}
    HRESULT STDMETHODCALLTYPE OnIconPathChanged(LPCWSTR,LPCGUID)override{return Notify();}
    HRESULT STDMETHODCALLTYPE OnSimpleVolumeChanged(float,BOOL,LPCGUID)override{return S_OK;}
    HRESULT STDMETHODCALLTYPE OnChannelVolumeChanged(DWORD,float[],DWORD,LPCGUID)override{return S_OK;}
    HRESULT STDMETHODCALLTYPE OnGroupingParamChanged(LPCGUID,LPCGUID)override{return Notify();}
    HRESULT STDMETHODCALLTYPE OnStateChanged(AudioSessionState)override{return Notify();}
    HRESULT STDMETHODCALLTYPE OnSessionDisconnected(AudioSessionDisconnectReason)override{return Notify();}
    HRESULT STDMETHODCALLTYPE OnSessionCreated(IAudioSessionControl *control)override{if(active)state->Created(device,control);return S_OK;}
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR,DWORD)override{return Notify();}
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR)override{return Notify();}
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR)override{return Notify();}
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow,ERole,LPCWSTR)override{return flow==eRender?Notify():S_OK;}
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR,PROPERTYKEY)override{return Notify();}
};
struct AudioSourceSession{
    winrt::com_ptr<IAudioSessionControl2> control;winrt::com_ptr<AudioSourceEvents> events;bool registered=false;DWORD pid=0;uint64_t born=0;
    ~AudioSourceSession(){if(registered)control->UnregisterAudioSessionNotification(events.get());}
};
struct AudioSourceEndpoint{
    winrt::com_ptr<IMMDevice> device;winrt::com_ptr<IAudioSessionManager2> manager;winrt::com_ptr<AudioSourceEvents> events;bool registered=false;
    std::map<std::wstring,std::unique_ptr<AudioSourceSession>> sessions;
    ~AudioSourceEndpoint(){if(events)events->active=false;sessions.clear();if(registered)manager->UnregisterSessionNotification(events.get());}
};
bool AudioApplication(IAudioSessionControl2 *control,AudioSourceSession &bound,JsonObject &row){
    DWORD pid=0;if(control->IsSystemSoundsSession()==S_OK||control->GetProcessId(&pid)!=S_OK||!pid)return false;
    Handle process{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid)};if(!process.value)return false;
    FILETIME created{},exit{},kernel{},user{};DWORD code=0;
    if(!GetProcessTimes(process,&created,&exit,&kernel,&user)||!GetExitCodeProcess(process,&code)||code!=STILL_ACTIVE)return false;
    auto born=Ticks(created);if(bound.born&&(bound.pid!=pid||bound.born!=born))return false;
    std::wstring executable;try{executable=Image(process);}catch(...){return false;}
    if(executable.empty()||executable.size()>4096)return false;
    std::wstring aumid;UINT length=0;auto appResult=GetApplicationUserModelId(process,&length,nullptr);
    if(appResult==ERROR_INSUFFICIENT_BUFFER&&length>0&&length<=513){std::vector<wchar_t> buffer(length);if(GetApplicationUserModelId(process,&length,buffer.data())==ERROR_SUCCESS)aumid=buffer.data();}
    std::wstring family;UINT familyLength=0;
    if(GetPackageFamilyName(process,&familyLength,nullptr)==ERROR_INSUFFICIENT_BUFFER&&familyLength>0&&familyLength<=257){std::vector<wchar_t> buffer(familyLength);if(GetPackageFamilyName(process,&familyLength,buffer.data())==ERROR_SUCCESS)family=buffer.data();}
    bool packageVerified=!family.empty()&&aumid.size()>family.size()+1&&_wcsnicmp(aumid.c_str(),(family+L"!").c_str(),family.size()+1)==0;
    if(!packageVerified)family.clear();Text(row,L"packageFamily",family);Flag(row,L"packageVerified",packageVerified);
    AudioSessionState state{};if(FAILED(control->GetState(&state))||state==AudioSessionStateExpired)return false;
    bound.pid=pid;bound.born=born;
    Text(row,L"executable",executable);Text(row,L"aumid",aumid);Number(row,L"pid",pid);Text(row,L"processCreated",std::to_wstring(born));Flag(row,L"active",state==AudioSessionStateActive);
    LPWSTR display=nullptr;if(SUCCEEDED(control->GetDisplayName(&display)))Text(row,L"displayName",OwnedString(display,512));
    // Peak is an optional point-in-time observation, never a polling loop or
    // a transport capability. Active WASAPI streams need not contain sound.
    if(auto meter=bound.control.try_as<IAudioMeterInformation>()){float peak=0;if(SUCCEEDED(meter->GetPeakValue(&peak))&&std::isfinite(peak)&&peak>=0&&peak<=1)Number(row,L"peak",peak);}
    return true;
}
}
struct ApplicationAudioProvider::Impl{
    std::shared_ptr<AudioSourceState> state;bool subscribed=false,endpointRegistered=false;std::recursive_mutex gate;uint64_t reads=0;
    winrt::com_ptr<IMMDeviceEnumerator> enumerator;winrt::com_ptr<AudioSourceEvents> endpointEvents;std::map<std::wstring,std::unique_ptr<AudioSourceEndpoint>> endpoints;
    explicit Impl(std::shared_ptr<ChangeState> wake):state(std::make_shared<AudioSourceState>(std::move(wake))){}
    void Release(){state->active=false;if(endpointEvents)endpointEvents->active=false;if(enumerator&&endpointRegistered)enumerator->UnregisterEndpointNotificationCallback(endpointEvents.get());endpointRegistered=false;endpoints.clear();state->Drain().clear();endpointEvents=nullptr;enumerator=nullptr;}
    ~Impl(){Release();}
    void Prepare(){
        if(!enumerator)winrt::check_hresult(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_INPROC_SERVER,__uuidof(IMMDeviceEnumerator),enumerator.put_void()));
        if(subscribed&&!endpointRegistered){endpointEvents.attach(new AudioSourceEvents(state));winrt::check_hresult(enumerator->RegisterEndpointNotificationCallback(endpointEvents.get()));endpointRegistered=true;}
    }
    void Remember(AudioSourceEndpoint &endpoint,IAudioSessionControl *control,size_t &total){
        auto value=winrt::com_ptr<IAudioSessionControl2>{};if(FAILED(control->QueryInterface(__uuidof(IAudioSessionControl2),value.put_void())))return;
        auto id=AudioInstanceId(value.get());if(id.empty()||endpoint.sessions.contains(id)||total>=AudioSessionLimit)return;
        auto session=std::make_unique<AudioSourceSession>();session->control=std::move(value);JsonObject identity;if(!AudioApplication(session->control.get(),*session,identity))return;
        if(subscribed){session->events=endpoint.events;winrt::check_hresult(session->control->RegisterAudioSessionNotification(session->events.get()));session->registered=true;}
        endpoint.sessions.emplace(id,std::move(session));++total;
    }
    size_t Count()const{size_t count=0;for(auto const&[_,e]:endpoints)count+=e->sessions.size();return count;}
    JsonObject Health()const{JsonObject r;Flag(r,L"available",true);Flag(r,L"subscribed",subscribed);Number(r,L"endpointCallbacks",endpointRegistered?1:0);Number(r,L"managerCallbacks",subscribed?endpoints.size():0);Number(r,L"sessionCallbacks",subscribed?Count():0);Number(r,L"cachedSessions",Count());Number(r,L"events",double(state->events.load()));Number(r,L"reads",double(reads));Flag(r,L"polling",false);Number(r,L"endpointLimit",AudioEndpointLimit);Number(r,L"sessionLimit",AudioSessionLimit);Number(r,L"jsonBudgetBytes",512*1024);return r;}
    JsonObject Read(){
        ++reads;Prepare();bool truncated=false;winrt::com_ptr<IMMDeviceCollection> devices;winrt::check_hresult(enumerator->EnumAudioEndpoints(eRender,DEVICE_STATE_ACTIVE,devices.put()));UINT count=0;winrt::check_hresult(devices->GetCount(&count));truncated=count>AudioEndpointLimit;
        std::set<std::wstring> live;size_t total=Count();
        for(UINT n=0;n<std::min<UINT>(count,UINT(AudioEndpointLimit));++n){
            winrt::com_ptr<IMMDevice> device;if(FAILED(devices->Item(n,device.put())))continue;
            try{
                auto id=AudioDeviceId(device.get());if(id.empty())continue;live.insert(id);
                if(!endpoints.contains(id)){
                    auto endpoint=std::make_unique<AudioSourceEndpoint>();endpoint->device=device;endpoint->events.attach(new AudioSourceEvents(state,id));winrt::check_hresult(device->Activate(__uuidof(IAudioSessionManager2),CLSCTX_INPROC_SERVER,nullptr,endpoint->manager.put_void()));
                    if(subscribed){winrt::check_hresult(endpoint->manager->RegisterSessionNotification(endpoint->events.get()));endpoint->registered=true;}
                    endpoints.emplace(id,std::move(endpoint));
                }
                auto &endpoint=*endpoints.at(id);winrt::com_ptr<IAudioSessionEnumerator> sessions;winrt::check_hresult(endpoint.manager->GetSessionEnumerator(sessions.put()));int size=0;winrt::check_hresult(sessions->GetCount(&size)); // Required by the public session-notification contract.
                for(int i=0;i<std::min(size,int(AudioSessionLimit));++i){winrt::com_ptr<IAudioSessionControl> control;if(SUCCEEDED(sessions->GetSession(i,control.put())))Remember(endpoint,control.get(),total);}
                if(size>int(AudioSessionLimit)||total>=AudioSessionLimit)truncated=true;
            }catch(winrt::hresult_error const&){/* A removed/invalidated output does not hide the other outputs. */}
        }
        for(auto it=endpoints.begin();it!=endpoints.end();)if(!live.contains(it->first))it=endpoints.erase(it);else ++it;
        total=Count();
        // Enumeration alone can miss newly announced sessions. Keep the actual
        // OnSessionCreated controls and deduplicate by endpoint + instance ID.
        for(auto &pending:state->Drain())if(auto it=endpoints.find(pending.device);it!=endpoints.end())Remember(*it->second,pending.control.get(),total);
        JsonArray rows;unsigned skipped=0;size_t jsonBytes=0;
        for(auto &[device,endpoint]:endpoints)for(auto it=endpoint->sessions.begin();it!=endpoint->sessions.end();){
            auto &session=*it->second;JsonObject row;
            if(!AudioApplication(session.control.get(),session,row)){it=endpoint->sessions.erase(it);++skipped;continue;}
            Text(row,L"id",it->first);Text(row,L"deviceId",device);size_t estimate=row.Stringify().size()*3;if(jsonBytes+estimate<=512*1024){rows.Append(row);jsonBytes+=estimate;}else truncated=true;++it;
        }
        auto r=Health();r.Insert(L"sessions",rows);Number(r,L"outputs",endpoints.size());Number(r,L"skippedUnidentifiable",skipped);Flag(r,L"truncated",truncated);return r;
    }
};
ApplicationAudioProvider::ApplicationAudioProvider(std::shared_ptr<ChangeState> state):impl(std::make_unique<Impl>(std::move(state))){}
ApplicationAudioProvider::~ApplicationAudioProvider()=default;
JsonObject ApplicationAudioProvider::Health()const{std::scoped_lock lock(impl->gate);return impl->Health();}
JsonObject ApplicationAudioProvider::Subscribe(bool enabled){
    std::scoped_lock lock(impl->gate);if(!enabled){impl->subscribed=false;impl->Release();return impl->Health();}
    if(impl->subscribed)return impl->Health();impl->subscribed=true;impl->state->active=true;
    try{impl->Read();return impl->Health();}catch(...){impl->subscribed=false;impl->Release();throw;}
}
JsonObject ApplicationAudioProvider::Read(){std::scoped_lock lock(impl->gate);try{auto result=impl->Read();if(!impl->subscribed)impl->Release();return result;}catch(...){if(!impl->subscribed)impl->Release();throw;}}
}
