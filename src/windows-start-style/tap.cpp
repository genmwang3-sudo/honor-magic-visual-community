#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <ocidl.h>
#ifdef GetCurrentTime
#undef GetCurrentTime
#endif
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.UI.Xaml.h>
#include <winrt/Windows.UI.Xaml.Controls.h>
#include <xamlom.h>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include "wire.h"
#include "background-cover.h"
#include "bootstrap.h"
#ifdef MAGIC_START_STYLE_OWNED_FIXTURE
#include "owned-fixture.h"
#endif
using namespace winrt;
using namespace Windows::UI::Xaml;
using namespace Windows::UI::Xaml::Controls;
using namespace Windows::UI::Xaml::Media;
using namespace MagicWindowsStartStyle;
namespace {
HMODULE module=nullptr;
#ifdef MAGIC_START_STYLE_OWNED_FIXTURE
std::atomic<std::uint32_t> fixtureStage=0,fixtureSites=0,fixtureUi=0,fixtureWorker=0;
std::atomic<HRESULT> fixtureResult=E_PENDING,fixtureSiteResult=E_PENDING;
std::atomic<unsigned> fixtureWorkers=0,fixtureWindows=0,fixtureSlots=0,fixtureSubscribed=0,fixturePending=0,fixtureCancelled=0,fixtureApplied=0,fixtureSampledHandles=0;
std::atomic<std::uint64_t> fixturePublications=0,fixtureTaken=0,fixtureRootGeneration=0,fixtureCapturedRootGeneration=0,fixtureReplyCompleted=0,fixtureSentPublication=0,fixtureSamplePublication=0;
std::atomic<bool> fixtureHoldNext=false,fixtureSendCaptured=false,fixtureHoldDispatch=false,fixtureDispatchCaptured=false;std::atomic<unsigned> fixtureWriteAttempts=0;
std::mutex fixtureGateLock,fixtureSendLock;Handle fixtureRelease,fixtureCaptured,fixtureCancel,fixtureReplyDone,fixtureDrained;
void FixtureState(State const& state)noexcept{fixtureWorkers=state.workerCount;fixtureWindows=state.messageWindowCount;fixtureSlots=state.slotReferenceCount;fixtureSubscribed=state.treeSubscribed;fixturePending=state.restore.pending;fixtureApplied=state.applied;fixtureRootGeneration=state.rootGeneration;}
void FixturePrepare(){std::lock_guard lock(fixtureGateLock);if(!fixtureCancel)fixtureCancel.Reset(CreateEventW(nullptr,TRUE,FALSE,nullptr));if(!fixtureCancel)throw_last_error();if(!fixtureReplyDone)fixtureReplyDone.Reset(CreateEventW(nullptr,TRUE,TRUE,nullptr));if(!fixtureReplyDone)throw_last_error();if(!fixtureDrained)fixtureDrained.Reset(CreateEventW(nullptr,TRUE,TRUE,nullptr));if(!fixtureDrained)throw_last_error();ResetEvent(fixtureCancel.Get());SetEvent(fixtureReplyDone.Get());fixtureCancelled=0;fixtureReplyCompleted=0;fixtureWriteAttempts=0;fixtureHoldDispatch=false;fixtureDispatchCaptured=false;fixturePublications=0;fixtureTaken=0;fixtureSentPublication=0;fixtureSamplePublication=0;SetEvent(fixtureDrained.Get());}
void FixturePauseReply(Process const& parent,Process const& helper,State const& snapshot){
    if(!fixtureHoldNext.exchange(false))return;HANDLE released=nullptr,captured=nullptr;{std::lock_guard lock(fixtureGateLock);released=fixtureRelease.Get();captured=fixtureCaptured.Get();}
    fixtureCapturedRootGeneration=snapshot.rootGeneration;fixtureSendCaptured=true;SetEvent(captured);HANDLE waits[]{released,parent.handle.Get(),helper.handle.Get()};auto result=WaitForMultipleObjects(3,waits,FALSE,5000);fixtureSendCaptured=false;
    if(result!=WAIT_OBJECT_0)throw hresult_error(HRESULT_FROM_WIN32(result==WAIT_TIMEOUT?ERROR_TIMEOUT:ERROR_OPERATION_ABORTED));
}
void FixturePauseDispatch(){
    if(!fixtureHoldDispatch.exchange(false))return;HANDLE released=nullptr,captured=nullptr;{std::lock_guard lock(fixtureGateLock);released=fixtureRelease.Get();captured=fixtureCaptured.Get();}
    fixtureDispatchCaptured=true;SetEvent(captured);auto result=WaitForSingleObject(released,5000);fixtureDispatchCaptured=false;
    if(result!=WAIT_OBJECT_0)throw hresult_error(HRESULT_FROM_WIN32(result==WAIT_TIMEOUT?ERROR_TIMEOUT:ERROR_OPERATION_ABORTED));
}
std::atomic<std::uint32_t> fixtureInitLength=0,fixtureInitQuotes=0,fixtureInitNulls=0;std::atomic<std::uint16_t> fixtureInitHead[32]{},fixtureInitTail[16]{};
void Observe(unsigned stage,HRESULT error=S_OK)noexcept{fixtureStage=stage;fixtureResult=error;}
#else
void Observe(unsigned,HRESULT=S_OK)noexcept{}
#endif
constexpr UINT RunJob=WM_APP+0x431,ScanTree=WM_APP+0x432,VerifyLayers=WM_APP+0x433,CancelSession=WM_APP+0x434,FinishSession=WM_APP+0x435,RetireRoot=WM_APP+0x436;
struct Node {InstanceHandle parent=0;std::wstring type,name;};
struct Job {Request request;Handle done{CreateEventW(nullptr,TRUE,FALSE,nullptr)};};
struct Tap;
struct Lifetime {Tap* owner=nullptr;std::uint64_t generation=0;};
struct Slot {
    InstanceHandle handle=0;std::uint64_t generation=0;bool overlay=false;Border element{nullptr};
    std::unique_ptr<BackgroundCover> background;std::unique_ptr<OverlayCover> decoration;
    event_token theme{},unloaded{};long long changed=0;bool hooked=false;
};
struct Tap final:IObjectWithSite,IVisualTreeServiceCallback2 {
    std::atomic<ULONG> refs{1};com_ptr<IXamlDiagnostics> diagnostics;com_ptr<IVisualTreeService> service;
    Process self,parent,helper;std::wstring codeDirectory,nonce,sessionEpoch,pipeName,className;
    Handle targetLease;bool leaseOwned=false;
    Handle control,changed{CreateEventW(nullptr,TRUE,FALSE,nullptr)},cleanupDone{CreateEventW(nullptr,TRUE,FALSE,nullptr)},finishDone{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
    std::atomic<HWND> window=nullptr;DWORD uiThread=0;std::atomic<bool> cancelled=false,subscribed=false,ready=false,scanQueued=false,running=false,emergencyCleanupQueued=false;
    std::atomic<std::uint64_t> treeGeneration=0;std::uint64_t slotSerial=0;InstanceHandle treeRoot=0;std::set<InstanceHandle> candidateRoots;std::atomic<InstanceHandle> mainHandle=0,overlayHandle=0;
    std::mutex treeLock;std::map<InstanceHandle,Node> nodes;bool treeOverflow=false;
    std::mutex controlLock,stateLock;State state;Request last;
    std::mutex jobLock;std::shared_ptr<Job> queued,waiting;
    std::vector<std::unique_ptr<Slot>> slots;bool desired=false,mutating=false,finishing=false,cleanupFrameRetryUsed=false;Level level=Level::Medium;double opacity=1;
    event_token renderToken{};bool renderPending=false;std::uint64_t renderGeneration=0;
    std::shared_ptr<Lifetime> life=std::make_shared<Lifetime>();
    Tap(){Observe(103);life->owner=this;}
    ~Tap()=default;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid,void** out)override{
        if(!out)return E_POINTER;*out=nullptr;if(iid==__uuidof(IUnknown)||iid==__uuidof(IObjectWithSite))*out=static_cast<IObjectWithSite*>(this);
        else if(iid==__uuidof(IVisualTreeServiceCallback)||iid==__uuidof(IVisualTreeServiceCallback2))*out=static_cast<IVisualTreeServiceCallback2*>(this);else return E_NOINTERFACE;AddRef();return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef()override{return ++refs;}
    ULONG STDMETHODCALLTYPE Release()override{auto n=--refs;if(!n)delete this;return n;}
    State Copy(){std::lock_guard lock(stateLock);return state;}
        State TakeSnapshotAndReset(){std::lock_guard lock(stateLock);ResetEvent(changed.Get());
#ifdef MAGIC_START_STYLE_OWNED_FIXTURE
        fixtureTaken=fixturePublications.load();
#endif
        return state;}
    void Publish(std::function<void(State&)> update){std::lock_guard lock(stateLock);update(state);
#ifdef MAGIC_START_STYLE_OWNED_FIXTURE
FixtureState(state);++fixturePublications;if(fixtureDrained)ResetEvent(fixtureDrained.Get());
#endif
if(changed)SetEvent(changed.Get());}
    void Fail(std::wstring reason,HRESULT error=E_FAIL){Publish([&](State& s){s.phase=Phase::Unsupported;s.reason=std::move(reason);s.hresult=error;s.applied=false;});}
    static LRESULT CALLBACK WindowProc(HWND h,UINT m,WPARAM w,LPARAM l){
        auto tap=reinterpret_cast<Tap*>(GetWindowLongPtrW(h,GWLP_USERDATA));if(m==WM_NCCREATE){tap=static_cast<Tap*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);SetWindowLongPtrW(h,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(tap));}
        if(tap){try{
            if(m==RunJob){tap->CommandUI();return 0;}
            if(m==ScanTree){tap->scanQueued=false;if(tap->desired&&!tap->cancelled&&tap->ready)tap->ApplyUI();return 0;}
            if(m==VerifyLayers){tap->VerifyUI();return 0;}
            if(m==CancelSession){tap->desired=false;tap->ClearUI(true);return 0;}
            if(m==FinishSession){tap->FinishUI();return 0;}
            if(m==RetireRoot){if(std::any_of(tap->slots.begin(),tap->slots.end(),[&](auto const& slot){return slot->generation==w;})){tap->CancelRender();tap->CloseSlots();tap->Publish([](State& s){s.applied=false;s.phase=Phase::Applying;s.reason=L"awaiting-rebuilt-main-root";});if(tap->desired&&!tap->cancelled)tap->QueueScan();}return 0;}
        }catch(hresult_error const& error){tap->EmergencyFailure(error.code());tap->CompleteJob();}
         catch(...){tap->EmergencyFailure(E_FAIL);tap->CompleteJob();}}
        return DefWindowProcW(h,m,w,l);
    }
    bool Authenticate(Bootstrap const& init){
        Observe(3);
        Observe(4);nonce=init.nonce;sessionEpoch=init.epoch;if(!Nonce(nonce)||!Nonce(sessionEpoch))return false;
        Observe(5);codeDirectory=Directory(ModulePath(module));if(!EqualPath(ModulePath(module),Canonical((std::filesystem::path(codeDirectory)/TapFileName()).wstring())))return false;
        Observe(6);std::wstring reason;if(!ReadProcess(GetCurrentProcessId(),self,reason)||!TrustedTarget(self,self,codeDirectory,init.parent.pid,reason))return false;
        Observe(7);if(init.target.pid!=GetCurrentProcessId()||init.target.created!=self.identity.process.created)return false;
        Observe(8);if(!ReadProcess(init.parent.pid,parent,reason)||parent.identity.process.created!=init.parent.created||!TrustedParent(parent,self,codeDirectory,reason))return false;
        Observe(9);if(!ReadProcess(init.helper.pid,helper,reason)||helper.identity.process.created!=init.helper.created||!SameMedium(helper,self))return false;
#ifdef MAGIC_START_STYLE_OWNED_FIXTURE
        auto helperName=TestInjectorName;
#else
        auto helperName=InjectorName;
#endif
        if(!EqualPath(helper.identity.imagePath,Canonical((std::filesystem::path(codeDirectory)/helperName).wstring())))return false;
        Observe(10);pipeName=L"\\\\.\\pipe\\"+std::wstring(TapPipePrefix)+nonce;return true;
    }
    HRESULT SetSiteImpl(IUnknown* site){
        if(!site){Cancel();if(window)PostMessageW(window,CancelSession,0,0);{std::lock_guard lock(controlLock);if(control)CancelIoEx(control.Get(),nullptr);}return S_OK;}
        if(running||window)return HRESULT_FROM_WIN32(ERROR_BUSY);
        try{
            Observe(1);com_ptr<IXamlDiagnostics> d;check_hresult(site->QueryInterface(__uuidof(IXamlDiagnostics),d.put_void()));BSTR data=nullptr;check_hresult(d->GetInitializationData(&data));
            Observe(2);auto initializationLength=data?SysStringLen(data):0u;if(initializationLength>BootstrapLimit){SysFreeString(data);return E_INVALIDARG;}std::wstring text=data?std::wstring(data,initializationLength):L"";SysFreeString(data);
#ifdef MAGIC_START_STYLE_OWNED_FIXTURE
            fixtureInitLength=static_cast<std::uint32_t>(text.size());fixtureInitQuotes=static_cast<std::uint32_t>(std::count(text.begin(),text.end(),L'"'));fixtureInitNulls=static_cast<std::uint32_t>(std::count(text.begin(),text.end(),L'\0'));
            for(unsigned n=0;n<32;++n)fixtureInitHead[n]=n<text.size()?static_cast<std::uint16_t>(text[n]):0;
            for(unsigned n=0;n<16;++n)fixtureInitTail[n]=text.size()>=16?static_cast<std::uint16_t>(text[text.size()-16+n]):0;
#endif
            Bootstrap init;if(!DecodeBootstrap(text,init)||!Authenticate(init))return E_ACCESSDENIED;
            com_ptr<IVisualTreeService> s;check_hresult(site->QueryInterface(__uuidof(IVisualTreeService),s.put_void()));diagnostics=std::move(d);service=std::move(s);uiThread=GetCurrentThreadId();
            cancelled=false;emergencyCleanupQueued=false;desired=false;ready=false;treeOverflow=false;nodes.clear();candidateRoots.clear();slots.clear();life->owner=this;++life->generation;
            {std::lock_guard lock(stateLock);state=State{};state.target=self.identity;state.phase=Phase::Attached;state.reason=L"authenticated-tap-attached";last=Request{};last.nonce=nonce;last.sessionEpoch=sessionEpoch;}
#ifdef MAGIC_START_STYLE_OWNED_FIXTURE
            className=L"MagicWindowsStartStyleDispatch.fixture."+std::wstring(SourceCommit);
#else
            className=L"MagicWindowsStartStyleDispatch.production."+std::wstring(SourceCommit);
#endif
            WNDCLASSW cls{};cls.hInstance=module;cls.lpfnWndProc=WindowProc;cls.lpszClassName=className.c_str();
            if(!RegisterClassW(&cls)){
                auto error=GetLastError();WNDCLASSW existing{};if(error!=ERROR_CLASS_ALREADY_EXISTS||!GetClassInfoW(module,className.c_str(),&existing)||existing.hInstance!=module||existing.lpfnWndProc!=WindowProc)return HRESULT_FROM_WIN32(error);
            }
            AddRef();window=CreateWindowExW(0,cls.lpszClassName,L"",0,0,0,0,0,HWND_MESSAGE,nullptr,module,this);
            if(!window){Release();return HRESULT_FROM_WIN32(GetLastError());}
            Observe(11);
#ifdef MAGIC_START_STYLE_OWNED_FIXTURE
FixturePrepare();
#endif
running=true;Publish([](State& st){st.workerCount=1;st.messageWindowCount=1;});AddRef();
            auto thread=CreateThread(nullptr,0,[](void* p)->DWORD{auto tap=static_cast<Tap*>(p);try{tap->Worker();}catch(...){tap->EmergencyDrain();}tap->Release();return 0;},this,0,nullptr);
            if(!thread){running=false;Release();FinishUI();return HRESULT_FROM_WIN32(GetLastError());}CloseHandle(thread);return S_OK;
        }catch(hresult_error const& error){return error.code();}catch(...){return E_INVALIDARG;}
    }
    void Cancel()noexcept{
        cancelled=true;
        try{std::lock_guard lock(stateLock);state.applied=false;state.phase=Phase::Restoring;state.restore.pending=std::max(state.restore.pending,state.slotReferenceCount+(subscribed?1u:0u));
#ifdef MAGIC_START_STYLE_OWNED_FIXTURE
            FixtureState(state);fixtureCancelled=1;++fixturePublications;{std::lock_guard gate(fixtureGateLock);if(fixtureCancel)SetEvent(fixtureCancel.Get());}
#endif
            if(changed)SetEvent(changed.Get());
        }catch(...){}
    }
    void EmergencyFailure(HRESULT error)noexcept{
        Cancel();try{std::lock_guard lock(stateLock);state.applied=false;state.phase=Phase::Failed;state.hresult=error;state.reason.clear();state.restore.pending=std::max(1u,state.restore.pending);}catch(...){}
        if(changed)SetEvent(changed.Get());if(window&&!emergencyCleanupQueued.exchange(true))PostMessageW(window,CancelSession,0,0);
    }
    void EmergencyDrain()noexcept{
        EmergencyFailure(E_FAIL);
        try{Unsubscribe();ResetEvent(cleanupDone.Get());if(window)PostMessageW(window,CancelSession,0,0);WaitForSingleObject(cleanupDone.Get(),INFINITE);
            if(window)PostMessageW(window,FinishSession,0,0);WaitForSingleObject(finishDone.Get(),INFINITE);
            if(leaseOwned){ReleaseMutex(targetLease.Get());leaseOwned=false;}targetLease.Reset();{std::lock_guard lock(controlLock);control.Reset();}running=false;
        }catch(...){} // Keep UI owner/ref responsibility if recovery itself fails.
    }
    HRESULT STDMETHODCALLTYPE SetSite(IUnknown* site)noexcept override{try{auto result=SetSiteImpl(site);
#ifdef MAGIC_START_STYLE_OWNED_FIXTURE
fixtureSiteResult=result;++fixtureSites;if(FAILED(result))fixtureResult=result;fixtureUi=GetCurrentThreadId();
#endif
return result;}catch(std::bad_alloc const&){EmergencyFailure(E_OUTOFMEMORY);return E_OUTOFMEMORY;}catch(...){EmergencyFailure(E_FAIL);return E_FAIL;}}
    HRESULT STDMETHODCALLTYPE OnVisualTreeChange(ParentChildRelation relation,VisualElement element,VisualMutationType mutation)noexcept override{try{return TreeChanged(relation,element,mutation);}catch(std::bad_alloc const&){EmergencyFailure(E_OUTOFMEMORY);return E_OUTOFMEMORY;}catch(...){EmergencyFailure(E_FAIL);return E_FAIL;}}
    HRESULT STDMETHODCALLTYPE OnElementStateChanged(InstanceHandle handle,VisualElementState value,LPCWSTR)noexcept override{try{return ElementState(handle,value);}catch(...){EmergencyFailure(E_FAIL);return E_FAIL;}}
    HRESULT STDMETHODCALLTYPE GetSite(REFIID iid,void** out)noexcept override{if(!out)return E_POINTER;*out=nullptr;return diagnostics?diagnostics->QueryInterface(iid,out):E_FAIL;}
    void CompleteJob(){if(waiting){SetEvent(waiting->done.Get());waiting.reset();}}
    void QueueScan(){if(window&&!scanQueued.exchange(true))PostMessageW(window,ScanTree,0,0);}
    bool Root(Node const& node)const{
#ifdef MAGIC_START_STYLE_OWNED_FIXTURE
        return node.type==L"Windows.UI.Xaml.Controls.Grid"&&node.name==L"MagicStartStyleOwnRoot";
#else
        return node.type==L"StartDocked.LauncherFrame"||node.type==L"StartMenu.StartBlendedFlexFrame";
#endif
    }
    bool UnderMain(InstanceHandle handle)const{
        bool mainMenu=false,rootGrid=false,rootContent=false;
        for(unsigned depth=0;depth<64&&handle;++depth){auto it=nodes.find(handle);if(it==nodes.end())return false;auto const& node=it->second;
            if(node.name==L"CompanionRoot"||node.type==L"StartMenu.StartMenuCompanion"||node.type==L"StartDocked.StartMenuCompanion")return false;
            bool grid=node.type==L"Windows.UI.Xaml.Controls.Grid";mainMenu=mainMenu||(grid&&node.name==L"MainMenu");rootGrid=rootGrid||(grid&&node.name==L"RootGrid");rootContent=rootContent||(grid&&node.name==L"RootContent");
            if(handle==treeRoot){
#ifdef MAGIC_START_STYLE_OWNED_FIXTURE
                return mainMenu;
#else
                return node.type==L"StartDocked.LauncherFrame"?(rootGrid&&rootContent):mainMenu;
#endif
            }handle=node.parent;
        }return false;
    }
    static std::wstring RoleName(BSTR value){
        if(!value||SysStringLen(value)>64)return {};
        for(auto name:{L"MainMenu",L"RootGrid",L"RootContent",L"CompanionRoot",L"AcrylicBorder",L"AcrylicOverlay",L"MagicStartStyleOwnRoot"})if(wcscmp(value,name)==0)return name;return {};
    }
    static std::wstring RoleType(BSTR value){
        if(!value||SysStringLen(value)>160)return {};
        for(auto name:{L"Windows.UI.Xaml.Controls.Border",L"Windows.UI.Xaml.Controls.Grid",L"StartDocked.LauncherFrame",L"StartMenu.StartBlendedFlexFrame",L"StartMenu.StartMenuCompanion",L"StartDocked.StartMenuCompanion"})if(wcscmp(value,name)==0)return name;return {};
    }
    HRESULT TreeChanged(ParentChildRelation relation,VisualElement element,VisualMutationType mutation){
        if(cancelled||!subscribed)return S_OK;
        {std::lock_guard lock(treeLock);
            if(mutation==Add){
                Node node{relation.Parent,RoleType(element.Type),RoleName(element.Name)};
                if(Root(node)&&candidateRoots.insert(element.Handle).second){treeRoot=candidateRoots.size()==1?*candidateRoots.begin():0;++treeGeneration;}
                if(nodes.size()>=NodeLimit&&!nodes.contains(element.Handle)){treeOverflow=true;QueueScan();return S_OK;}
                nodes[element.Handle]=std::move(node);
            }else{
                std::set<InstanceHandle> removed{element.Handle};
                for(unsigned depth=0;depth<64;++depth){bool grew=false;for(auto const& [handle,node]:nodes){if(removed.contains(node.parent)&&!removed.contains(handle)){removed.insert(handle);grew=true;}}if(!grew)break;}
                bool rootRemoved=false;for(auto handle:removed){nodes.erase(handle);rootRemoved=candidateRoots.erase(handle)>0||rootRemoved;}if(rootRemoved){treeRoot=candidateRoots.size()==1?*candidateRoots.begin():0;++treeGeneration;}
            }
        }QueueScan();return S_OK;
    }
    HRESULT ElementState(InstanceHandle handle,VisualElementState stateValue){bool related=handle!=0&&(handle==mainHandle.load()||handle==overlayHandle.load());{std::lock_guard lock(treeLock);related=related||(handle!=0&&handle==treeRoot);}if(related&&stateValue!=VisualElementState::ErrorResolved)Fail(L"background-diagnostics-resource-error");return S_OK;}
    void Unhook(Slot& slot){
        if(!slot.hooked)return;slot.element.ActualThemeChanged(slot.theme);slot.element.Unloaded(slot.unloaded);
        slot.element.UnregisterPropertyChangedCallback(slot.overlay?UIElement::OpacityProperty():Border::BackgroundProperty(),slot.changed);slot.hooked=false;
    }
    void CancelRender(){++renderGeneration;if(renderPending){CompositionTarget::Rendering(renderToken);renderPending=false;}}
    void OnceAfterFrame(){
        if(renderPending)return;auto guard=std::weak_ptr<Lifetime>(life);auto generation=life->generation;auto render=++renderGeneration;renderPending=true;
        renderToken=CompositionTarget::Rendering([guard,generation,render](auto const&,auto const&){auto token=guard.lock();if(!token||!token->owner||token->generation!=generation)return;auto tap=token->owner;if(tap->renderGeneration!=render)return;tap->CancelRender();if(tap->desired&&!tap->cancelled)PostMessageW(tap->window,VerifyLayers,0,0);else PostMessageW(tap->window,CancelSession,0,0);});
    }
    void Hook(Slot& slot){
        auto guard=std::weak_ptr<Lifetime>(life);auto generation=life->generation;auto handle=slot.handle;auto slotGeneration=slot.generation;
        auto theme=[guard,generation,handle,slotGeneration]{auto token=guard.lock();if(!token||!token->owner||token->generation!=generation)return;auto tap=token->owner;if(tap->mutating||std::none_of(tap->slots.begin(),tap->slots.end(),[&](auto const& slot){return slot->handle==handle&&slot->generation==slotGeneration;}))return;if(tap->desired&&!tap->cancelled)tap->QueueScan();else PostMessageW(tap->window,CancelSession,0,0);};
        auto property=[guard,generation,handle,slotGeneration]{auto token=guard.lock();if(!token||!token->owner||token->generation!=generation)return;auto tap=token->owner;if(tap->mutating)return;auto found=std::find_if(tap->slots.begin(),tap->slots.end(),[&](auto const& value){return value->handle==handle&&value->generation==slotGeneration;});if(found==tap->slots.end())return;auto raw=found->get();
            if(!tap->desired||tap->cancelled){PostMessageW(tap->window,CancelSession,0,0);return;}
            bool owned=raw->overlay?raw->decoration->Verified():raw->background->Verified();
            bool advancing=raw->overlay&&raw->decoration->ClockState()==Windows::UI::Xaml::Media::Animation::ClockState::Active;
            if(owned||advancing){PostMessageW(tap->window,VerifyLayers,0,0);return;}
            // Yield to an external layer instead of restarting an animation in
            // response to our own opacity ticks or fighting the system's VSM.
            tap->desired=false;tap->ClearUI(false);tap->Fail(L"external-background-layer-won",E_NOTIMPL);
        };
        slot.theme=slot.element.ActualThemeChanged([theme](auto const&,auto const&){theme();});
        slot.unloaded=slot.element.Unloaded([guard,generation,slotGeneration](auto const&,auto const&){auto token=guard.lock();if(token&&token->owner&&token->generation==generation)PostMessageW(token->owner->window,RetireRoot,static_cast<WPARAM>(slotGeneration),0);});
        slot.changed=slot.element.RegisterPropertyChangedCallback(slot.overlay?UIElement::OpacityProperty():Border::BackgroundProperty(),[property](auto const&,auto const&){property();});slot.hooked=true;
    }
    bool CloseSlots(){
        if(slots.empty())return true;
        RestoreResult restored;mutating=true;
        for(auto it=slots.begin();it!=slots.end();){auto& slot=**it;++restored.attempted;bool clear=false;
            try{clear=slot.overlay?slot.decoration->Stop():slot.background->Stop();if(clear){Unhook(slot);++restored.restored;}else ++restored.pending;}
            catch(...){clear=false;++restored.failed;++restored.pending;}
            if(clear){if(slot.overlay)overlayHandle=0;else mainHandle=0;it=slots.erase(it);}else ++it; // Pending ownership is never discarded.
        }mutating=false;
        Publish([&](State& s){s.restore=restored;s.slotReferenceCount=static_cast<std::uint32_t>(slots.size());s.applied=false;s.verifiedCount=0;s.effectiveBrushValues.clear();});return slots.empty();
    }
    void ClearUI(bool final){
                desired=false;CancelRender();bool clean=CloseSlots();if(!clean&&!cleanupFrameRetryUsed){cleanupFrameRetryUsed=true;OnceAfterFrame();}
        bool complete=clean&&!subscribed;Publish([&](State& s){s.phase=complete?(final?Phase::Stopping:Phase::Cleared):Phase::Restoring;s.reason=complete?L"owned-layers-released":L"owned-layer-or-subscription-restore-pending";s.applied=false;if(subscribed)++s.restore.pending;if(complete){s.hresult=S_OK;s.restore.pending=0;s.restore.failed=0;}});
        CompleteJob();if(clean&&!subscribed)SetEvent(cleanupDone.Get());
    }
    void BuildSlots(){
        std::vector<std::pair<InstanceHandle,bool>> selected;
        {std::lock_guard lock(treeLock);if(treeOverflow)throw hresult_error(E_BOUNDS,L"tree-limit");if(candidateRoots.size()>1)throw hresult_error(E_NOTIMPL,L"start-root-ambiguous");if(!treeRoot)throw hresult_error(E_NOTIMPL,L"start-root-unmatched");
            for(auto const& [handle,node]:nodes){
                if(node.type!=L"Windows.UI.Xaml.Controls.Border"||!UnderMain(handle))continue;
                bool main=node.name==L"AcrylicBorder",overlay=node.name==L"AcrylicOverlay";
                if(main||overlay)selected.emplace_back(handle,overlay);
            }
        }
        if(selected.size()!=SlotLimit||std::count_if(selected.begin(),selected.end(),[](auto const& x){return !x.second;})!=1)throw hresult_error(E_NOTIMPL,L"background-slots-unmatched-or-ambiguous");
        for(auto const& [handle,overlay]:selected){
            winrt::Windows::Foundation::IInspectable object{nullptr};check_hresult(diagnostics->GetIInspectableFromHandle(handle,reinterpret_cast<::IInspectable**>(put_abi(object))));
            auto element=object.try_as<Border>();if(!element||!element.Dispatcher().HasThreadAccess())throw hresult_error(RPC_E_WRONG_THREAD,L"background-dispatcher-unsupported");
            if(!element.IsLoaded())throw hresult_error(E_NOTIMPL,L"background-not-loaded");
            if(overlay&&element.Child())throw hresult_error(E_NOTIMPL,L"overlay-has-content");
            auto slot=std::make_unique<Slot>();slot->handle=handle;slot->generation=++slotSerial;slot->overlay=overlay;slot->element=element;
            if(overlay)slot->decoration=std::make_unique<OverlayCover>();else slot->background=std::make_unique<BackgroundCover>();if(overlay)overlayHandle=handle;else mainHandle=handle;slots.push_back(std::move(slot));
        }
    }
    void ApplyUI(){
        if(cancelled||!desired){CompleteJob();return;}
        if(GetCurrentThreadId()!=uiThread){Fail(L"wrong-ui-thread",RPC_E_WRONG_THREAD);CompleteJob();return;}
        if(!CloseSlots()){Fail(L"prior-owned-layer-restore-pending",E_PENDING);CompleteJob();return;}
        try{
            Observe(18);BuildSlots();if(!parent.Live()||!helper.Live()){Cancel();ClearUI(true);return;}mutating=true;
            for(auto& slot:slots){std::wstring reason;Hook(*slot);
#ifdef MAGIC_START_STYLE_OWNED_FIXTURE
++fixtureWriteAttempts;
#endif
bool accepted=slot->overlay?slot->decoration->Begin(slot->element,reason):slot->background->Begin(slot->element,opacity,reason,level);if(!accepted)throw hresult_error(E_NOTIMPL,reason);}
            mutating=false;Publish([&](State& s){s.phase=Phase::Applying;s.reason=L"awaiting-owned-layer-readback";s.rootGeneration=treeGeneration;s.matchedCount=static_cast<std::uint32_t>(slots.size());s.slotReferenceCount=s.matchedCount;});
            PostMessageW(window,VerifyLayers,0,0);
            OnceAfterFrame();
        }catch(hresult_error const& error){mutating=false;CloseSlots();Fail(error.message().empty()?L"background-unsupported":std::wstring(error.message()),error.code());CompleteJob();}
    }
    void VerifyUI(){
        if(!desired||cancelled){if(!slots.empty())ClearUI(cancelled);return;}
        std::vector<SlotState> values;unsigned verified=0;
        for(auto const& slot:slots){SlotState v;v.slot=slot->overlay?L"background-overlay":L"main-background";v.property=slot->overlay?L"Opacity":L"Background";v.valueSource=L"own-finite-animation/base-preserved";v.brushType=slot->overlay?L"decoration-element":L"Windows.UI.Xaml.Media.AcrylicBrush";
            v.owned=slot->overlay?slot->decoration->Active():slot->background->Active();v.verified=slot->overlay?slot->decoration->Verified():slot->background->Verified();if(v.verified)++verified;
            if(slot->overlay)v.effectiveOpacity=slot->element.Opacity();else if(auto current=slot->element.Background())v.effectiveOpacity=current.Opacity();values.push_back(std::move(v));}
        bool applied=!slots.empty()&&verified==slots.size();Publish([&](State& s){s.effectiveBrushValues=std::move(values);s.verifiedCount=verified;s.applied=applied;s.phase=applied?Phase::Applied:Phase::Applying;s.reason=applied?L"background-and-decoration-verified":L"awaiting-owned-layer-readback";if(applied){s.appliedRevision=s.desiredRevision;s.hresult=S_OK;}});if(applied){Observe(19);CompleteJob();}
    }
    void CommandUI(){
        {std::lock_guard lock(jobLock);waiting=std::move(queued);}if(!waiting)return;auto request=waiting->request;
        if(request.op==Operation::Apply&&(!parent.Live()||!helper.Live())){Cancel();ClearUI(true);return;}
        if(cancelled&&request.op==Operation::Apply){Fail(L"cancelled-before-write",HRESULT_FROM_WIN32(ERROR_CANCELLED));CompleteJob();return;}
        auto previous=Copy();if(request.op!=Operation::Query){
            if(request.desiredRevision<previous.desiredRevision||(request.desiredRevision==previous.desiredRevision&&request.op==Operation::Apply&&(level!=request.level||opacity!=request.backgroundOpacity))){Fail(L"stale-or-conflicting-revision",E_INVALIDARG);CompleteJob();return;}
            Publish([&](State& s){s.desiredRevision=request.desiredRevision;});
        }
        if(request.op==Operation::Query){VerifyUI();CompleteJob();}
        else if(request.op==Operation::Apply){cleanupFrameRetryUsed=false;desired=true;level=request.level;opacity=request.backgroundOpacity;ResetEvent(cleanupDone.Get());ApplyUI();}
        else {cleanupFrameRetryUsed=false;ClearUI(request.op==Operation::Stop);}
    }
    State Dispatch(Request const& request){
        auto job=std::make_shared<Job>();job->request=request;
        {std::lock_guard lock(jobLock);if(queued)throw hresult_error(HRESULT_FROM_WIN32(ERROR_BUSY));queued=job;}
        if(!PostMessageW(window,RunJob,0,0))throw_last_error();
#ifdef MAGIC_START_STYLE_OWNED_FIXTURE
        if(request.op==Operation::Apply)FixturePauseDispatch();
#endif
        std::array<HANDLE,3> handles{job->done.Get(),parent.handle.Get(),helper.handle.Get()};auto result=WaitForMultipleObjects(static_cast<DWORD>(handles.size()),handles.data(),FALSE,10000);
        if(result!=WAIT_OBJECT_0){Cancel();PostMessageW(window,CancelSession,0,0);throw hresult_error(HRESULT_FROM_WIN32(result==WAIT_TIMEOUT?ERROR_TIMEOUT:ERROR_OPERATION_ABORTED));}return Copy();
    }
    void Subscribe(){
        if(subscribed)return;{std::lock_guard lock(treeLock);nodes.clear();candidateRoots.clear();treeRoot=0;treeOverflow=false;}
        ready=false;subscribed=true;Publish([](State& s){s.treeSubscribed=true;});Observe(17);auto hr=service->AdviseVisualTreeChange(this);
        if(FAILED(hr)){subscribed=false;Publish([](State& s){s.treeSubscribed=false;});throw_hresult(hr);}ready=true;
    }
    void SendSnapshot(State const& value,wchar_t const* kind,Request const& request){
#ifdef MAGIC_START_STYLE_OWNED_FIXTURE
        std::unique_lock gate(fixtureSendLock);auto publication=fixtureTaken.load();
#endif
        SendFrame(control.Get(),Serialize(EncodeState(value,kind,request)),{parent.handle.Get(),helper.handle.Get()});
#ifdef MAGIC_START_STYLE_OWNED_FIXTURE
        fixtureSentPublication=std::max(fixtureSentPublication.load(),publication);
        {std::lock_guard stateGuard(stateLock);if(fixtureSentPublication>=fixturePublications&&fixtureDrained)SetEvent(fixtureDrained.Get());}
#endif
    }
    bool Unsubscribe(){
        if(!subscribed)return true;auto hr=service->UnadviseVisualTreeChange(this);
        if(FAILED(hr)){Publish([&](State& s){s.treeSubscribed=true;s.hresult=hr;s.restore.pending=std::max(1u,s.restore.pending);s.phase=Phase::Restoring;s.reason=L"tree-unadvise-failed";});return false;}
        subscribed=false;ready=false;Publish([](State& s){s.treeSubscribed=false;});return true;
    }
    void Worker(){
                Observe(12);
#ifdef MAGIC_START_STYLE_OWNED_FIXTURE
fixtureWorker=GetCurrentThreadId();
#endif
        auto apartment=CoInitializeEx(nullptr,COINIT_MULTITHREADED);FILETIME threadBirth{},threadExit{},threadKernel{},threadUser{};GetThreadTimes(GetCurrentThread(),&threadBirth,&threadExit,&threadKernel,&threadUser);
        Publish([&](State& s){s.workerThreadId=GetCurrentThreadId();s.workerCreated=static_cast<std::uint64_t>(threadBirth.dwHighDateTime)<<32|threadBirth.dwLowDateTime;});
        try{
            Observe(13);{std::lock_guard lock(controlLock);control.Reset(CreateFileW(pipeName.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_FLAG_OVERLAPPED|SECURITY_SQOS_PRESENT|SECURITY_IDENTIFICATION,nullptr));if(!control)throw_last_error();}
            Observe(14);ULONG peer=0;if(!GetNamedPipeServerProcessId(control.Get(),&peer)||peer!=helper.identity.process.pid||!helper.Live()||!parent.Live())throw hresult_access_denied();
            auto mutexName=L"Local\\Magic.WindowsStartStyle.Target."+std::to_wstring(GetCurrentProcessId())+L"."+std::to_wstring(self.identity.process.created);
            auto sddl=L"D:P(A;;GA;;;"+self.userSid+L")S:(ML;;NW;;;ME)";PSECURITY_DESCRIPTOR descriptor=nullptr;check_bool(ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(),SDDL_REVISION_1,&descriptor,nullptr));
            SECURITY_ATTRIBUTES attributes{sizeof(attributes),descriptor,FALSE};targetLease.Reset(CreateMutexW(&attributes,FALSE,mutexName.c_str()));LocalFree(descriptor);if(!targetLease)throw_last_error();
            auto lease=WaitForSingleObject(targetLease.Get(),0);if(lease!=WAIT_OBJECT_0&&lease!=WAIT_ABANDONED)throw hresult_error(HRESULT_FROM_WIN32(ERROR_BUSY),L"target-style-session-busy");leaseOwned=true;
            Observe(15);FrameReader reader(control.Get());reader.Advance();std::uint64_t sequence=0;
            while(!cancelled){
                if(reader.Ready()){
                    Observe(16);auto json=Parse(reader.Take());reader.Advance();auto request=DecodeRequest(json,nonce,sessionEpoch,sequence);sequence=request.seq;last=request;
                    if(request.target.pid&&request.target!=self.identity.process)throw hresult_access_denied();
                    if(request.op==Operation::Apply)Subscribe();else if(request.op!=Operation::Query)Unsubscribe();
                    Dispatch(request);auto value=TakeSnapshotAndReset();
#ifdef MAGIC_START_STYLE_OWNED_FIXTURE
ResetEvent(fixtureReplyDone.Get());FixturePauseReply(parent,helper,value);
#endif
SendSnapshot(value,L"reply",request);
#ifdef MAGIC_START_STYLE_OWNED_FIXTURE
fixtureReplyCompleted=request.seq;SetEvent(fixtureReplyDone.Get());
#endif
                    if(request.op==Operation::Stop&&value.restore.pending==0&&!value.treeSubscribed)break;continue;
                }
                HANDLE waits[]{reader.Event(),changed.Get(),parent.handle.Get(),helper.handle.Get()};auto wait=WaitForMultipleObjects(4,waits,FALSE,INFINITE);
                if(wait==WAIT_OBJECT_0)reader.Advance();else if(wait==WAIT_OBJECT_0+1){auto value=TakeSnapshotAndReset();if(last.seq)SendSnapshot(value,L"state",last);}else break;
            }
        }catch(hresult_error const& error){
#ifdef MAGIC_START_STYLE_OWNED_FIXTURE
fixtureResult=error.code();
#endif
Publish([&](State& s){s.hresult=error.code();s.reason=L"control-channel-ended";s.applied=false;});}
         catch(...){Fail(L"invalid-control-frame",E_INVALIDARG);}
        Cancel();Unsubscribe();ResetEvent(cleanupDone.Get());PostMessageW(window,CancelSession,0,0);
        // Cleanup is deliberately independent of cancelled apply epochs. A hung
        // UI retains this one blocked worker and its owned layers until released.
        WaitForSingleObject(cleanupDone.Get(),INFINITE);
        PostMessageW(window,FinishSession,0,0);WaitForSingleObject(finishDone.Get(),INFINITE);
        if(control&&last.seq&&parent.Live()&&helper.Live()){
            try{auto value=TakeSnapshotAndReset();SendSnapshot(value,L"state",last);}catch(...){}
        }
        if(leaseOwned){ReleaseMutex(targetLease.Get());leaseOwned=false;}targetLease.Reset();{std::lock_guard lock(controlLock);control.Reset();}Publish([](State& s){s.workerCount=0;});running=false;
        if(SUCCEEDED(apartment))CoUninitialize();
    }
    void FinishUI(){
        if(!CloseSlots())return;CancelRender();life->owner=nullptr;diagnostics=nullptr;service=nullptr;
        if(window){auto h=window.exchange(nullptr);DestroyWindow(h);UnregisterClassW(className.c_str(),module);Publish([](State& s){s.messageWindowCount=0;s.phase=Phase::Stopped;s.hresult=S_OK;s.restore.pending=0;s.restore.failed=0;s.reason=L"ui-restored-control-worker-exiting";});SetEvent(finishDone.Get());Release();}
    }
};
struct Factory final:IClassFactory {
    std::atomic<ULONG> refs{1};
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid,void** out)override{if(!out)return E_POINTER;*out=nullptr;if(iid!=__uuidof(IUnknown)&&iid!=__uuidof(IClassFactory))return E_NOINTERFACE;*out=this;AddRef();return S_OK;}
    ULONG STDMETHODCALLTYPE AddRef()override{return ++refs;}ULONG STDMETHODCALLTYPE Release()override{auto n=--refs;if(!n)delete this;return n;}
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* outer,REFIID iid,void** out)noexcept override{Observe(102);if(!out)return E_POINTER;*out=nullptr;if(outer)return CLASS_E_NOAGGREGATION;try{auto tap=new(std::nothrow)Tap;if(!tap)return E_OUTOFMEMORY;auto hr=tap->QueryInterface(iid,out);tap->Release();return hr;}catch(std::bad_alloc const&){return E_OUTOFMEMORY;}catch(...){return E_FAIL;}}
    HRESULT STDMETHODCALLTYPE LockServer(BOOL)override{return S_OK;}
};
}
extern "C" __declspec(dllexport) const BuildProfile MagicWindowsStartStyleBuildProfile=Profile("tap");
extern "C" __declspec(dllexport) const wchar_t MagicWindowsStartStyleSourceCommit[]=MAGIC_START_STYLE_SOURCE_COMMIT;
STDAPI DllGetClassObject(REFCLSID clsid,REFIID iid,void** out){Observe(101);if(!out)return E_POINTER;*out=nullptr;if(clsid!=TapClsid)return CLASS_E_CLASSNOTAVAILABLE;try{auto factory=new(std::nothrow)Factory;if(!factory)return E_OUTOFMEMORY;auto hr=factory->QueryInterface(iid,out);factory->Release();return hr;}catch(std::bad_alloc const&){return E_OUTOFMEMORY;}catch(...){return E_FAIL;}}
STDAPI DllCanUnloadNow(){return S_FALSE;}
#ifdef MAGIC_START_STYLE_OWNED_FIXTURE
extern "C" __declspec(dllexport) HRESULT WINAPI MagicWindowsStartStyleReadOwnedSnapshot(OwnedSnapshot* output)noexcept{if(!output||output->size!=sizeof(*output))return E_INVALIDARG;OwnedSnapshot value;value.workers=fixtureWorkers;value.windows=fixtureWindows;value.slots=fixtureSlots;value.subscribed=fixtureSubscribed;value.pending=fixturePending;value.cancelled=fixtureCancelled;value.sendCaptured=fixtureSendCaptured;value.dispatchCaptured=fixtureDispatchCaptured;value.writeAttempts=fixtureWriteAttempts;value.applied=fixtureApplied;value.rootGeneration=fixtureRootGeneration;value.capturedRootGeneration=fixtureCapturedRootGeneration;value.replyCompletedSeq=fixtureReplyCompleted;value.sentPublication=fixtureSentPublication;value.samplePublication=fixtureSamplePublication;value.sampledHandles=fixtureSampledHandles;value.publications=fixturePublications;value.takenPublication=fixtureTaken;value.stage=fixtureStage;value.setSites=fixtureSites;value.uiThread=fixtureUi;value.workerThread=fixtureWorker;value.hresult=fixtureResult;value.setSiteResult=fixtureSiteResult;value.initLength=fixtureInitLength;value.initQuotes=fixtureInitQuotes;value.initNulls=fixtureInitNulls;for(unsigned n=0;n<32;++n)value.initHead[n]=fixtureInitHead[n];for(unsigned n=0;n<16;++n)value.initTail[n]=fixtureInitTail[n];*output=value;return S_OK;}
#endif
#ifdef MAGIC_START_STYLE_OWNED_FIXTURE
extern "C" __declspec(dllexport) HRESULT WINAPI MagicWindowsStartStyleOwnedAction(DWORD action)noexcept{
    try{
        if(action==1||action==7){std::lock_guard lock(fixtureGateLock);if(fixtureHoldNext||fixtureSendCaptured||fixtureHoldDispatch||fixtureDispatchCaptured)return HRESULT_FROM_WIN32(ERROR_BUSY);if(!fixtureRelease)fixtureRelease.Reset(CreateEventW(nullptr,TRUE,FALSE,nullptr));if(!fixtureCaptured)fixtureCaptured.Reset(CreateEventW(nullptr,TRUE,FALSE,nullptr));if(!fixtureRelease||!fixtureCaptured)return HRESULT_FROM_WIN32(GetLastError());ResetEvent(fixtureRelease.Get());ResetEvent(fixtureCaptured.Get());if(action==7)fixtureHoldDispatch=true;else fixtureHoldNext=true;return S_OK;}
        if(action==2){std::lock_guard lock(fixtureGateLock);return fixtureRelease&&SetEvent(fixtureRelease.Get())?S_OK:E_FAIL;}
        if(action==6){HANDLE event=nullptr;{std::lock_guard lock(fixtureGateLock);event=fixtureDrained.Get();}if(!event)return E_HANDLE;auto deadline=GetTickCount64()+5000;for(;;){auto now=GetTickCount64();if(now>=deadline)return HRESULT_FROM_WIN32(ERROR_TIMEOUT);if(WaitForSingleObject(event,static_cast<DWORD>(deadline-now))!=WAIT_OBJECT_0)return HRESULT_FROM_WIN32(ERROR_TIMEOUT);std::lock_guard send(fixtureSendLock);if(fixtureSentPublication<fixturePublications)continue;DWORD handles=0;if(!GetProcessHandleCount(GetCurrentProcess(),&handles))return HRESULT_FROM_WIN32(GetLastError());fixtureSampledHandles=handles;fixtureSamplePublication=fixturePublications.load();return S_OK;}}
        if(action==3||action==5||action==8){HANDLE event=nullptr;{std::lock_guard lock(fixtureGateLock);event=action==3||action==8?fixtureCaptured.Get():fixtureCancel.Get();}if(!event)return E_HANDLE;return WaitForSingleObject(event,5000)==WAIT_OBJECT_0?S_OK:HRESULT_FROM_WIN32(ERROR_TIMEOUT);}
        if(action==4){std::lock_guard lock(fixtureGateLock);if(fixtureHoldNext||fixtureSendCaptured||fixtureHoldDispatch||fixtureDispatchCaptured||fixtureWorkers)return HRESULT_FROM_WIN32(ERROR_BUSY);fixtureRelease.Reset();fixtureCaptured.Reset();fixtureCancel.Reset();fixtureReplyDone.Reset();fixtureDrained.Reset();return S_OK;}
        return E_INVALIDARG;
    }catch(std::bad_alloc const&){return E_OUTOFMEMORY;}catch(...){return E_FAIL;}
}
#endif
BOOL WINAPI DllMain(HINSTANCE h,DWORD reason,void*){if(reason==DLL_PROCESS_ATTACH){module=h;Observe(100);DisableThreadLibraryCalls(h);}return TRUE;}