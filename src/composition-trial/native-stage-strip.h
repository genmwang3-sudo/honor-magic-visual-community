#pragma once

// The strip is a window picker for the current display. The shell already
// publishes task windows and coalesces their WinEvents on its UI thread.
struct NativeStageStrip {
    using Identity=NativeWindowMotion::WindowIdentity;
    using Anchor=NativeWindowMotion::DockPoint;
    struct Entry { Identity id; std::wstring title,executable,windowId; };
    struct Card { HWND source; RECT box; };
    struct Arranged {
        Identity id;
        WINDOWPLACEMENT before;
        ULONGLONG transitionDeadline=0;
        void ReleaseTransition(){
            if(!std::exchange(transitionDeadline,0)||!id.Live())return;
            BOOL enable=FALSE;
            DwmSetWindowAttribute(id.hwnd,DWMWA_TRANSITIONS_FORCEDISABLED,&enable,sizeof(enable));
        }
    };
    struct IconRequest {
        Identity id;
        std::wstring executable;
        HICON icon=nullptr;
    };
    struct IconBatch {
        Identity receiver;
        int dpi=96;
        std::atomic_bool cancelled=false,ready=false;
        std::vector<IconRequest> requests;
        ~IconBatch(){for(auto const &request:requests)if(request.icon)DestroyIcon(request.icon);}
    };

    explicit NativeStageStrip(App &owner):app(owner){}
    ~NativeStageStrip(){Disable();}
    App &app;
    std::function<LONG(HMONITOR,RECT const &)> barBottom;
    std::function<float(HMONITOR)> monitorScale;
    std::function<bool(HWND,Anchor,std::function<void()> const &)> restoreMotion;

    HWND rail=nullptr,edge=nullptr,active=nullptr,recent=nullptr,hover=nullptr,pressed=nullptr;
    HMONITOR display=nullptr,chosenDisplay=nullptr;
    DWORD catalogHostPid=0;
    RECT screen{},lane{};
    float scale=1;
    int page=0,lastPage=0,pendingPage=0,wheelRemainder=0;
    bool locked=false,peek=false,autoHide=false,shown=false,pointerWatch=false,pageQueued=false,chromeDirty=false;
    ULONGLONG leftAt=0,selectionDeadline=0;
    bool activationPending=false;
    bool retracting=false,scrollBuilding=false;
    NativeSharedPreview::PreviewGraphics* previewGraphics=nullptr;
    NativeSharedPreview::ThumbnailLayer thumbnails;
    NativeSharedPreview::CardVisualLayer cardVisuals;
    struct ScrollScene {NativeSharedPreview::ThumbnailLayer thumbnails;NativeSharedPreview::CardVisualLayer cards;};
    std::unique_ptr<ScrollScene> scrollPrevious;
    NativeSharedPreview::AnimationCompletion scrollMotion;
    NativeSharedPreview::AnimationCompletion railMotion;
    Windows::UI::Composition::Desktop::DesktopWindowTarget railCompositionTarget{nullptr};
    ContainerVisual railScene{nullptr},railRoot{nullptr};
    int iconDeviceGeneration=-1;
    std::vector<Entry> entries;
    std::vector<Card> cards;
    std::map<HWND,Arranged> arranged;
    std::map<HWND,com_ptr<ID2D1Bitmap1>> iconBitmaps;
    std::map<HWND,std::pair<Identity,HICON>> icons;
    std::shared_ptr<IconBatch> iconBatch;
    inline static std::atomic_uint iconBatchesRunning{0};
    std::shared_ptr<Identity> selection;
    static constexpr UINT_PTR PeekTimer=1,TransitionTimer=2,SelectionTimer=3,RailTimer=4,ScrollTimer=5;
    static constexpr int PeekExitDelay=140;
    static constexpr UINT PageMessage=WM_APP+161, IconsReadyMessage=WM_APP+162, RailMotionDoneMessage=WM_APP+163,ScrollDoneMessage=WM_APP+164;
    static constexpr int RailMotionMs=220;

