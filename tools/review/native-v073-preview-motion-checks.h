#pragma once
// Owned offscreen HWNDs only: no real window activation, minimization or layout.
inline int CheckV073PreviewMotion(std::wstring const &output){
    std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.synthetic=true;app.model.saverKnown=true;app.model.saverActive=false;app.model.preferences=JsonObject{};
    std::string phase="start";
    auto trace=[&](char const *value){phase=value;std::ofstream(std::filesystem::path(output)/L"phase.txt")<<phase;};
    int checks=0;auto expect=[&](bool pass,char const *message){if(!pass)throw std::runtime_error(std::to_string(checks)+" "+message);++checks;};
    std::vector<HWND> sources;
    struct Cleanup{std::vector<HWND> &sources;~Cleanup(){for(auto window:sources)DestroyWindow(window);}}cleanup{sources};
    for(int i=0;i<16;i++){auto window=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,L"STATIC",L"Owned preview",WS_POPUP,-30000,-30000,320+i*5,180,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);if(!window)throw_last_error();SetWindowPos(window,nullptr,-30000,-30000,320+i*5,180,SWP_NOACTIVATE|SWP_NOZORDER|SWP_SHOWWINDOW);sources.push_back(window);}
    NativeStageStrip stage(app);stage.screen={-30000,-30000,-28976,-29232};stage.scale=1;
    for(size_t i=0;i<sources.size();i++)stage.entries.push_back({NativeStageStrip::Identity::Read(sources[i]),L"Owned preview "+std::to_wstring(i),{},std::to_wstring(i)});
    stage.Layout();stage.FinishRailMotion();
    expect(stage.shown&&stage.lastPage>0&&stage.cardVisuals.bytes>0,"Stage did not prepare a bounded card scene");
    auto key=stage.cards.front().source;auto card=stage.cards.front().box;
    expect(stage.At({(card.left+card.right)/2,stage.RailTop()+(card.top+card.bottom)/2})==key&&!stage.At({card.left-1,stage.RailTop()+(card.top+card.bottom)/2}),"Preview hit regions expanded with visual emphasis");
    stage.Hover(key);auto &item=stage.cardVisuals.items.at(key);
    expect(item.state==1&&item.raised&&item.root.TryGetAnimationController(L"Scale"),"Hover did not start a retained parent scale");
    stage.pressed=key;stage.SyncCardPose();expect((item.state&2)!=0,"Press did not retain its own interaction state");
    NativeStageStrip::Proc(stage.rail,WM_CAPTURECHANGED,0,0);expect(!(item.state&2)&&item.raised,"Capture cancellation did not clear only the press state");
    stage.Hover(nullptr);expect(!item.state&&!item.raised,"Mouse leave retained preview emphasis");
    for(auto const &[source,thumb]:stage.thumbnails.items)if(thumb.frame)expect(thumb.frame.Parent()==stage.cardVisuals.Parent(source),"Live thumbnail bypassed its chrome pose parent");
    int first=stage.page;stage.Wheel(-WHEEL_DELTA);stage.CommitPage();
    expect(stage.page==first+1&&stage.scrollPrevious&&stage.scrollMotion.batch,"Stage wheel did not start a horizontal scene transition");
    expect(stage.cardVisuals.viewport.TryGetAnimationController(L"Offset")&&stage.scrollPrevious->cards.viewport.TryGetAnimationController(L"Offset"),"Old and new cards did not share horizontal scrolling");
    expect(stage.cardVisuals.bytes+stage.scrollPrevious->cards.bytes<=NativePreviewMotion::SurfaceBudget,"Scroll exceeded its two-scene raster budget");
    stage.Wheel(-WHEEL_DELTA);stage.CommitPage();expect(stage.page==first+1&&stage.pageQueued&&stage.pendingPage==first+2,"Repeated wheel input did not coalesce without snapping");
    auto retired=stage.scrollMotion.generation;NativeStageStrip::Proc(stage.rail,NativeStageStrip::ScrollDoneMessage,retired-1,0);expect(static_cast<bool>(stage.scrollPrevious),"A stale scroll completion retired the active scene");
    NativeStageStrip::Proc(stage.rail,NativeStageStrip::ScrollDoneMessage,retired,0);stage.CommitPage();expect(stage.page==first+2,"Coalesced wheel destination was lost");stage.FinishScroll();expect(!stage.scrollPrevious&&!stage.scrollMotion.batch,"Scroll completion retained transient cards");
    app.model.saverActive=true;stage.Wheel(-WHEEL_DELTA);stage.CommitPage();expect(!stage.scrollPrevious&&!stage.scrollMotion.batch,"Battery saver created an animated scroll scene");
    stage.Hide();expect(!stage.cardVisuals.viewport&&!stage.cardVisuals.bytes&&!stage.scrollPrevious&&stage.thumbnails.items.empty(),"Hidden Stage retained card motion resources");stage.Disable();
    // Route input through the actual NativePopup window procedure. Activate is
    // intercepted so a test click can never focus or close a user/source window.
    struct OwnedDock : NativePopup {
        explicit OwnedDock(App &owner):NativePopup(owner){}
        std::vector<std::wstring> activated;
        void Activate(int index)override{if(index>=0&&index<static_cast<int>(rows.size()))activated.push_back(rows[index].key);}
    };
    size_t peakChrome=0,peakSharedNominal=0,peakRetained=0;int dpiCases=0,replacedIdentities=0,modeUpdates=0,modeShows=0,rejectedModeUpdates=0;
    app.model.saverActive=false;app.relay=sources.back();
    for(float dpi:{96.f,192.f,288.f}){
        ++dpiCases;float unit=dpi/96;OwnedDock popup(app);popup.kind=L"@magic/dock-preview";popup.token=L"owned-mode-update";popup.dpi=dpi;popup.visible=true;popup.measurement=true;
        trace("Dock initial prepare");
        popup.packet=JsonObject::Parse(LR"({"data":{"windows":[]},"payload":{"desiredPosition":{"x":-29400,"y":-29600},"alignX":"Center","alignY":"End"}})");
        JsonArray windows;
        for(int i=0;i<3;i++){JsonObject row;Put(row,L"hwnd",static_cast<double>(reinterpret_cast<UINT_PTR>(sources[i])));Put(row,L"nativeWindowId",L"owned-source-"+std::to_wstring(i)+L"-epoch-1");Put(row,L"title",L"Owned preview "+std::to_wstring(i));windows.Append(row);}
        popup.Data().Insert(L"windows",windows);auto payload=popup.packet.GetNamedObject(L"payload");
        RECT work{-31000,-31000,-31000+static_cast<LONG>(std::ceil(1200*unit)),-31000+static_cast<LONG>(std::ceil(900*unit))};
        popup.previewLayout=popup.DockPreviewLayout(payload,work,windows);popup.width=(popup.previewLayout.bounds.right-popup.previewLayout.bounds.left)/unit;popup.height=(popup.previewLayout.bounds.bottom-popup.previewLayout.bounds.top)/unit;
        popup.hwnd=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_NOREDIRECTIONBITMAP,L"STATIC",L"Owned Dock pose",WS_POPUP,-31000,-31000,static_cast<int>(popup.width*unit),static_cast<int>(popup.height*unit),nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);if(!popup.hwnd)throw_last_error();
        auto &shared=app.graphics.previews;popup.CreateVisualTree(shared.Initialize(app.graphics.d2d.get())?&shared:nullptr);SetWindowLongPtrW(popup.hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&popup));popup.PositionDockPreview(popup.previewLayout.bounds);popup.BuildRows();popup.Draw();
        expect(popup.previewCards.items.size()==3&&popup.previewCards.bytes>0,"Dock did not create three bounded pose parents");
        peakChrome=std::max(peakChrome,popup.previewCards.bytes);peakSharedNominal=std::max(peakSharedNominal,popup.previewThumbnails.nominalBytes);peakRetained=std::max(peakRetained,popup.previewCards.bytes+popup.surfaceBytes);
        expect(popup.surfaceBytes==4&&popup.previewCards.bytes<=NativePreviewMotion::SurfaceBudget&&popup.previewThumbnails.nominalBytes<=NativePreviewMotion::SurfaceBudget&&popup.previewCards.bytes+popup.surfaceBytes<=NativePreviewMotion::SurfaceBudget+4,"Dock retained chrome kept a full transparent lifecycle raster or escaped its bound");
        auto point=[&](int index){auto r=popup.rows.at(index).rect;return MAKELPARAM(std::lround((popup.contentX+(r.left+r.right)/2)*unit),std::lround((popup.contentY+(r.top+r.bottom)/2)*unit));};
        auto message=[&](UINT msg,int index=0){return NativePopup::Proc(popup.hwnd,msg,0,(msg==WM_MOUSEMOVE||msg==WM_LBUTTONDOWN||msg==WM_LBUTTONUP)?point(index):0);};
        auto state=[&](HWND source){return popup.previewCards.items.at(source).state;};
        auto firstRect=popup.rows.front().rect;auto firstBounds=popup.previewCards.items.at(sources[0]).bounds;auto draws=popup.redraws;
        message(WM_MOUSEMOVE,0);expect(popup.hover==0&&state(sources[0])==1&&popup.previewCards.items.at(sources[0]).raised,"Dock WM_MOUSEMOVE did not raise its hovered card");
        expect(popup.previewCards.items.at(sources[0]).root.TryGetAnimationController(L"Scale")&&popup.redraws==draws,"Dock hover did not remain on the compositor");
        expect(EqualRect(&firstBounds,&popup.previewCards.items.at(sources[0]).bounds)&&popup.rows.front().rect.left==firstRect.left&&popup.rows.front().rect.right==firstRect.right&&popup.Hit(firstRect.left-1,(firstRect.top+firstRect.bottom)/2)==-1,"Dock emphasis expanded its input or base geometry");
        message(WM_LBUTTONDOWN,0);expect((state(sources[0])&3)==3&&!popup.previewPressed.empty()&&popup.activated.empty(),"Dock press activated early or lost its distinct state");
        message(WM_CAPTURECHANGED);expect(popup.previewPressed.empty()&&!(state(sources[0])&2)&&(state(sources[0])&1),"Dock capture cancellation did not release only the press state");
        message(WM_LBUTTONDOWN,0);message(WM_CANCELMODE);expect(popup.previewPressed.empty()&&!(state(sources[0])&2),"Dock cancel mode retained a pressed card");
        message(WM_LBUTTONDOWN,0);message(WM_MOUSELEAVE);expect(popup.hover==-1&&popup.previewPressed.empty()&&state(sources[0])==0,"Dock pointer leave retained hover or press state");
        message(WM_MOUSEMOVE,0);message(WM_LBUTTONDOWN,0);message(WM_MOUSEMOVE,2);message(WM_LBUTTONUP,2);expect(popup.activated.empty()&&popup.previewPressed.empty()&&!(state(sources[0])&2)&&state(sources[1])==1,"Releasing on another Dock card activated the wrong window");
        message(WM_LBUTTONDOWN,2);message(WM_LBUTTONUP,2);expect(popup.activated.size()==1&&popup.activated.back()==popup.rows[2].key,"A matching Dock press/release did not activate exactly once");
        message(WM_MOUSELEAVE);NativePopup::Proc(popup.hwnd,WM_KEYDOWN,VK_HOME,0);expect(popup.focus==0&&state(sources[0])==4,"Keyboard focus did not select the same native pose parent");
        for(auto const &[source,thumb]:popup.previewThumbnails.items)if(thumb.frame)expect(thumb.frame.Parent()==popup.previewCards.Parent(source),"Dock shared content bypassed its emphasized parent");
        // Keep the main plane usable when a card container exists but its
        // pixels have not completed. The other complete cards stay transparent.
        trace("Dock incomplete pixels raster probe");
        auto originalPixels=popup.previewCards.items.at(sources[0]).pixels;popup.previewCards.items.at(sources[0]).pixels=nullptr;
        auto fallbackPath=output+L"/dock-incomplete-chrome-"+std::to_wstring(static_cast<int>(dpi))+L".png";
        AppearancePng(app.graphics,fallbackPath,popup.width,popup.height,dpi,[&](auto dc){popup.PaintDockPreview(dc,false);});popup.previewCards.items.at(sources[0]).pixels=originalPixels;
        com_ptr<IWICBitmapDecoder> decoder;check_hresult(app.graphics.wic->CreateDecoderFromFilename(fallbackPath.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnLoad,decoder.put()));com_ptr<IWICBitmapFrameDecode> frame;check_hresult(decoder->GetFrame(0,frame.put()));com_ptr<IWICFormatConverter> converted;check_hresult(app.graphics.wic->CreateFormatConverter(converted.put()));check_hresult(converted->Initialize(frame.get(),GUID_WICPixelFormat32bppBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom));
        auto alpha=[&](int index){auto r=NativePreviewMotion::ImageBounds(popup.rows[index].rect);WICRect pixel{static_cast<INT>(std::lround((r.left+r.right)*unit/2)),static_cast<INT>(std::lround((r.top+r.bottom)*unit/2)),1,1};std::array<BYTE,4> value{};check_hresult(converted->CopyPixels(&pixel,4,4,value.data()));return value[3];};
        expect(alpha(0)>0&&alpha(2)==0,"Incomplete Dock chrome was skipped or complete cards were painted twice on the main plane");
        originalPixels=nullptr;
        // A synthetic over-budget card deliberately bypasses its retained item.
        // Draw must keep the bounded full host plane for that fallback, then
        // return to a single transparent pixel once normal geometry is restored.
        trace("Dock budget fallback Draw");
        auto regular=popup.rows.front().rect;float cardHeight=(regular.bottom-regular.top)*unit;popup.rows.front().rect.right=regular.left+(NativePreviewMotion::SurfaceBudget/4.f/std::max(1.f,cardHeight)+16)/unit;popup.Draw();
        expect(!popup.previewCards.items.contains(sources[0])&&popup.surfaceBytes>4&&popup.surfaceBytes<=NativePreviewMotion::SurfaceBudget&&popup.surfaceBytes+popup.previewCards.bytes<=2*NativePreviewMotion::SurfaceBudget,"Dock budget fallback discarded its main plane or escaped the bounded raster fallback");
        trace("Dock restore complete geometry Draw");
        popup.rows.front().rect=regular;popup.Draw();expect(popup.surfaceBytes==4&&popup.previewCards.items.at(sources[0]).pixels,"Complete Dock chrome did not return to the tiny lifecycle surface");
        // Reordering one complete identity preserves keyboard focus and its DWM
        // relationship, while cancelling stale pointer gestures.
        trace("Dock stable reorder");
        auto priorRoot=popup.previewCards.Parent(sources[0]);auto priorKey=popup.rows[0].key;HTHUMBNAIL retained=nullptr;if(auto found=popup.previewThumbnails.items.find(sources[0]);found!=popup.previewThumbnails.items.end())retained=found->second.shared.id;
        message(WM_MOUSEMOVE,0);message(WM_LBUTTONDOWN,0);JsonArray reordered;for(int index:{2,0,1})reordered.Append(windows.GetAt(index));popup.Data().Insert(L"windows",reordered);popup.previewLayout=popup.DockPreviewLayout(payload,work,reordered);popup.BuildRows();popup.Draw();
        expect(popup.focus==2&&popup.rows[2].key==priorKey&&state(sources[0])==4&&popup.hover==-1&&popup.previewPressed.empty(),"Stable Dock identity did not preserve only keyboard selection through reorder");
        expect(popup.previewCards.Parent(sources[0])==priorRoot&&priorRoot.Parent()==popup.previewCards.viewport,"Stable Dock identity unnecessarily replaced its existing pose parent");
        if(retained)expect(popup.previewThumbnails.items.at(sources[0]).shared.id==retained,"Stable Dock reorder reopened its shared thumbnail");
        // Change provider generations while keeping physical HWND/PID/thread and
        // dimensions identical. This deterministically exercises HWND reuse.
        trace("Dock replace provider identity");
        NativePopup::Proc(popup.hwnd,WM_KEYDOWN,VK_HOME,0);message(WM_MOUSEMOVE,0);message(WM_LBUTTONDOWN,0);auto staleRelease=point(0);auto activations=popup.activated.size();JsonArray replacements;
        for(UINT i=0;i<reordered.Size();i++){auto row=JsonObject::Parse(reordered.GetAt(i).Stringify());row.Insert(L"nativeWindowId",JsonValue::CreateStringValue(L"replacement-"+std::to_wstring(i)));replacements.Append(row);}
        auto oldId=popup.rows.front().id,oldKey=popup.rows.front().key;std::vector<ContainerVisual> oldParents;for(auto source:sources)if(auto parent=popup.previewCards.Parent(source))oldParents.push_back(parent);popup.Data().Insert(L"windows",replacements);popup.BuildRows();replacedIdentities+=3;
        expect(popup.focus==-1&&popup.hover==-1&&popup.previewPressed.empty()&&popup.rows.front().id==oldId&&popup.rows.front().key!=oldKey,"Reused Dock HWND inherited old hover, press or keyboard identity");
        expect(popup.previewThumbnails.items.empty(),"Reused Dock HWND kept its previous generation's shared relationship");
        trace("Dock old parent retirement probe");
        for(auto const &parent:oldParents)expect(!parent.Parent()&&!parent.TryGetAnimationController(L"Scale"),"Reused Dock identity retained its old pose parent or animation");
        trace("Dock old mouse release");
        NativePopup::Proc(popup.hwnd,WM_LBUTTONUP,0,staleRelease);expect(popup.activated.size()==activations,"Old mouse release activated a replacement Dock identity");popup.Draw();
        for(auto const &[source,item]:popup.previewCards.items)expect(item.state==0&&!item.raised,"New Dock identity inherited an old scale target");
        // A stable close keeps the surviving complete identity selected.
        trace("Dock stable close");
        NativePopup::Proc(popup.hwnd,WM_KEYDOWN,VK_RIGHT,0);auto survivor=popup.rows[popup.focus].key;JsonArray remaining;remaining.Append(replacements.GetAt(0));remaining.Append(replacements.GetAt(2));popup.Data().Insert(L"windows",remaining);popup.previewLayout=popup.DockPreviewLayout(payload,work,remaining);popup.BuildRows();popup.Draw();
        expect(popup.focus>=0&&popup.rows[popup.focus].key==survivor&&popup.previewCards.items.size()==2,"Closing another Dock source lost the stable surviving keyboard identity");
        auto modeWindows=JsonObject::Parse(popup.Data().Stringify());
        auto modeMedia=JsonObject::Parse(LR"({"windows":[],"dockMedia":{"id":"owned-media","trackId":"mode-track","title":"Owned mode transition","artist":"Fixture","playing":true,"canPause":true,"canPlay":true,"canPrevious":false,"canNext":true}})");
        app.model.saverActive=true;popup.focus=-1;message(WM_MOUSEMOVE,0);auto source=reinterpret_cast<HWND>(static_cast<INT_PTR>(_wcstoi64(popup.rows.front().handle.c_str(),nullptr,10)));auto &quiet=popup.previewCards.items.at(source);
        expect(quiet.raised&&!quiet.root.TryGetAnimationController(L"Scale")&&std::abs(quiet.root.Scale().x-(1+NativeGrabMotion::LiftGain))<.0001f,"Battery saver did not settle Dock emphasis directly");
        trace("Dock hide cleanup");
        popup.Hide(false);expect(!popup.visible&&!popup.previewCards.viewport&&!popup.previewCards.bytes&&popup.previewThumbnails.items.empty(),"Hidden Dock retained pose surfaces or shared references");KillTimer(app.relay,74);popup.DestroyHost();app.model.saverActive=false;
        // The actual Show path may change compositor/backend and recreate only
        // this owned HWND. Measurement keeps it hidden and never borrows focus.
        JsonObject modeShow;Put(modeShow,L"kind",std::wstring(L"@magic/dock-preview"));Put(modeShow,L"token",std::wstring(L"owned-mode-show"));modeShow.Insert(L"payload",payload);
        auto modeData=[&](JsonObject const &data){auto copy=JsonObject::Parse(data.Stringify());copy.Insert(L"rows",JsonArray{});copy.Insert(L"measurement",JsonValue::CreateBooleanValue(true));copy.Insert(L"previewAnimate",JsonValue::CreateBooleanValue(false));return copy;};
        auto showData=[&](JsonObject const &data){modeShow.Insert(L"data",modeData(data));popup.Show(modeShow);++modeShows;};
        trace("Dock Show window prepare");showData(modeWindows);
        expect(popup.DockWindowPreview()&&popup.previewCards.items.size()==2&&popup.previewThumbnails.LiveCount()==2&&!IsWindowVisible(popup.hwnd),"Window Show did not prepare hidden owned shared previews");
        // Valid same-instance Update must take Show's complete backend switch.
        // It must not discard the token or borrow the user's input focus.
        std::vector<ContainerVisual> modeParents;for(auto const &[_,cardItem]:popup.previewCards.items)modeParents.push_back(cardItem.root);
        JsonObject modeUpdate;Put(modeUpdate,L"token",popup.token);modeUpdate.Insert(L"data",modeData(modeMedia));
        auto modeHost=popup.hwnd;auto modeParent=popup.previewCards.Parent(sources[0]);auto initialShows=popup.shows;auto initialDraws=popup.redraws;
        for(auto staleToken:{L"owned-mode-update",L""}){
            Put(modeUpdate,L"token",std::wstring(staleToken));popup.Update(modeUpdate);++rejectedModeUpdates;
            expect(popup.token==L"owned-mode-show"&&popup.hwnd==modeHost&&popup.shows==initialShows&&popup.redraws==initialDraws&&popup.DockWindowPreview()&&popup.previewThumbnails.LiveCount()==2&&popup.previewCards.Parent(sources[0])==modeParent,"Old or empty token switched mode or changed the active preview");
        }
        Put(modeUpdate,L"token",popup.token);
        auto modeShowsBefore=popup.shows;trace("Dock Update window to media");popup.Update(modeUpdate);++modeUpdates;
        expect(popup.shows==modeShowsBefore+1&&popup.token==L"owned-mode-show"&&popup.DockMediaPreview()&&popup.rows.size()==3&&!popup.previewGraphics&&popup.previewThumbnails.items.empty()&&!popup.taskPreviewBytes&&!popup.previewCards.viewport&&!popup.previewCards.bytes&&!IsWindowVisible(popup.hwnd),"Media Update did not retire shared children before changing its backend");
        for(auto const &parent:modeParents)expect(!parent.Parent()&&!parent.TryGetAnimationController(L"Scale"),"Media Update retained a prior window pose or scale animation");modeParents.clear();
        modeUpdate.Insert(L"data",modeData(modeWindows));trace("Dock Update media to window");popup.Update(modeUpdate);++modeUpdates;
        expect(popup.shows==modeShowsBefore+2&&popup.DockWindowPreview()&&popup.previewGraphics&&popup.previewCards.items.size()==2&&popup.previewThumbnails.LiveCount()==2&&popup.surfaceBytes==4&&!IsWindowVisible(popup.hwnd),"Window Update did not remount the shared preview backend");
        for(auto const &[_,cardItem]:popup.previewCards.items)modeParents.push_back(cardItem.root);
        trace("Dock Show window to media");showData(modeMedia);
        expect(popup.DockMediaPreview()&&popup.previewThumbnails.items.empty()&&!popup.taskPreviewBytes&&!popup.previewCards.viewport&&!popup.previewCards.bytes&&!IsWindowVisible(popup.hwnd),"Media Show retained old shared preview resources or displayed the fixture");
        for(auto const &parent:modeParents)expect(!parent.Parent()&&!parent.TryGetAnimationController(L"Scale"),"Media Show retained a former card parent");modeParents.clear();
        trace("Dock Show media to window");showData(modeWindows);
        expect(popup.DockWindowPreview()&&popup.previewThumbnails.LiveCount()==2&&popup.previewCards.items.size()==2&&popup.surfaceBytes==4&&!IsWindowVisible(popup.hwnd),"Window Show failed after a media compositor switch");
        popup.Hide(false);popup.DestroyHost();KillTimer(app.relay,74);
    }
    app.relay=nullptr;trace("complete");
    JsonObject report;report.Insert(L"allPass",JsonValue::CreateBooleanValue(true));Put(report,L"checks",checks);Put(report,L"dockDpiCases",dpiCases);Put(report,L"dockIdentityReplacements",replacedIdentities);Put(report,L"dockModeUpdates",modeUpdates);Put(report,L"dockModeShows",modeShows);Put(report,L"rejectedDockModeUpdates",rejectedModeUpdates);Put(report,L"largestDockChromeBytes",static_cast<double>(peakChrome));Put(report,L"largestDockSharedNominalBytes",static_cast<double>(peakSharedNominal));Put(report,L"largestDockRetainedRasterBytes",static_cast<double>(peakRetained));Put(report,L"images",dpiCases);Put(report,L"identityProbe",std::wstring(L"Provider generations replaced on unchanged owned HWNDs/PID/thread/dimensions; no assumptions about the OS handle allocator."));Put(report,L"scope",std::wstring(L"Actual native visuals and owned offscreen/measurement-hidden HWNDs; not real pointer or mixed-DPI acceptance."));std::ofstream(std::filesystem::path(output)/L"report.json")<<to_string(report.Stringify());return 0;
}
