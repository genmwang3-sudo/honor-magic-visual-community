#pragma once
// Direct COM source callbacks and real offscreen HWND/Composition visibility.
// The 300 ms target is a controlled fixture, not an Explorer latency claim.
inline int CheckOleReleaseFeedback(std::wstring const &output){
    std::filesystem::create_directories(output);JsonObject report;JsonArray samples;int checks=0;
    auto expect=[&](bool ok,char const *reason){++checks;if(!ok)throw std::runtime_error(reason);};
    try{
        App app;app.graphics.Start();HWND foreground=GetForegroundWindow();
        {
            struct RestoreTopDrop{bool previous=NativeTopDropExperiment;~RestoreTopDrop(){NativeTopDropExperiment=previous;}} restore;
            NativeTopDropExperiment=true;
            NativeShell shell(app,false);
            for(bool dock:{false,true}){
                NativeBar bar(app,shell,L"owned-interconnect-drop",dock);
                bar.full={-30000,-30000,-29600,-29960};bar.Create();
                expect(bar.hwnd&&!IsWindowVisible(bar.hwnd),"OLE registration check showed a visible bar");
                auto duplicate=new NativeBarDrop(bar);
                HRESULT registration=RegisterDragDrop(bar.hwnd,duplicate);
                if(SUCCEEDED(registration))RevokeDragDrop(bar.hwnd);
                duplicate->Release();
                expect(registration==DRAGDROP_E_ALREADYREGISTERED,dock?"Dock lost its OLE drop registration":"The production top toolbar never registered its OLE drop target");
                if(!dock){
                    auto target=new NativeBarDrop(bar);int index=-1;bool recycle=false;
                    expect(target->Target({-29800,-29980},true,index,recycle)==DROPEFFECT_NONE,"A non-interconnect toolbar drop entered Dock pinning");target->Release();
                }
            }
        }
        auto payload=JsonObject::Parse(LR"({"session":"owned","keys":["item:owned"],"anchor":"item:owned"})");
        for(bool immediate:{false,true})for(int delay:{0,300})for(bool cancel:{false,true}){
            struct OwnWindow{HWND value=nullptr;~OwnWindow(){if(value)DestroyWindow(value);}} image;
            image.value=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_NOREDIRECTIONBITMAP,L"STATIC",L"Owned OLE image",WS_POPUP,-30000,-30000,64,64,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
            expect(image.value!=nullptr,"Owned image window creation failed");ShowWindow(image.value,SW_SHOWNOACTIVATE);
            auto visual=app.graphics.compositor.CreateSpriteVisual();visual.IsVisible(true);
            expect(IsWindowVisible(image.value)&&visual.IsVisible(),"Owned image was not initially visible offscreen");
            com_ptr<TrialData> data;data.attach(new TrialData(payload,{L"C:\\owned-fixture.txt"}));
            int ended=0,moved=0;double hideMs=-1;bool targetReturned=false;long long release=0;
            data->feedback=[&]{++moved;};
            if(immediate)data->ending=[&](HRESULT action){++ended;expect(!targetReturned,"Image waited for target completion");expect(action==(cancel?DRAGDROP_S_CANCEL:DRAGDROP_S_DROP),"Source terminal result changed");HideOleDragImage(image.value,visual);hideMs=Millis(release);};
            expect(data->QueryContinueDrag(FALSE,MK_LBUTTON)==S_OK,"Held source stopped early");data->GiveFeedback(DROPEFFECT_MOVE);
            expect(moved==1,"Held drag stopped following feedback");
            release=Clock();auto decision=data->QueryContinueDrag(cancel,0);
            expect(decision==(cancel?DRAGDROP_S_CANCEL:DRAGDROP_S_DROP),"Release/cancel decision changed");
            expect((IsWindowVisible(image.value)!=FALSE)==!immediate&&visual.IsVisible()==!immediate,"Image lifetime did not match source policy");
            data->GiveFeedback(DROPEFFECT_MOVE);data->QueryContinueDrag(cancel,0);
            expect(moved==1,"OLE feedback resurrected the released image");
            expect(ended==(immediate?1:0),"Terminal image callback was repeated");
            // A destination may block, cancel, or partially fail. It remains
            // responsible for the file operation; image cleanup is independent.
            if(delay)Sleep(static_cast<DWORD>(delay));targetReturned=true;
            if(!immediate){HideOleDragImage(image.value,visual);hideMs=Millis(release);}
            expect(!IsWindowVisible(image.value)&&!visual.IsVisible(),"Image survived terminal cleanup");
            FORMATETC format{DragFormat(),nullptr,DVASPECT_CONTENT,-1,TYMED_HGLOBAL};
            expect(data->QueryGetData(&format)==S_OK,"Ending the image invalidated the drag data");
            JsonObject row;Put(row,L"policy",std::wstring(immediate?L"release":L"old-return"));Put(row,L"targetDelayMs",static_cast<double>(delay));
            Put(row,L"cancel",static_cast<double>(cancel));Put(row,L"imageHiddenMs",hideMs);Put(row,L"destinationAfterReleaseMs",Millis(release));samples.Append(row);
        }
        for(int i=0;i<10;i++){
            com_ptr<TrialData> data;data.attach(new TrialData(payload,{}));int ended=0;
            data->ending=[&](HRESULT){++ended;};data->QueryContinueDrag(FALSE,MK_LBUTTON);
            data->QueryContinueDrag(FALSE,0);data->GiveFeedback(DROPEFFECT_NONE);data->QueryContinueDrag(TRUE,0);
            expect(ended==1,"Consecutive drags leaked terminal state");
        }
        namespace P=NativeDesktopPlacement;
        Board board;board.id=L"owned-placement";board.pageId=L"page-test";board.gridColumns=8;board.gridRows=6;
        board.originX=20;board.originY=25;board.stepX=100;board.stepY=84;
        auto point=[&](float x,float y){return float2{board.originX+board.stepX*x,board.originY+board.stepY*y};};
        P::Pointer pointer;pointer.Track(20,25,10,board.pageId);pointer.Track(48,25,24,board.pageId);
        auto candidate=point(.34f,0);
        expect(pointer.Predict(candidate,board,{0,0,1,1},24,true).x==1&&
            pointer.Predict(candidate,board,{0,0,1,1},24,false).x==0,"Prediction did not lead the cursor or cancel lead on release");
        pointer.target=POINT{1,0};
        expect(pointer.Predict(point(.46f,0),board,{0,0,1,1},24,false).x==1&&
            pointer.Predict(point(.39f,0),board,{0,0,1,1},24,false).x==0,"Hysteresis allowed grid-boundary flicker");
        pointer.Track(48,25,30,L"another-page");
        expect(!pointer.target&&pointer.Velocity(30)==float2{},"Changing pages inherited a stale placement prediction");
        const P::Spring spring(440,39);
        auto midway=spring.Position(-125,80,.07f);
        expect(midway>-125&&midway<0&&std::abs(spring.Position(-125,80,.34f))<1,"Settle trajectory lacks continuous intermediate positions");
        auto cell=P::Cell(board,{1,1,1,1});
        expect(P::GridRadius(cell)>0&&P::GridRadius(cell)<(cell.bottom-cell.top)/2,"The editor cell corners degenerate");

        app.model.synthetic=true;app.model.desktopRuntime=true;app.model.saverKnown=true;
        app.model.preferences=JsonObject{};Put(app.model.preferences,L"windowAnimations",true);
        app.model.cardData=JsonObject{};app.model.fixtureRoot=output;
        Tile file;file.key=L"item:owned";file.name=L"Owned icon";
        Tile card;card.key=L"card:owned";card.card=JsonObject::Parse(LR"({"type":"system.clock","columns":2,"rows":2})");
        Tile folder;folder.key=L"folder:owned";folder.folder=L"owned";folder.name=L"Owned folder";folder.items={file};
        Tile windowsFolder;windowsFolder.key=L"item:target";windowsFolder.name=L"Physical folder";windowsFolder.isFolder=true;
        for(auto const *tile:{&file,&card,&folder})for(float dpi:{96.f,120.f,192.f}){
            float scale=dpi/96;
            bool isFile=tile==&file;
            Place slot{0,0,isFile?1:2,isFile?1:2};
            board.tiles={*tile,windowsFolder};board.positions={{tile->key,slot},{windowsFolder.key,{6,4,1,1}}};app.model.boards={board};
            Window w(app,board.id);w.dpi=dpi;w.width=820;w.height=550;
            w.root=app.graphics.compositor.CreateContainerVisual();w.pageLayer=app.graphics.compositor.CreateContainerVisual();
            w.root.Children().InsertAtTop(w.pageLayer);
            w.hwnd=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,L"STATIC",L"Owned drop motion",
                WS_POPUP,-30000,-30000,820,550,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
            struct OwnedHost{Window &w;~OwnedHost(){if(w.hwnd)DestroyWindow(w.hwnd);w.hwnd=nullptr;}} host{w};
            expect(w.hwnd&&!IsWindowVisible(w.hwnd),"Drop check created a visible desktop");
            w.everShown=true;
            JsonObject drag;Put(drag,L"board",board.id);Put(drag,L"page",board.pageId);Put(drag,L"anchor",tile->key);
            JsonArray keys;keys.Append(JsonValue::CreateStringValue(tile->key));drag.Insert(L"keys",keys);
            constexpr float grab=12;
            Put(drag,L"grabX",grab);Put(drag,L"grabY",grab);

            auto overFolder=point(6.5f,4.5f);
            expect((w.DropContainerTarget(drag,overFolder.x,overFolder.y)!=nullptr)==isFile,
                "Dropping a card or large folder over a Windows folder entered the file move path");
            if(!isFile)expect(w.DropPlaces(drag,overFolder.x,overFolder.y,false).size()==1,
                "An occupied cell prevented the virtual tile from reaching a nearby legal slot");
            auto adjacent=point(2,1)+float2{grab,grab};
            w.TrackDropPointer(adjacent.x,adjacent.y);
            w.DropPreview(&drag,adjacent.x,adjacent.y,true,false);
            expect(w.dropVisual&&w.dropGuideVisible&&w.dropVisual.Shapes().Size()==1,"Rounded placement guide was missing");
            auto shape=w.dropVisual.Shapes().GetAt(0).as<CompositionSpriteShape>();
            auto geometry=NativeCornerGeometry::Shape::From(shape.Geometry());
            Place destination{2,1,slot.w,slot.h};
            auto allocated=P::Cell(board,destination);
            auto footprint=tile==&card?NativeCardGeometry::FromAllocated(card,allocated):
                tile==&folder?w.CoverLayout(folder,allocated,slot.w,slot.h).bounds:allocated;
            float radius=tile==&card?NativeCardGeometry::Radius(footprint.right-footprint.left,2):
                tile==&folder?w.CoverLayout(folder,allocated,slot.w,slot.h).radius:NativeFileSelection::Radius*board.stepX/96;
            constexpr float inset=P::GuideStroke/2;
            expect(geometry.Offset()+shape.Offset()==float2{footprint.left+inset,footprint.top+inset}&&
                std::abs(geometry.Size().x+2*inset-(footprint.right-footprint.left))<.01f&&
                std::abs(geometry.Size().y+2*inset-(footprint.bottom-footprint.top))<.01f&&
                std::abs(geometry.CornerRadius().x+inset-radius)<.01f&&w.dropVisual.Scale().x==scale,
                "Drop guide disagreed with the icon/card/folder footprint or DPI");

            bool motion=NativeMotion(app.model);
            auto further=point(4,2)+float2{grab,grab};
            w.DropPreview(&drag,further.x,further.y,true,false);
            expect(w.dropVisual.Shapes().GetAt(0)==shape&&
                static_cast<bool>(shape.TryGetAnimationController(L"Offset"))==motion,"Moving the guide rebuilt it or skipped its compositor transition");
            w.DropPreview();
            expect(!w.dropGuideVisible&&(motion?
                bool(w.dropVisual&&w.dropVisual.TryGetAnimationController(L"Opacity")&&shape.TryGetAnimationController(L"Scale")):!w.dropVisual),
                "Guide did not fade and scale, or ignored reduced motion");
            w.HideDropGuide(true);

            // The source image uses a real Composition atlas. Its HWND is offscreen
            // and hidden before the target takes ownership of a brush on the atlas.
            auto image=std::make_unique<TrialDragImage>(w,w.hwnd,*tile,w.RootBounds(tile->key),grab,grab,POINT{-29000,-29000});
            expect(image->visual&&image->visual.Opacity()==1.f,"The floating drag visual faded its contents");
            image->Hide();
            struct OwnAtlas{App &app;~OwnAtlas(){app.dragImage=nullptr;}} active{app};
            app.dragImage=&image;
            std::vector<Place> slots{destination};
            auto release=adjacent+float2{32.f,27.f};
            auto serial=w.StartDropMotion(drag,slots,release.x,release.y);
            expect(bool(serial)==motion,"Drag release overlay ignored the animation policy");
            if(serial){
                expect(w.DropMotionOwns(tile->key)&&w.dropSettle.Parent()==w.pageLayer&&
                    w.dropSettle.Children().First().Current().TryGetAnimationController(L"Offset"),
                    "Drag release did not animate the retained image above its committed tile");
                expect(w.dropSettle.Opacity()==1.f&&!w.dropSettle.TryGetAnimationController(L"Opacity"),
                    "The landing animation changed the opacity of the moving contents");
                w.FinishDropMotion(serial+1,false);
                expect(w.DropMotionOwns(tile->key),"An old reply ended the current drop overlay");
                w.FinishDropMotion(serial,true);
                w.TickDropMotion();
                expect(w.DropMotionOwns(tile->key),"An early Windows timer cut off the settle");
                w.dropSettleEnd=GetTickCount64();
                w.TickDropMotion();
                expect(!w.dropSettle&&!w.DropMotionOwns(tile->key),"Settled image survived its timer");
                serial=w.StartDropMotion(drag,slots,release.x,release.y);
                w.FinishDropMotion(serial,false);
                expect(serial&&!w.DropMotionOwns(tile->key),"Rejected drop left a moving image or suppressed the original");
            }
            if(motion){
                // The owned target stays entirely offscreen. Handoff retains the
                // source HWND until both visuals have been submitted together.
                ::ShowWindow(w.hwnd,SW_SHOWNOACTIVATE);
                if(tile==&folder){
                    w.cardBlurRadius=12;
                    w.cardBackdrops.emplace(tile->key,app.graphics.compositor.CreateSpriteVisual());
                }
                // A stationary press redraws the desktop, so the owned
                // HWND needs the same retained foregrounds as a real host.
                auto &compositor=app.graphics.compositor;
                w.desktop=compositor.CreateSpriteVisual();
                w.pageLayer.Children().InsertAtBottom(w.desktop);
                w.folderMotion=compositor.CreateContainerVisual();
                w.panel=compositor.CreateSpriteVisual();
                w.folderMotion.Children().InsertAtTop(w.panel);
                w.root.Children().InsertAtTop(w.folderMotion);
                w.scrim=compositor.CreateSpriteVisual();
                w.root.Children().InsertAtTop(w.scrim);
                w.selected={tile->key};
                auto home=w.RootBounds(tile->key);
                w.pressedPoint={std::lround((home.left+grab)*scale),std::lround((home.top+grab)*scale)};
                w.StartPressLift(tile->key);
                expect(w.pressLift&&w.DragSourceHidden(tile->key)&&w.pressLift->lift.TryGetAnimationController(L"Scale"),
                    "Mouse-down without motion did not start the retained lift or hide its source");
                w.EndPressLift(true,false);
                expect(w.pressLift&&w.pressLift->lift.TryGetAnimationController(L"Scale"),
                    "Releasing a click cut the lifted icon back to its resting size");
                auto pressHost=w.pressLift->hwnd;
                auto pressRoot=w.pressLift->root;
                {
                    NativeRenderScope held(nullptr);
                    w.EndPressLift();
                    expect(w.pressLift&&w.DragSourceHidden(tile->key)&&pressRoot.IsVisible(),
                        "A nested paint erased the press visual before the original could be restored");
                }
                const auto beforeRestore=w.rootRedraws;
                w.EndPressLift();
                expect(!w.pressLift&&!w.DragSourceHidden(tile->key)&&w.rootRedraws>beforeRestore&&
                    !pressRoot.IsVisible()&&IsWindow(pressHost),"Ending the press did not repaint before retiring its host");
                SendMessageW(pressHost,WM_TIMER,TrialDragImage::RetireTimer,0);
                expect(!IsWindow(pressHost),"Press release kept its retired host past cleanup");
                auto floating=std::make_unique<TrialDragImage>(w,drag,POINT{-29000,-29000});
                app.dragImage=&floating;
                expect(floating->look.separateShadow==!isFile&&(floating->Padding()>0)==!isFile&&floating->visual.Opacity()==1&&
                    floating->lift.TryGetAnimationController(L"Scale"),"A desktop lift lost its scale, opacity or item-specific shadow");
                expect(isFile?!floating->liftedShadow.visual:
                    bool(floating->liftedShadow.visual&&floating->liftedShadow.visual.TryGetAnimationController(L"Opacity")),
                    "An ordinary file acquired a halo or the card/folder halo did not fade");
                if(tile==&folder)expect(floating->restingShadow.visual&&floating->restingShadow.visual.TryGetAnimationController(L"Opacity"),
                    "The folder's original shadow did not transition to the lifted shadow");
                expect(floating->look.folderGlass==(tile==&folder),"A lifted folder did not reuse the source material");
                auto ghost=floating->hwnd;
                auto landing=isFile?release:overFolder;
                auto landSlots=isFile?slots:w.DropPlaces(drag,landing.x,landing.y,false);
                if(!isFile)expect(landSlots.size()==1&&landSlots[0].x>=4,"Long-distance landing did not get a valid nearby cell");
                floating->liftStart=GetTickCount64()>220?GetTickCount64()-220:1;
                floating->TrackLanding(w.hwnd,true);
                expect(floating->BeginRelease(DRAGDROP_S_DROP)&&IsWindowVisible(ghost)&&floating->root.IsVisible(),
                    "OLE hid the ghost before the owned target could take over");
                auto handoff=w.StartDropMotion(drag,landSlots,landing.x,landing.y);
                expect(handoff&&w.DropMotionOwns(tile->key)&&!floating->root.IsVisible()&&floating->hwnd==nullptr&&IsWindow(ghost),
                    "The ownership swap disposed the window before publishing the landing scene");
                auto moving=w.dropSettle.Children().First().Current();
                expect(moving.TryGetAnimationController(L"Scale")&&moving.TryGetAnimationController(L"Offset"),
                    "The lifted pose hard cuts on release instead of settling to normal size");
                SendMessageW(ghost,WM_TIMER,TrialDragImage::RetireTimer,0);
                expect(!IsWindow(ghost),"The handoff HWND survived its cleanup timer");
                w.FinishDropMotion(handoff,false);
                auto returned=std::make_unique<TrialDragImage>(w,drag,POINT{-29000,-29000});
                app.dragImage=&returned;
                returned->TrackLanding(w.hwnd,true);
                expect(returned->BeginRelease(DRAGDROP_S_DROP),"Fixture could not hold the original drop image");
                w.dropPointer={};
                POINT atHome{std::lround((home.left+grab)*scale),std::lround((home.top+grab)*scale)};
                ClientToScreen(w.hwnd,&atHome);
                DWORD effect=DROPEFFECT_NONE;
                auto beforeReturn=w.app.nextId;
                w.Drop(drag,{atHome.x,atHome.y},&effect,0);
                expect(effect==DROPEFFECT_MOVE&&w.dropSettleResolved&&w.DropMotionOwns(tile->key)&&
                    !returned->root.IsVisible()&&w.app.nextId==beforeReturn,
                    "Returning to the same desktop cell did not settle locally or rewrote the layout");
                w.dropSettleEnd=GetTickCount64();
                w.TickDropMotion();
                expect(!w.DropMotionOwns(tile->key),"Same-cell release did not restore the original desktop tile");
                ::ShowWindow(w.hwnd,SW_HIDE);
                app.dragImage=&image;
            }
            app.model.saverActive=true;
            expect(!w.StartDropMotion(drag,slots,release.x,release.y),"Energy Saver retained the release animation");
            app.model.saverActive=false;
        }
        if(GetEnvironmentVariableW(L"MAGIC_DRAG_PERF",nullptr,0)){
#include "native-drag-performance-cases.inc"
        }
        expect(GetForegroundWindow()==foreground,"Offscreen test changed user foreground");
        report.Insert(L"allPass",JsonValue::CreateBooleanValue(true));
    }catch(std::exception const &error){report.Insert(L"allPass",JsonValue::CreateBooleanValue(false));Put(report,L"error",std::wstring(to_hstring(error.what())));}
    Put(report,L"checks",static_cast<double>(checks));report.Insert(L"samples",samples);
    Put(report,L"scope",std::wstring(L"Owned offscreen HWND and OLE callbacks; controlled 0/300 ms target; no mouse injection, Explorer command, clipboard write or user file move"));
    std::ofstream file{std::filesystem::path(output+L"/ole-feedback-checks.json")};file<<to_string(report.Stringify());
    return report.GetNamedBoolean(L"allPass",false)?0:1;
}