    static bool SameIdentity(Identity const &a,Identity const &b){
        return a.hwnd==b.hwnd&&a.pid==b.pid&&a.thread==b.thread;
    }
    Entry const *Find(HWND window)const{
        auto it=std::find_if(entries.begin(),entries.end(),[=](auto const &row){return row.id.hwnd==window;});
        return it==entries.end()||!it->id.Live()?nullptr:&*it;
    }
    static bool OverlapsTop(RECT const &window,RECT const &display,LONG lowerEdge,bool maximized){
        return maximized||(window.left<display.right&&window.right>display.left&&window.top<lowerEdge&&window.bottom>display.top);
    }
    void UpdateCatalog(JsonArray const &windows,DWORD hostPid){
        catalogHostPid=hostPid;
        std::vector<Entry> next;
        next.reserve(windows.Size());
        for(auto const &value:windows){
            if(value.ValueType()!=JsonValueType::Object)continue;
            auto row=value.GetObject();
            auto window=reinterpret_cast<HWND>(static_cast<INT_PTR>(Num(row,L"hwnd")));
            if(!window||!NativeWindowMotion::TopLevelCandidate(window,true)||!IsWindowVisible(window))continue;
            auto id=Identity::Read(window);
            if(!id.Live()||id.pid==hostPid||id.pid!=static_cast<DWORD>(Num(row,L"pid")))continue;
            auto title=Str(row,L"title");
            if(title.empty())title=L"应用窗口";
            next.push_back({id,title.substr(0,260),Str(row,L"executable"),Str(row,L"nativeWindowId")});
        }
        auto stillSame=[&](HWND window){
            auto old=Find(window);
            return old&&std::any_of(next.begin(),next.end(),[&](auto const &row){return SameIdentity(row.id,old->id)&&row.windowId==old->windowId;});
        };
        if(!stillSame(hover))hover=nullptr;
        if(!stillSame(pressed))pressed=nullptr;
        if(selection&&!stillSame(selection->hwnd))ClearSelection();
        if(!RailHiding())for(auto it=cardVisuals.items.begin();it!=cardVisuals.items.end();){auto key=(it++)->first;if(!stillSame(key)){if(auto thumbnail=thumbnails.items.find(key);thumbnail!=thumbnails.items.end()){thumbnail->second.Clear();thumbnails.items.erase(thumbnail);}cardVisuals.Erase(key);}}
        if(!stillSame(active))active=nullptr;
        if(!stillSame(recent))recent=nullptr;
        std::erase_if(arranged,[](auto const &v){return !v.second.id.Live();});
        for(auto it=icons.begin();it!=icons.end();){
            if(stillSame(it->first)){++it;continue;}
            if(it->second.second)DestroyIcon(it->second.second);
            iconBitmaps.erase(it->first);
            it=icons.erase(it);
        }
        if(!RailHiding())std::erase_if(thumbnails.items,[&](auto const &entry){return !stillSame(entry.first);});
        chromeDirty|=entries.size()!=next.size()||!std::equal(entries.begin(),entries.end(),next.begin(),
            [](auto const &a,auto const &b){return SameIdentity(a.id,b.id)&&a.title==b.title&&a.executable==b.executable&&a.windowId==b.windowId;});
        if(chromeDirty&&scrollPrevious){ResetWheel();FinishScroll();}
        entries=std::move(next);
    }
    HWND ActualForeground()const{
        auto foreground=GetForegroundWindow();
        if(auto root=GetAncestor(foreground,GA_ROOTOWNER))foreground=root;
        return foreground&&!IsIconic(foreground)&&Find(foreground)?foreground:nullptr;
    }
    void Refresh(){
        if(locked||app.stopping)return;
        CommitIcons();
        Reconcile(ActualForeground());
        QueueIcons();
    }
    void Reconcile(HWND foreground){
        auto onDisplay=[this](HWND window){
            return window&&(!chosenDisplay||MonitorFromWindow(window,MONITOR_DEFAULTTONULL)==chosenDisplay);
        };
        HWND nowActive=onDisplay(foreground)?foreground:nullptr;
        if(!nowActive&&onDisplay(active)&&!IsIconic(active)&&Find(active))nowActive=active;
        bool changed=nowActive!=active;
        if(changed){
            if(active&&Find(active))recent=active;
            active=nowActive;
            page=0;
            ResetWheel();
            if(active)ClearSelection();
        }
        auto preferred=chosenDisplay?chosenDisplay:active?MonitorFromWindow(active,MONITOR_DEFAULTTONULL):display;
        if(!preferred||!SetDisplay(preferred)){
            POINT origin{};
            if(chosenDisplay||!SetDisplay(MonitorFromPoint(origin,MONITOR_DEFAULTTOPRIMARY))){Hide();return;}
        }
        Layout();
        // Act only on a verified foreground handoff. Applications on other
        // displays and windows excluded from the task catalog are untouched.
        if(active&&active==foreground)Arrange();
    }
    void SelectDisplay(HMONITOR target){
        if(chosenDisplay==target)return;
        ClearSelection();
        RestoreArranged();
        Hide();
        active=recent=nullptr;
        chosenDisplay=target;
    }
    bool SetDisplay(HMONITOR target){
        MONITORINFO info{sizeof(info)};
        if(!target||!GetMonitorInfoW(target,&info))return false;
        if(display!=target){
            HideRail();
            display=target;
            page=0;
            ResetWheel();
            peek=false;
            hover=pressed=nullptr;
        }
        screen=info.rcMonitor;
        auto dpi=active?GetDpiForWindow(active):GetDpiForSystem();
        float deviceScale=monitorScale?monitorScale(display):0;
        if(deviceScale<=0)deviceScale=dpi?static_cast<float>(dpi)/96.f:1;
        scale=std::clamp(deviceScale,.5f,8.f);
        return true;
    }
    void Arrange(){
        for(auto const &row:entries){
            auto window=row.id.hwnd;
            if(window==active||(selection&&selection->hwnd==window)||!row.id.Live()||!IsWindowVisible(window))continue;
            if(MonitorFromWindow(window,MONITOR_DEFAULTTONULL)!=display||IsIconic(window)||arranged.contains(window))continue;
            auto popup=GetLastActivePopup(window);
            if(popup!=window&&IsWindowVisible(popup))continue;
            WINDOWPLACEMENT before{sizeof(before)};
            if(!GetWindowPlacement(window,&before))continue;
            Arranged record{row.id,before};
            // Uncaptured Stage moves must not animate toward the ordinary Dock.
            BOOL disable=TRUE;
            if(rail&&SetTimer(rail,TransitionTimer,50,nullptr)&&
               SUCCEEDED(DwmSetWindowAttribute(window,DWMWA_TRANSITIONS_FORCEDISABLED,&disable,sizeof(disable))))
                record.transitionDeadline=GetTickCount64()+240;
            if(ShowWindowAsync(window,SW_SHOWMINNOACTIVE))arranged.emplace(window,record);
            else record.ReleaseTransition();
        }
        if(auto selected=arranged.find(active);selected!=arranged.end()){
            selected->second.ReleaseTransition();
            arranged.erase(selected);
        }
    }
    void RestoreArranged(){
        // Only restore windows this instance moved out of the way. Preserve
        // the saved normal rectangle and whether each window was maximized.
        for(auto &[window,record]:arranged){
            bool minimizePending=record.transitionDeadline!=0;
            record.ReleaseTransition();
            if(!record.id.Live()||(!IsIconic(window)&&!minimizePending))continue;
            auto placement=record.before;
            placement.flags|=WPF_ASYNCWINDOWPLACEMENT;
            if(placement.showCmd!=SW_SHOWMAXIMIZED)placement.showCmd=SW_SHOWNOACTIVATE;
            SetWindowPlacement(window,&placement);
        }
        arranged.clear();
    }
    void Disable(){
        ClearSelection();
        RestoreArranged();
        Hide();
        if(edge){DestroyWindow(edge);edge=nullptr;}
        if(rail){
            ClearRailTree();
            WTSUnRegisterSessionNotification(rail);
            RemovePropW(rail,NativeSharedPreview::CaptureOverlayProperty);
            DestroyWindow(rail);
            rail=nullptr;
        }
        entries.clear();
        active=recent=nullptr;
        display=chosenDisplay=nullptr;
    }
    void Hide(){
        peek=autoHide=false;
        leftAt=0;
        ResetWheel();
        WatchPointer(false);
        if(rail)KillTimer(rail,TransitionTimer);
        for(auto &[_,record]:arranged)record.ReleaseTransition();
        SetEdge(false);
        HideRail();
        if(iconBatch)iconBatch->cancelled=true;
        iconBatch.reset();
        for(auto const &[_,icon]:icons)if(icon.second)DestroyIcon(icon.second);
        icons.clear();
        cards.clear();
        iconBitmaps.clear();
    }
    void HideRail(){
        FinishScroll();
        StopRailMotion();
        if(rail&&shown)ShowWindow(rail,SW_HIDE);
        shown=false;
        hover=pressed=nullptr;
        thumbnails.Clear();
        cardVisuals.Clear();
    }
    int Px(float value)const{return std::max(1,static_cast<int>(std::lround(value*scale)));}
    void EnsureWindows(){
        if(rail&&edge)return;
        WNDCLASSW cls{};
        cls.lpfnWndProc=Proc;cls.hInstance=GetModuleHandleW(nullptr);cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
        cls.lpszClassName=L"MagicNativeStageStrip";RegisterClassW(&cls);
        DWORD ex=WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_TOPMOST;
        if(!rail){
            rail=CreateWindowExW(ex|WS_EX_NOREDIRECTIONBITMAP,cls.lpszClassName,L"台前调度",WS_POPUP,
                0,0,0,0,nullptr,nullptr,cls.hInstance,this);
            if(rail){
                SetPropW(rail,NativeSharedPreview::CaptureOverlayProperty,reinterpret_cast<HANDLE>(1));
                WTSRegisterSessionNotification(rail,NOTIFY_FOR_THIS_SESSION);
                BOOL disable=TRUE;
                DwmSetWindowAttribute(rail,DWMWA_TRANSITIONS_FORCEDISABLED,&disable,sizeof(disable));
            }
        }
        if(!edge){
            edge=CreateWindowExW(ex|WS_EX_LAYERED,cls.lpszClassName,L"",WS_POPUP,0,0,0,0,nullptr,nullptr,cls.hInstance,this);
            if(edge)SetLayeredWindowAttributes(edge,0,1,LWA_ALPHA);
        }
    }
    static std::vector<LONG> Widths(std::vector<float> const &ratios,LONG height,LONG available){
        float total=0;
        for(auto ratio:ratios)total+=ratio;
        float effective=std::min(static_cast<float>(height),available/std::max(.01f,total));
        std::vector<LONG> result;
        for(float ratio:ratios)result.push_back(std::max(1L,static_cast<LONG>(std::floor(effective*ratio))));
        return result;
    }
    void Layout(){
        if(!NativeMotion(app.model)||NativeLowPower(app.model)){FinishScroll();SyncCardPose();}
        std::vector<HWND> order;
        for(auto const &row:entries){
            auto window=row.id.hwnd;
            if(window!=active&&row.id.Live()&&IsWindowVisible(window)&&MonitorFromWindow(window,MONITOR_DEFAULTTONULL)==display)
                order.push_back(window);
        }
        if(order.empty()){
            Hide();
            return;
        }
        auto last=std::find(order.begin(),order.end(),recent);
        if(last!=order.end())std::rotate(order.begin(),last,last+1);
        EnsureWindows();
        if(!rail||!edge)return;
        const LONG width=screen.right-screen.left;
        const LONG gap=Px(16),side=Px(20),height=Px(106),label=Px(NativePreviewMotion::TitleHeight),padding=Px(5);
        const LONG rasterWidth=static_cast<LONG>(NativePreviewMotion::SurfaceBudget/4/(height+label+2*padding));
        const LONG available=std::clamp(width-2*side,1L,std::max(1L,rasterWidth));
        int count=std::min(static_cast<int>(order.size()),std::clamp(static_cast<int>(available/(Px(116)+gap)),1,12));
        lastPage=static_cast<int>(order.size())-count;
        page=std::clamp(page,0,lastPage);
        std::vector<float> ratios;
        for(int i=0;i<count;i++){
            auto bounds=NativeWindowMotion::ObserveWindowBounds(order[page+i]);
            float ratio=bounds?static_cast<float>(bounds->visible.right-bounds->visible.left)
                /static_cast<float>(bounds->visible.bottom-bounds->visible.top):1.6f;
            ratios.push_back(std::clamp(ratio,.45f,2.4f));
        }
        auto widths=Widths(ratios,height,std::max(1L,available-(count-1)*gap));
        LONG span=(count-1)*gap;
        for(auto w:widths)span+=w;
        LONG x=(width-span)/2;
        LONG top=screen.top+Px(44);
        if(barBottom)top=std::max(top,barBottom(display,screen)+Px(10));
        RECT nextLane{screen.left,top,screen.right,top+height+label+2*padding};
        std::vector<Card> next;
        for(int i=0;i<count;i++){
            LONG cardHeight=std::clamp(static_cast<LONG>(std::lround(widths[i]/ratios[i])),1L,height);
            LONG y=padding+(height-cardHeight)/2;
            next.push_back({order[page+i],{x,y,x+widths[i],y+cardHeight+label}});
            x+=widths[i]+gap;
        }
        const bool geometryChanged=!EqualRect(&lane,&nextLane)||cards.size()!=next.size()||
            !std::equal(cards.begin(),cards.end(),next.begin(),[](auto const &a,auto const &b){
                return a.source==b.source&&EqualRect(&a.box,&b.box);
            });
        if(geometryChanged){
            if(!scrollBuilding)FinishScroll();
            lane=nextLane;
            cards=std::move(next);
            hover=pressed=nullptr;
        }

        RECT front{};
        autoHide=ForegroundCoversDisplay()||(active&&NativeWindowMotion::MotionRect(active,front)&&
            OverlapsTop(front,screen,lane.bottom,IsZoomed(active)!=FALSE));
        if(!autoHide){peek=false;leftAt=0;}
        SetEdge(autoHide);
        WatchPointer(autoHide);
        if(!autoHide||peek){
            if(geometryChanged||!shown||chromeDirty||RailHiding())PresentRail(!shown);
        }else if(shown&&!RailHiding()){
            if(NativeMotion(app.model))SlideRail(true);
            else HideRail();
        }
        chromeDirty=false;
    }

