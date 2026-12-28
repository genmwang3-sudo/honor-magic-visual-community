#pragma once
namespace NativeDragLayerCheck {
inline POINT cursor{};
inline BOOL WINAPI Cursor(LPPOINT value){*value=cursor;return TRUE;}
inline thread_local std::function<HRESULT(IDataObject*,IDropSource*,DWORD,DWORD*)> loop;
inline HRESULT WINAPI Loop(IDataObject *data,IDropSource *source,DWORD allowed,DWORD *effect){return loop(data,source,allowed,effect);}
inline void Pump(int ms){auto until=GetTickCount64()+ms;MSG m;do{while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){TranslateMessage(&m);DispatchMessageW(&m);}if(GetTickCount64()<until)MsgWaitForMultipleObjectsEx(0,nullptr,1,QS_ALLINPUT,MWMO_INPUTAVAILABLE);}while(GetTickCount64()<until);}
inline LRESULT CALLBACK Proc(HWND h,UINT m,WPARAM w,LPARAM l){auto source=reinterpret_cast<Window*>(GetWindowLongPtrW(h,GWLP_USERDATA));if(source&&m==WM_TIMER)return source->Message(m,w,l);return DefWindowProcW(h,m,w,l);}
inline int Index(ContainerVisual const &parent,Visual const &child){int index=0;for(auto const &v:parent.Children()){if(v==child)return index;++index;}return -1;}
inline HWND ImageWindow(){HWND found=nullptr;EnumWindows([](HWND h,LPARAM p)->BOOL{DWORD pid=0;GetWindowThreadProcessId(h,&pid);wchar_t name[80]{};GetClassNameW(h,name,80);if(pid==GetCurrentProcessId()&&wcscmp(name,L"MagicOleDragImage")==0&&IsWindowVisible(h)){*reinterpret_cast<HWND*>(p)=h;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&found));return found;}
inline bool HwndAbove(HWND top,HWND bottom){if(!top||!bottom)return false;std::vector<HWND> order;EnumWindows([](HWND h,LPARAM p)->BOOL{reinterpret_cast<std::vector<HWND>*>(p)->push_back(h);return TRUE;},reinterpret_cast<LPARAM>(&order));auto a=std::find(order.begin(),order.end(),top),b=std::find(order.begin(),order.end(),bottom);return a!=order.end()&&b!=order.end()&&a<b;}
}
inline int CheckDragPredictionLayers(std::wstring const &output){
    namespace T=NativeDragLayerCheck;std::filesystem::create_directories(output);JsonObject report;JsonArray events,failures;int checks=0,orderFailures=0,scenes=0,realBatches=0;size_t peakAtlas=0;
    auto check=[&](bool ok,char const *why){++checks;if(!ok)throw std::runtime_error(why);};
    try{
        App app;app.graphics.Start();app.graphicsReady=app.started=true;app.model.synthetic=true;app.model.desktopRuntime=true;app.model.fileDropAllowed=true;app.model.session=L"owned-layers";app.model.saverKnown=true;app.model.saverActive=false;app.model.preferences=JsonObject::Parse(LR"({"windowAnimations":true})");app.model.cardData=JsonObject{};
        app.relay=CreateWindowExW(0,L"STATIC",L"Owned drag layer relay",0,0,0,0,0,HWND_MESSAGE,nullptr,GetModuleHandleW(nullptr),nullptr);
        auto compositor=app.graphics.compositor;auto orientation=compositor.CreateContainerVisual();auto high=compositor.CreateContainerVisual(),low=compositor.CreateContainerVisual();orientation.Children().InsertAtBottom(low);orientation.Children().InsertAtTop(high);bool topFirst=T::Index(orientation,high)<T::Index(orientation,low);orientation.Children().RemoveAll();
        WNDCLASSW type{};type.lpfnWndProc=T::Proc;type.hInstance=GetModuleHandleW(nullptr);type.lpszClassName=L"MagicOwnedDragLayers";RegisterClassW(&type);
        auto above=[&](Window const &w,Visual const &a,Visual const &b){int ia=T::Index(w.root,a),ib=T::Index(w.root,b);return ia>=0&&ib>=0&&(topFirst?ia<ib:ia>ib);};
        auto observe=[&](Window &w,int kind,float dpi,int route,wchar_t const *phase,bool requireBehind){
            auto image=T::ImageWindow();JsonObject e;Put(e,L"scene",scenes);Put(e,L"kind",kind);Put(e,L"dpi",dpi);Put(e,L"route",route);Put(e,L"phase",std::wstring(phase));Put(e,L"guide",bool(w.dropVisual));Put(e,L"guideVisible",w.dropGuideVisible);Put(e,L"settle",bool(w.dropSettle));Put(e,L"guideAboveContent",w.dropVisual&&above(w,w.dropVisual,w.pageLayer));Put(e,L"imageVisible",image!=nullptr);Put(e,L"imageAboveSource",image&&T::HwndAbove(image,w.hwnd));Put(e,L"awaitingLanding",app.dragImage&&*app.dragImage&&(*app.dragImage)->AwaitingLanding());events.Append(e);
            if(requireBehind&&w.dropVisual){++checks;if(above(w,w.dropVisual,w.pageLayer)){++orderFailures;failures.Append(e);}}
        };
        struct Scene{int kind;float dpi;int route;};std::vector<Scene> matrix;
        for(int kind:{0,1,2,3,4})for(float dpi:{96.f,144.f,192.f})for(int route:{0,1,2,3})matrix.push_back({kind,dpi,route});
        // Explicit capture/settle limits, power policy and disabled animation.
        for(int kind:{5,6,7,8})for(int route:{0,1})matrix.push_back({kind,96,route});
        for(auto const [kind,dpi,route]:matrix){
            // 0 commit, 1 cancel, 2 rejected receipt, 3 return to origin.
            ++scenes;float unit=dpi/96;app.model.revision++;app.callbacks.clear();app.model.boards.clear();app.model.saverActive=kind==7;app.model.preferences=JsonObject::Parse(kind==8?LR"({"windowAnimations":false})":LR"({"windowAnimations":true})");
            Board board;board.id=L"owned-board";board.pageId=L"page";board.pages={L"page",L"other"};board.gridColumns=board.gridRows=64;board.stepX=board.stepY=96;board.originX=board.originY=0;
            auto file=std::filesystem::path(output)/L"owned-file.txt";{std::ofstream f(file,std::ios::binary);f<<"owned drag fixture\n";}
            auto add=[&](int type,int n,int x,int y){Tile t;t.key=(type==0?L"card:":type==1?L"item:":L"folder:")+std::to_wstring(n);t.name=L"Owned component";if(type==0)t.card=JsonObject::Parse(LR"({"type":"system.clock","columns":2,"rows":2,"settings":{}})");else if(type==1)t.target=file.wstring();else{t.folder=L"folder-"+std::to_wstring(n);for(int i=0;i<5;i++){Tile child;child.key=L"item:child-"+std::to_wstring(i);child.name=L"Owned file";t.items.push_back(child);}}int span=type==1?1:2;board.positions[t.key]={x,y,span,span};board.tiles.push_back(t);};
            add(kind==3?0:kind>=4?2:kind,0,1,1);if(kind==3){add(1,1,3,1);add(2,2,4,1);}if(kind==4)for(int i=1;i<4;i++)add(2,i,1+2*(i%2),1+2*(i/2));
            if(kind==5)for(int i=1;i<33;i++)add(2,i,1+2*(i%6),1+2*(i/6));
            if(kind==6){board.gridColumns=128;board.stepX=192;add(2,1,90,1);}
            auto memberCount=board.tiles.size();add(2,99,9,1); // Unselected container feedback remains a foreground halo.
            app.model.boards={board};auto owned=std::make_unique<Window>(app,board.id);auto &w=*owned;app.windows.push_back(std::move(owned));w.width=1200;w.height=800;w.dpi=dpi;w.everShown=true;
            w.hwnd=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_NOREDIRECTIONBITMAP,type.lpszClassName,L"Owned visible source",WS_POPUP,20,20,LONG(w.width*unit),LONG(w.height*unit),nullptr,nullptr,type.hInstance,nullptr);check(w.hwnd!=nullptr,"Owned source HWND creation failed");SetWindowLongPtrW(w.hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&w));w.Initialize();ShowWindow(w.hwnd,SW_SHOWNOACTIVATE);w.Draw();
            for(size_t i=0;i<memberCount;i++)w.selected.insert(board.tiles[i].key);auto anchor=board.tiles[0].key;auto box=w.Bounds(anchor);w.pressed=true;w.pressedPoint={LONG((box.left+20)*unit),LONG((box.top+20)*unit)};T::cursor=w.pressedPoint;ClientToScreen(w.hwnd,&T::cursor);w.StartPressLift(anchor);
            bool motion=NativeMotion(app.model),capture=kind!=6,settles=kind<5;
            if(kind<5)check(w.pressLift&&w.pressLift->Surface(),"Press did not create a retained image");else check(!w.pressLift,"Capture/policy fallback unexpectedly created a prepared image");
            auto drag=w.DragPayload(anchor);Put(drag,L"grabX",20);Put(drag,L"grabY",20);auto paths=w.DragFiles(drag);if(kind==1)check(paths.size()==1&&std::filesystem::exists(file),"Actual file/CF_HDROP fixture was not offered");if(kind==3)check(paths.empty(),"Mixed drag exported a partial file set");
            observe(w,kind,dpi,route,L"press-prepared",false);bool loopRan=false;uint64_t serial=0;std::vector<Place> plan;long long requestId=0;
            CompositionScopedBatch landingBatch{nullptr};event_token completedToken{};auto completed=std::make_shared<bool>(false);
            T::loop=[&](IDataObject *data,IDropSource *source,DWORD,DWORD *effect)->HRESULT{
                loopRan=true;check(app.dragImage&&*app.dragImage,"OLE did not publish its image owner");auto image=app.dragImage->get();check(bool(image->Surface())==capture,"Unexpected image allocation fallback");if(capture){auto raster=image->Surface().Size();auto bytes=size_t(raster.Width)*size_t(raster.Height)*4;peakAtlas=std::max(peakAtlas,bytes);check(bytes<=8*1024*1024,"Retained image exceeded its pixel budget");check(T::ImageWindow()&&T::HwndAbove(T::ImageWindow(),w.hwnd),"Moving HWND is not above its own source");}else check(w.dragKeys.empty(),"Uncaptured members disappeared from the source");
                if(kind==1){FORMATETC fmt{CF_HDROP,nullptr,DVASPECT_CONTENT,-1,TYMED_HGLOBAL};STGMEDIUM medium{};check(SUCCEEDED(data->GetData(&fmt,&medium)),"Real file drag lost CF_HDROP");ReleaseStgMedium(&medium);}
                float x=route==3?box.left+20:650,y=route==3?box.top+20:480;T::cursor={LONG(x*unit),LONG(y*unit)};ClientToScreen(w.hwnd,&T::cursor);image->Move(T::cursor);w.DropPreview(&drag,x,y,true,false);observe(w,kind,dpi,route,L"moving-grid-guide",true);
                if(kind==2&&dpi==144&&route==0){
                    w.StartPageTransition(1,true);w.Draw();w.DropPreview(&drag,x,y,true,false);check(bool(w.outgoingPage),"Owned page transition did not retain its outgoing content");observe(w,kind,dpi,route,L"same-guide-during-page-layer-replacement",true);
                    ++checks;if(above(w,w.dropVisual,w.outgoingPage)){++orderFailures;JsonObject e;Put(e,L"phase",std::wstring(L"guide-over-outgoing-page"));Put(e,L"scene",scenes);failures.Append(e);}
                    w.ResetPageMotion();w.DropPreview(&drag,x,y,true,false);observe(w,kind,dpi,route,L"same-guide-after-outgoing-page-release",true);
                }
                if(kind==1){w.DropPreview(&drag,900,120,true,false);check(w.dropVisual&&above(w,w.dropVisual,w.pageLayer),"Container target halo lost its foreground semantics");observe(w,kind,dpi,route,L"container-target-halo",false);w.DropPreview(&drag,x,y,true,false);observe(w,kind,dpi,route,L"target-back-to-placement",true);}
                if(route==1){check(source->QueryContinueDrag(TRUE,0)==DRAGDROP_S_CANCEL,"Cancel did not traverse the actual OLE ending callback");w.DropPreview(nullptr,0,0,false);observe(w,kind,dpi,route,L"cancel-before-source-restore",true);*effect=0;return DRAGDROP_S_CANCEL;}
                image->TrackLanding(w.hwnd,true);check(source->QueryContinueDrag(FALSE,0)==DRAGDROP_S_DROP&&image->AwaitingLanding()==motion,"Drop did not obey the landing handoff policy");observe(w,kind,dpi,route,L"released-awaiting-destination",true);
                plan=w.DropPlaces(drag,x,y,false);POINTL point{T::cursor.x,T::cursor.y};
                landingBatch=compositor.CreateScopedBatch(CompositionBatchTypes::Animation);completedToken=landingBatch.Completed([completed](auto const&,auto const&){*completed=true;});
                w.Drop(drag,point,effect,0,DROPEFFECT_MOVE);landingBatch.End();serial=w.dropSettleSerial;
                if(route!=3){check(app.callbacks.size()==1,"Destination did not publish exactly one owned request");requestId=app.callbacks.begin()->first;}
                check(bool(w.dropSettle)==settles,"Destination did not obey the actual landing budget/policy");if(settles)check(w.dropSettle.Parent()==w.pageLayer,"Destination landing layer left its content parent");observe(w,kind,dpi,route,L"destination-published-image-retired",true);
                w.DropPreview(nullptr,0,0,false);observe(w,kind,dpi,route,L"guide-fading-over-landing",true);return DRAGDROP_S_DROP;
            };OleDrag(w,drag,paths,T::Loop,T::Cursor);T::loop={};
            check(loopRan&&!w.dragging&&!w.pressLift,"OLE source cleanup did not restore ownership");observe(w,kind,dpi,route,L"ole-source-cleaned",true);
            if(route!=1){
                if(route==0){auto &b=app.model.boards[0];auto keys=drag.GetNamedArray(L"keys");for(UINT i=0;i<keys.Size();i++)b.positions[std::wstring(keys.GetAt(i).GetString())]=plan[i];++app.model.revision;w.Apply();}
                if(route!=3){JsonObject reply;Put(reply,L"id",double(requestId));reply.Insert(L"ok",JsonValue::CreateBooleanValue(route==0));app.Packet(to_string(reply.Stringify()));}
                observe(w,kind,dpi,route,L"receipt-and-model-applied",true);
                if(kind==2&&dpi==96&&route==0){
                    // Re-grab before the old guide fade/settle timers complete.
                    box=w.Bounds(anchor);w.pressed=true;w.pressedPoint={LONG((box.left+20)*unit),LONG((box.top+20)*unit)};w.StartPressLift(anchor);check(w.pressLift&&w.pressLift->Surface()&&!w.dropSettle,"Rapid re-grab did not transfer the old landing ownership");
                    w.DropPreview(&drag,800,600,true,false);auto current=w.dropVisual;w.Message(WM_TIMER,NativeDesktopPlacement::GuideHideTimer,0);check(w.dropGuideVisible&&w.dropVisual==current,"An old hide timer erased a fresh guide");observe(w,kind,dpi,route,L"rapid-regrab-with-old-hide-event",true);w.EndPressLift(false);
                }
                if(route==0&&dpi==192){auto end=GetTickCount64()+1500;while(!*completed&&GetTickCount64()<end)T::Pump(5);check(*completed,"Actual landing compositor batch did not complete within its bounded interval");++realBatches;}
                w.FinishDropMotion(serial,route!=2);w.dropSettleEnd=GetTickCount64();w.dropSettleResolved=true;w.TickDropMotion();
            }
            if(landingBatch)landingBatch.Completed(completedToken);
            observe(w,kind,dpi,route,L"settle-or-return-finished",true);w.HideDropGuide(true);check(!w.dropVisual&&!w.dropSettle,"Terminal state retained a placement/landing visual");check(std::filesystem::exists(file)&&std::filesystem::file_size(file)==19,"Owned source file was moved or changed");
            app.callbacks.clear();SetWindowLongPtrW(w.hwnd,GWLP_USERDATA,0);w.ReleaseSurfaces(false);if(w.target)w.target.Root(nullptr);w.target=nullptr;auto host=w.hwnd;w.hwnd=nullptr;DestroyWindow(host);app.windows.clear();T::Pump(1);
        }
        T::Pump(200);check(T::ImageWindow()==nullptr,"A visible OLE image survived all source cleanup");if(app.relay)DestroyWindow(app.relay);app.relay=nullptr;
        report.Insert(L"allPass",JsonValue::CreateBooleanValue(orderFailures==0));
    }catch(hresult_error const&e){Put(report,L"error",std::wstring(e.message()));report.Insert(L"allPass",JsonValue::CreateBooleanValue(false));}catch(std::exception const&e){Put(report,L"error",std::wstring(to_hstring(e.what())));report.Insert(L"allPass",JsonValue::CreateBooleanValue(false));}
    Put(report,L"checks",checks);Put(report,L"orderFailures",orderFailures);Put(report,L"scenes",scenes);Put(report,L"actualCompositorIntervals",realBatches);Put(report,L"peakAtlasExtentBytes",double(peakAtlas));report.Insert(L"events",events);report.Insert(L"inversions",failures);Put(report,L"scope",std::wstring(L"Actual retained source HWND, controlled OLE callback loop, Window::Drop and owned model receipts on a private desktop; logical target DPI, no real RPC or physical input/GPU capture claim"));std::ofstream(std::filesystem::path(output)/L"drag-layers.json")<<to_string(report.Stringify());return report.GetNamedBoolean(L"allPass",false)?0:1;
}