    bool ForegroundCoversDisplay()const{
        auto window=GetForegroundWindow();
        DWORD pid=0;
        if(!window||window==GetShellWindow()||!IsWindowVisible(window)||IsIconic(window)||
           !GetWindowThreadProcessId(window,&pid)||pid==GetCurrentProcessId()||pid==catalogHostPid||
           MonitorFromWindow(window,MONITOR_DEFAULTTONULL)!=display)return false;
        wchar_t name[32]{};
        GetClassNameW(window,name,ARRAYSIZE(name));
        if(!wcscmp(name,L"Progman")||!wcscmp(name,L"WorkerW"))return false;
        RECT client{};
        if(!GetClientRect(window,&client))return false;
        MapWindowPoints(window,nullptr,reinterpret_cast<POINT*>(&client),2);
        return client.left<=screen.left+2&&client.top<=screen.top+2&&
            client.right>=screen.right-2&&client.bottom>=screen.bottom-2;
    }
    bool AtRevealEdge(POINT point)const{
        // Reveal uses the physical top pixel. DPI and the Bar's work-area
        // reservation affect layout and the hold corridor, never this edge.
        return PtInRect(&screen,point)&&point.y==screen.top;
    }
    void WatchPointer(bool enabled){
        if(!rail)return;
        if(enabled&&!pointerWatch)pointerWatch=SetTimer(rail,PeekTimer,55,nullptr)!=0;
        else if(!enabled&&pointerWatch){
            KillTimer(rail,PeekTimer);
            pointerWatch=false;
        }
    }
    void SetEdge(bool enabled){
        if(!edge)return;
        if(!enabled){if(IsWindowVisible(edge))ShowWindow(edge,SW_HIDE);return;}
        RECT rect{};
        GetWindowRect(edge,&rect);
        LONG height=1;
        if(!IsWindowVisible(edge)||rect.left!=screen.left||rect.right!=screen.right||rect.top!=screen.top||
            rect.bottom!=screen.top+height)
            SetWindowPos(edge,HWND_TOPMOST,screen.left,screen.top,screen.right-screen.left,height,SWP_NOACTIVATE|SWP_SHOWWINDOW);
    }
    void ClearRailTree(){
        FinishScroll();
        thumbnails.Clear();
        cardVisuals.Clear();
        if(railCompositionTarget)railCompositionTarget.Root(nullptr);
        railCompositionTarget=nullptr;
        railScene=nullptr;
        railRoot=nullptr;
        previewGraphics=nullptr;
    }
    Compositor const& RailCompositor()const{
        return previewGraphics?previewGraphics->compositor:app.graphics.compositor;
    }
    auto const& RailDrawingDevice()const{
        return previewGraphics?previewGraphics->drawing:app.graphics.composition;
    }
    void CreateRailTree(NativeSharedPreview::PreviewGraphics* backend){
        previewGraphics=backend;
        auto& compositor=RailCompositor();
        check_hresult(compositor.as<abiComposition::Desktop::ICompositorDesktopInterop>()->CreateDesktopWindowTarget(
            rail,FALSE,reinterpret_cast<abiComposition::Desktop::IDesktopWindowTarget**>(put_abi(railCompositionTarget))));
        railScene=compositor.CreateContainerVisual();
        railScene.Clip(compositor.CreateInsetClip());
        railRoot=compositor.CreateContainerVisual();
        railScene.Children().InsertAtTop(railRoot);
        railCompositionTarget.Root(railScene);
    }
    void EnsureRailTree(){
        auto& shared=app.graphics.previews;
        auto candidate=shared.Initialize(app.graphics.d2d.get())?&shared:nullptr;
        if(railRoot&&candidate==previewGraphics)return;
        ClearRailTree();
        try { CreateRailTree(candidate); }
        catch (...) {
            if(!candidate)throw;
            candidate->ready=false;
            ClearRailTree();
            CreateRailTree(nullptr);
        }
    }
    void StopRailMotion(){
        if(rail)KillTimer(rail,RailTimer);
        railMotion.Cancel();
        retracting=false;
    }
    bool RailHiding()const{return retracting;}
    LONG RailTop()const{return std::clamp(lane.top-screen.top,0L,static_cast<LONG>(Px(20)));}
    float3 RestOffset()const{return {0,float(RailTop()),0};}
    float3 RetractedOffset()const{return {0,float(RailTop()-Px(18)),0};}
    void SetRailRest(){
        for(auto property:{L"Scale",L"Offset",L"Opacity"})railRoot.StopAnimation(property);
        railRoot.Scale({1,1,1});
        railRoot.Offset(RestOffset());
        railRoot.Opacity(1);
    }
    void FinishRailMotion(){
        if(RailHiding()){HideRail();return;}
        StopRailMotion();
        if(railRoot)SetRailRest();
    }
    void SlideRail(bool hide){
        FinishScroll();
        StopRailMotion();
        retracting=hide;
        auto& compositor=RailCompositor();
        railMotion.Begin(compositor,rail,RailMotionDoneMessage);
        const auto ms=std::chrono::milliseconds(RailMotionMs);
        auto ease=compositor.CreateCubicBezierEasingFunction(
            hide?float2{.4f,0}:float2{.15f,.60f},hide?float2{.9f,.6f}:float2{.25f,1});
        auto shift=compositor.CreateVector3KeyFrameAnimation();
        shift.InsertExpressionKeyFrame(0,L"this.StartingValue");
        shift.InsertKeyFrame(1,hide?RetractedOffset():RestOffset(),ease);
        shift.Duration(ms);
        railRoot.StartAnimation(L"Offset",shift);
        auto shrink=compositor.CreateVector3KeyFrameAnimation();
        shrink.InsertExpressionKeyFrame(0,L"this.StartingValue");
        shrink.InsertKeyFrame(1,hide?float3{.96f,.96f,1}:float3{1,1,1},ease);
        shrink.Duration(ms);
        railRoot.StartAnimation(L"Scale",shrink);
        auto fade=compositor.CreateScalarKeyFrameAnimation();
        fade.InsertExpressionKeyFrame(0,L"this.StartingValue");
        fade.InsertKeyFrame(1,hide?0.f:1.f,ease);
        fade.Duration(ms);
        railRoot.StartAnimation(L"Opacity",fade);
        railMotion.End();
        SetTimer(rail,RailTimer,750,nullptr); // Lost-callback guard, never a frame loop.
    }
    void PresentRail(bool reveal){
        bool turning=RailHiding();
        EnsureRailTree();
        RECT bounds=lane,previous{};
        bounds.top-=RailTop();
        GetWindowRect(rail,&previous);
        auto size=float2{float(bounds.right-bounds.left),float(bounds.bottom-bounds.top)};
        if(!EqualRect(&bounds,&previous)&&!SetWindowPos(rail,nullptr,bounds.left,bounds.top,
            static_cast<int>(size.x),static_cast<int>(size.y),SWP_NOACTIVATE|SWP_NOZORDER))return;
        railScene.Size(size);
        railRoot.Size({size.x,float(lane.bottom-lane.top)});
        railRoot.CenterPoint({size.x/2,0,0});
        bool animate=NativeMotion(app.model);
        if(reveal){
            StopRailMotion();
            SetRailRest();
            if(animate){
                railRoot.Offset(RetractedOffset());
                railRoot.Scale({.96f,.96f,1});
                railRoot.Opacity(0);
            }
        }else if(!railMotion.batch)SetRailRest();
        PrepareCardVisuals();
        UpdateThumbnails();
        if(!NativeRenderScope::busy)ValidateRect(rail,nullptr);
        DrawChrome();
        if(reveal){
            if(animate)SlideRail(false);
            shown=SetWindowPos(rail,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_SHOWWINDOW)!=FALSE;
        }else if(turning)SlideRail(false);
        if(shown)QueueIcons();
        else HideRail();
    }
    void CheckTransitions(){
        auto now=GetTickCount64();
        bool pending=false;
        for(auto &[window,record]:arranged)if(record.transitionDeadline){
            if(IsIconic(window)||now>=record.transitionDeadline)record.ReleaseTransition();
            else pending=true;
        }
        if(!pending)KillTimer(rail,TransitionTimer);
    }
    void ResetWheel(){pageQueued=false;wheelRemainder=0;pendingPage=page;}
    void Wheel(int delta){
        if(!shown||RailHiding()||!lastPage||!delta)return;
        wheelRemainder+=delta;
        int steps=wheelRemainder/WHEEL_DELTA;
        wheelRemainder%=WHEEL_DELTA;
        if(!steps)return;
        int target=std::clamp((pageQueued?pendingPage:page)-steps,0,lastPage);
        if(!pageQueued&&target==page)return;
        pendingPage=target;
        if(!pageQueued){
            pageQueued=true;
            if(!PostMessageW(rail,PageMessage,0,0))CommitPage();
        }
    }
    void FinishScroll(){
        if(rail)KillTimer(rail,ScrollTimer);scrollMotion.Cancel();
        if(scrollPrevious){scrollPrevious->thumbnails.Clear();scrollPrevious->cards.Clear();scrollPrevious.reset();}
        if(cardVisuals.viewport){for(auto property:{L"Offset",L"Opacity"})cardVisuals.viewport.StopAnimation(property);cardVisuals.viewport.Offset({0,0,0});cardVisuals.viewport.Opacity(1);}
        if(pageQueued&&rail&&shown&&!RailHiding())PostMessageW(rail,PageMessage,0,0);
    }
    void CommitPage(){
        if(!pageQueued||!shown||RailHiding()||scrollPrevious)return;
        pageQueued=false;
        int target=std::clamp(pendingPage,0,lastPage);
        if(target==page)return;
        int direction=target>page?1:-1;
        FinishScroll();
        if(railMotion.batch)FinishRailMotion();
        bool animate=NativeMotion(app.model)&&!NativeLowPower(app.model)&&cardVisuals.viewport&&cardVisuals.bytes*2<=NativePreviewMotion::SurfaceBudget;
        if(animate){scrollPrevious=std::make_unique<ScrollScene>();scrollPrevious->cards=std::move(cardVisuals);cardVisuals={};scrollPrevious->thumbnails=std::move(thumbnails);thumbnails={};}
        page=target;
        scrollBuilding=true;
        try{Layout();}catch(...){scrollBuilding=false;FinishScroll();throw;}
        scrollBuilding=false;
        if(!scrollPrevious)return;
        if(!shown||!cardVisuals.viewport||cardVisuals.bytes+scrollPrevious->cards.bytes>NativePreviewMotion::SurfaceBudget){FinishScroll();return;}
        auto compositor=RailCompositor();scrollMotion.Begin(compositor,rail,ScrollDoneMessage);
        float shift=direction*std::min(float(Px(180)),float(lane.right-lane.left)*.28f);
        auto animateRow=[&](ContainerVisual const &visual,float from,float to,bool arriving){
            visual.Offset({from,0,0});visual.Opacity(arriving?0.f:1.f);
            auto move=compositor.CreateVector3KeyFrameAnimation();move.InsertKeyFrame(0,{from,0,0});move.InsertKeyFrame(1,{to,0,0},NativeGrabMotion::Ease(compositor));move.Duration(std::chrono::milliseconds(180));visual.StartAnimation(L"Offset",move);
            auto fade=compositor.CreateScalarKeyFrameAnimation();fade.InsertKeyFrame(0,arriving?0.f:1.f);fade.InsertKeyFrame(1,arriving?1.f:0.f);fade.Duration(std::chrono::milliseconds(180));visual.StartAnimation(L"Opacity",fade);
        };
        animateRow(scrollPrevious->cards.viewport,0,-shift,false);animateRow(cardVisuals.viewport,shift,0,true);
        scrollMotion.End();if(!SetTimer(rail,ScrollTimer,500,nullptr))FinishScroll();
    }
    void PrepareCardVisuals(){
        if(!railRoot)return;
        cardVisuals.Begin(RailCompositor(),railRoot,{0,0,lane.right-lane.left,lane.bottom-lane.top});
        std::vector<HWND> live;for(auto const &card:cards)live.push_back(card.source);
        std::erase_if(thumbnails.items,[&](auto const &item){return std::find(live.begin(),live.end(),item.first)==live.end();});
        cardVisuals.Prune(live);
        for(auto const &card:cards)cardVisuals.Place(RailCompositor(),card.source,card.box,NativePreviewMotion::CardRadius*scale);
    }
    void SyncCardPose(){cardVisuals.Pose(hover,pressed,selection?selection->hwnd:nullptr,NativeMotion(app.model)&&!NativeLowPower(app.model));}
    void UpdateThumbnails(){
        std::erase_if(icons,[&](auto const &pair){
            if(pair.second.first.Live()&&std::any_of(cards.begin(),cards.end(),[&](auto const &card){return card.source==pair.first;}))return false;
            if(pair.second.second)DestroyIcon(pair.second.second);
            iconBitmaps.erase(pair.first);
            return true;
        });
        std::vector<NativeSharedPreview::ThumbnailSlot> slots;
        slots.reserve(cards.size());
        for(auto const &card:cards){
            auto image=card.box;
            image.bottom=TitleBox(card).top;
            slots.push_back({card.source,card.box,image,NativePreviewMotion::WindowSize(card.source),cardVisuals.Parent(card.source)});
        }
        thumbnails.Sync(rail,previewGraphics,railRoot,{0,0,lane.right-lane.left,lane.bottom-lane.top},slots,
            NativePreviewMotion::CardRadius*scale,NativePreviewMotion::SurfaceBudget,true);
    }
    static void CALLBACK ReadIcons(PTP_CALLBACK_INSTANCE,void *context){
        std::unique_ptr<std::shared_ptr<IconBatch>> owner(static_cast<std::shared_ptr<IconBatch>*>(context));
        struct ReleaseSlot { ~ReleaseSlot(){--iconBatchesRunning;} } release;
        auto &batch=**owner;
        for(auto &request:batch.requests){
            if(batch.cancelled)return;
            if(!request.id.Live())continue;
            HWND window=request.id.hwnd;
            DWORD_PTR native=0;
            SendMessageTimeoutW(window,WM_GETICON,ICON_SMALL2,batch.dpi,SMTO_ABORTIFHUNG|SMTO_ERRORONEXIT,8,&native);
            auto source=reinterpret_cast<HICON>(native);
            if(!source)source=reinterpret_cast<HICON>(GetClassLongPtrW(window,GCLP_HICONSM));
            if(!source)source=reinterpret_cast<HICON>(GetClassLongPtrW(window,GCLP_HICON));
            if(source)request.icon=CopyIcon(source);
            auto const &exe=request.executable;
            if(!request.icon&&exe.size()>3&&exe[1]==L':'&&exe[2]==L'\\'){
                wchar_t drive[]{exe[0],L':',L'\\',0};
                if(GetDriveTypeW(drive)==DRIVE_FIXED)ExtractIconExW(exe.c_str(),0,nullptr,&request.icon,1);
            }
        }
        batch.ready.store(true,std::memory_order_release);
        if(!batch.cancelled&&batch.receiver.Live())
            PostMessageW(batch.receiver.hwnd,IconsReadyMessage,0,0);
    }
    void QueueIcons(){
        // Icon reads can wait on other windows or the local filesystem. Draw
        // the strip first and load only the visible cards in one worker batch.
        if(!shown||iconBatch||iconBatchesRunning.load()>=2)return;
        std::vector<IconRequest> requests;
        for(auto const &card:cards){
            if(icons.contains(card.source))continue;
            if(auto entry=Find(card.source))requests.push_back({entry->id,entry->executable});
        }
        if(requests.empty())return;
        auto pending=std::make_shared<IconBatch>();
        pending->receiver=Identity::Read(rail);
        pending->dpi=Px(96);
        pending->requests=std::move(requests);
        auto context=std::make_unique<std::shared_ptr<IconBatch>>(pending);
        ++iconBatchesRunning;
        if(!TrySubmitThreadpoolCallback(ReadIcons,context.get(),nullptr)){--iconBatchesRunning;return;}
        context.release();
        iconBatch=std::move(pending);
    }
    void CommitIcons(){
        if(!iconBatch||!iconBatch->ready.load(std::memory_order_acquire))return;
        auto batch=std::move(iconBatch);
        for(auto &request:batch->requests){
            HWND window=request.id.hwnd;
            auto entry=Find(window);
            if(!entry||!SameIdentity(entry->id,request.id))continue;
            auto [it,inserted]=icons.try_emplace(window,entry->id,nullptr);
            if(!inserted||!request.icon)continue;
            it->second.second=std::exchange(request.icon,nullptr);
            if(shown)for(auto const &card:cards)
                if(card.source==window)InvalidateChrome(card.box);
        }
        QueueIcons();
    }
    RECT TitleBox(Card const &card)const{
        auto box=card.box;
        box.top=std::max(box.top,box.bottom-Px(NativePreviewMotion::TitleHeight));
        return box;
    }
    void InvalidateChrome(RECT box){
        OffsetRect(&box,0,RailTop());
        InvalidateRect(rail,&box,FALSE);
    }
    void InvalidateTitle(HWND window){
        if(!shown||!window)return;
        for(auto const &card:cards)if(card.source==window){
            InvalidateChrome(TitleBox(card));
            break;
        }
    }
    void PaintIcon(NativePaint& paint,HWND source,D2D1_RECT_F area,D2D1_COLOR_F ink){
        auto cached=iconBitmaps.find(source);
        if(cached==iconBitmaps.end()){
            auto icon=icons.find(source);
            if(icon!=icons.end()&&icon->second.second){
                com_ptr<IWICBitmap> bitmap;
                com_ptr<IWICFormatConverter> converter;
                com_ptr<ID2D1Bitmap1> texture;
                auto& wic=app.graphics.wic;
                if(SUCCEEDED(wic->CreateBitmapFromHICON(icon->second.second,bitmap.put()))&&
                   SUCCEEDED(wic->CreateFormatConverter(converter.put()))&&
                   SUCCEEDED(converter->Initialize(bitmap.get(),GUID_WICPixelFormat32bppPBGRA,
                       WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom))&&
                   SUCCEEDED(paint.c->CreateBitmapFromWicBitmap(converter.get(),nullptr,texture.put())))
                    cached=iconBitmaps.emplace(source,std::move(texture)).first;
            }
        }
        if(cached==iconBitmaps.end())paint.Icon(L"app-window",area,ink);
        else paint.c->DrawBitmap(cached->second.get(),area,1,D2D1_INTERPOLATION_MODE_LINEAR);
    }
    void DrawChrome(RECT const* damage=nullptr){
        if(!railRoot||cards.empty())return;
        NativeRenderScope drawing(app.relay);
        if(!drawing){for(auto const &card:cards)InvalidateChrome(card.box);return;}
        if(iconDeviceGeneration!=app.graphics.recoveries){iconBitmaps.clear();iconDeviceGeneration=app.graphics.recoveries;}
        PrepareCardVisuals();
        HIGHCONTRASTW contrast{sizeof(contrast)};SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(contrast),&contrast,0);
        bool accessible=(contrast.dwFlags&HCF_HIGHCONTRASTON)!=0,dark=Preview70Theme::systemDark&&!accessible;
        auto sysColor=[](int index){auto rgb=GetSysColor(index);return D2D1::ColorF(GetRValue(rgb)/255.f,GetGValue(rgb)/255.f,GetBValue(rgb)/255.f);};
        size_t reserved=0;
        for(auto const &card:cards){
            auto next=size_t(card.box.right-card.box.left)*(card.box.bottom-card.box.top)*4;
            if(next>NativePreviewMotion::SurfaceBudget-reserved)break;reserved+=next;
            RECT part{};if(damage&&!IntersectRect(&part,&card.box,damage))continue;
            auto &item=cardVisuals.items.at(card.source);
            cardVisuals.Paint(item,RailDrawingDevice(),scale*96,[&](auto context,POINT offset){
                context->SetTransform(D2D1::Matrix3x2F::Translation((offset.x-card.box.left)/scale,(offset.y-card.box.top)/scale));
                NativePaint paint(context,app.graphics,dark);
                auto background=accessible?sysColor(COLOR_WINDOW):paint.theme.Surface(),ink=accessible?sysColor(COLOR_WINDOWTEXT):paint.theme.Ink(),accent=accessible?sysColor(COLOR_HOTLIGHT):paint.theme.Accent();
                auto dip=[this](RECT r){return D2D1::RectF(r.left/scale,r.top/scale,r.right/scale,r.bottom/scale);};
                auto box=dip(card.box),title=dip(TitleBox(card));paint.Fill(box,background,NativePreviewMotion::CardRadius);
                float x=box.left+6,y=(title.top+title.bottom-15)/2;PaintIcon(paint,card.source,{x,y,x+15,y+15},ink);
                if(auto entry=Find(card.source)){bool selected=card.source==hover||(selection&&selection->hwnd==card.source);D2D1_RECT_F label{x+19,title.top,box.right-4,title.bottom};auto text=paint.CardTextLayout(entry->title,label,12);if(text)context->DrawTextLayout(NativePaint::CardTextOrigin(text.get(),label),text.get(),paint.Color(selected?accent:ink),D2D1_DRAW_TEXT_OPTIONS_CLIP);}
                if(!thumbnails.Live(card.source)){float side=std::min({36.f,(box.right-box.left)/3,(title.top-box.top)/2}),left=(box.left+box.right-side)/2,top=(box.top+title.top-side)/2;if(side>0)PaintIcon(paint,card.source,{left,top,left+side,top+side},ink);}
            });
        }
        SyncCardPose();
    }
    void Paint(){
        PAINTSTRUCT paint{};
        BeginPaint(rail,&paint);
        EndPaint(rail,&paint);
        if(!shown||RailHiding()||IsRectEmpty(&paint.rcPaint))return;
        OffsetRect(&paint.rcPaint,0,-RailTop());
        DrawChrome(&paint.rcPaint);
    }
    HWND At(POINT point)const{
        if(!shown||railMotion.batch)return nullptr;
        point.y-=RailTop();
        for(auto const &card:cards)
            if(PtInRect(&card.box,point)&&NativeContour::RoundedContains(
                {card.box.left/scale,card.box.top/scale,card.box.right/scale,card.box.bottom/scale},
                NativePreviewMotion::CardRadius,point.x/scale,point.y/scale))return card.source;
        return nullptr;
    }
    std::optional<Anchor> MotionAnchor(HWND source)const{
        auto card=std::find_if(cards.begin(),cards.end(),[=](auto const &v){return v.source==source;});
        if(!display||MonitorFromWindow(source,MONITOR_DEFAULTTONULL)!=display||!Find(source))return {};
        if(card==cards.end())
            return Anchor{(screen.left+screen.right)/2.f,static_cast<float>(screen.top+Px(54)),
                static_cast<float>(Px(42)),NativeWindowMotion::Edge::Top,display,scale};
        auto box=card->box;
        auto title=TitleBox(*card);
        return Anchor{lane.left+(box.left+box.right)/2.f,lane.top+(box.top+title.top)/2.f,
            static_cast<float>(std::min(box.right-box.left,title.top-box.top)),NativeWindowMotion::Edge::Top,display,scale};
    }
    void ClearSelection(){
        auto selected=selection?selection->hwnd:nullptr;
        selection.reset();
        activationPending=false;
        InvalidateTitle(selected);SyncCardPose();
        if(rail)KillTimer(rail,SelectionTimer);
    }
    void CheckSelection(){
        if(!selection){ClearSelection();return;}
        if(activationPending)return;
        auto target=selection->hwnd;
        if(!selection->Live()||GetTickCount64()>=selectionDeadline)ClearSelection();
        else if(ActualForeground()!=target)return;
        Refresh();
    }
    void Activate(HWND window){
        auto entry=Find(window);
        if(activationPending||!entry||entry->windowId.empty()||!NativeWindowMotion::TopLevelCandidate(window,true)||
           MonitorFromWindow(window,MONITOR_DEFAULTTONULL)!=display)return;
        ClearSelection();
        ++app.inputEpoch;
        AllowSetForegroundWindow(app.parent);
        selection=std::make_shared<Identity>(entry->id);
        selectionDeadline=GetTickCount64()+2400;
        SetTimer(rail,SelectionTimer,80,nullptr);
        std::weak_ptr<Identity> ticket=selection;
        auto invoke=[this,ticket,id=entry->windowId]{
            auto target=ticket.lock();
            if(!target||!target->Live()||MonitorFromWindow(target->hwnd,MONITOR_DEFAULTTONULL)!=display)return;
            activationPending=true;
            KillTimer(rail,SelectionTimer);
            AllowSetForegroundWindow(app.parent);
            JsonObject request;
            Put(request,L"op",std::wstring(L"stage-window-activate"));
            Put(request,L"windowId",id);
            Put(request,L"target",static_cast<double>(reinterpret_cast<UINT_PTR>(target->hwnd)));
            bool queued=app.Request(request,[this,ticket](JsonObject const &response){
                auto target=ticket.lock();
                if(!target||selection!=target)return;
                activationPending=false;
                if(!Bool(response,L"ok")||!target->Live())ClearSelection();
                else{
                    selectionDeadline=GetTickCount64()+550;
                    if(!SetTimer(rail,SelectionTimer,80,nullptr))ClearSelection();
                }
                Refresh();
            });
            if(!queued)ClearSelection();
        };
        auto anchor=MotionAnchor(window);
        InvalidateTitle(window);
        if(!anchor||!IsIconic(window)||!restoreMotion||!restoreMotion(window,*anchor,invoke)){
            selectionDeadline=GetTickCount64()+550;
            invoke();
        }
        Refresh();
    }
    void Peek(){
        if(!autoHide||locked||peek||cards.empty())return;
        peek=true;
        leftAt=0;
        Layout();
        if(!pointerWatch){peek=false;Layout();}
    }
    void CheckPointer(){
        if(!autoHide||locked||cards.empty()){WatchPointer(false);return;}
        POINT point{};
        if(GetCursorPos(&point))ObservePointer(point,GetTickCount64());
    }
    void ObservePointer(POINT point,ULONGLONG now){
        // Fullscreen windows can cover the transparent edge HWND. The
        // selected display's reveal band is checked independently of it.
        if(AtRevealEdge(point)){if(!peek)Peek();leftAt=0;return;}
        if(!peek||cards.empty())return;
        auto left=lane.left+cards.front().box.left-Px(48);
        auto right=lane.left+cards.back().box.right+Px(48);
        if(PtInRect(&screen,point)&&point.x>=left&&point.x<right&&point.y<=lane.bottom+Px(28)){
            leftAt=0;
            return;
        }
        if(!leftAt)leftAt=now;
        if(now-leftAt<PeekExitDelay)return;
        peek=false;
        leftAt=0;
        Layout();
    }
    void Hover(HWND window){
        if(window==hover)return;
        auto previous=std::exchange(hover,window);
        InvalidateTitle(previous);
        InvalidateTitle(window);SyncCardPose();
    }
    static LRESULT CALLBACK Proc(HWND window,UINT msg,WPARAM w,LPARAM l){
        if(msg==WM_NCCREATE){
            auto create=reinterpret_cast<CREATESTRUCTW*>(l);
            SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        }
        auto self=reinterpret_cast<NativeStageStrip*>(GetWindowLongPtrW(window,GWLP_USERDATA));
        if(!self)return DefWindowProcW(window,msg,w,l);
        try{
            if(msg==WM_ERASEBKGND)return 1;
            if(msg==WM_MOUSEACTIVATE)return MA_NOACTIVATE;
            if(window==self->edge&&msg==WM_MOUSEMOVE){
                POINT point{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
                if(ClientToScreen(window,&point))self->ObservePointer(point,GetTickCount64());
                return 0;
            }
            if(window!=self->rail)return DefWindowProcW(window,msg,w,l);
            switch(msg){
            case WM_PAINT:self->Paint();return 0;
            case WM_NCHITTEST:{
                POINT position{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
                return ScreenToClient(window,&position)&&self->At(position)?HTCLIENT:HTTRANSPARENT;
            }
            case WM_MOUSEMOVE:{
                TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,window,0};
                TrackMouseEvent(&track);
                self->Hover(self->At({GET_X_LPARAM(l),GET_Y_LPARAM(l)}));
                return 0;
            }
            case WM_MOUSELEAVE:self->pressed=nullptr;self->Hover(nullptr);self->SyncCardPose();return 0;
            case WM_LBUTTONDOWN:if(self->scrollPrevious){self->FinishScroll();self->pressed=nullptr;self->SyncCardPose();return 0;}self->pressed=self->At({GET_X_LPARAM(l),GET_Y_LPARAM(l)});self->SyncCardPose();return 0;
            case WM_CANCELMODE:case WM_CAPTURECHANGED:self->pressed=nullptr;self->SyncCardPose();return 0;
            case WM_LBUTTONUP:{
                auto hit=self->At({GET_X_LPARAM(l),GET_Y_LPARAM(l)});
                auto pressed=std::exchange(self->pressed,nullptr);self->SyncCardPose();
                if(hit&&pressed==hit)self->Activate(hit);
                return 0;
            }
            case WM_MOUSEWHEEL:self->Wheel(GET_WHEEL_DELTA_WPARAM(w));return 0;
            case PageMessage:self->CommitPage();return 0;
            case IconsReadyMessage:self->CommitIcons();return 0;
            case RailMotionDoneMessage:
                if(self->railMotion.Accept(w))self->FinishRailMotion();
                return 0;
            case ScrollDoneMessage:
                if(self->scrollMotion.Accept(w))self->FinishScroll();return 0;
            case WM_TIMER:
                if(w==ScrollTimer)self->FinishScroll();
                else if(w==PeekTimer)self->CheckPointer();
                else if(w==TransitionTimer)self->CheckTransitions();
                else if(w==RailTimer)self->FinishRailMotion();
                else if(w==SelectionTimer)self->CheckSelection();
                return 0;
            case WM_WTSSESSION_CHANGE:
                if(w==WTS_SESSION_LOCK){self->locked=true;self->ClearSelection();self->Hide();}
                if(w==WTS_SESSION_UNLOCK){self->locked=false;self->Refresh();}
                return 0;
            }
        }catch(...){self->app.Telemetry(L"stage-strip-failed");}
        return DefWindowProcW(window,msg,w,l);
    }
};
