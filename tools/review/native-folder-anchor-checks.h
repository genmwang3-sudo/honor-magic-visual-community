#pragma once
namespace NativeFolderAnchorChecks {
inline void Pump(int ms){auto until=GetTickCount64()+ms;MSG m{};do{while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){TranslateMessage(&m);DispatchMessageW(&m);}if(GetTickCount64()<until)MsgWaitForMultipleObjectsEx(0,nullptr,1,QS_ALLINPUT,MWMO_INPUTAVAILABLE);}while(GetTickCount64()<until);}
inline LRESULT CALLBACK Proc(HWND h,UINT m,WPARAM w,LPARAM l){auto source=reinterpret_cast<Window*>(GetWindowLongPtrW(h,GWLP_USERDATA));if(source&&(m==WM_LBUTTONDOWN||m==WM_LBUTTONUP||m==WM_MOUSEMOVE||m==WM_KEYDOWN||m==WM_CAPTURECHANGED||m==WM_TIMER))return source->Message(m,w,l);return DefWindowProcW(h,m,w,l);}
inline bool Run(App &app,std::wstring const &output){
    std::filesystem::create_directories(output);JsonObject report;JsonArray failures,samples;int checks=0,scenes=0,batches=0;size_t peak=0;
    auto check=[&](bool ok,char const *why){++checks;if(!ok)failures.Append(JsonValue::CreateStringValue(to_hstring(why)));};
    auto require=[](bool ok,char const *why){if(!ok)throw std::runtime_error(why);};
    struct Restore{App &app;decltype(app.model) saved;~Restore(){app.model=std::move(saved);}} restore{app,app.model};
    try{
        app.model.synthetic=true;app.model.components=true;app.model.saverKnown=true;app.model.saverActive=false;app.model.preferences=JsonObject::Parse(LR"({"windowAnimations":true})");app.model.cardData=JsonObject{};app.model.fixtureRoot=output;
        Board board;board.id=L"owned-anchor";board.pageId=L"owned-page";board.originX=19.25f;board.originY=27.5f;board.gridColumns=16;board.gridRows=12;board.stepX=board.stepY=96;
        Tile folder;folder.key=L"folder:anchor";folder.folder=L"anchor";folder.name=L"Owned folder";
        Tile card;card.key=L"card:reference";card.card=JsonObject::Parse(LR"({"type":"system.clipboard-image","columns":2,"rows":2})");
        for(int i=0;i<32;++i){Tile child;child.key=L"item:anchor-"+std::to_wstring(i);child.name=L"Owned file "+std::to_wstring(i);folder.items.push_back(child);}
        board.tiles={card,folder};board.positions={{card.key,{0,2,2,2}},{folder.key,{3,2,2,1}}};app.model.boards={board};
        auto b=app.model.Find(board.id);auto &f=b->tiles[1];Window w(app,board.id);w.width=w.height=1800;
        for(auto step:{float2{72,72},float2{96,96},float2{165.5f,165.5f},float2{96,128},float2{128,72}})
        for(float dpi:{96.f,144.f,192.f,288.f})for(auto style:{L"",L"grid-3x3",L"hero",L"app-drawer"})for(bool secondary:{false,true})for(bool title:{false,true})for(bool longName:{false,true}){
            b->originX=secondary?31.5f:19.25f;b->originY=secondary?57.75f:27.5f;
            b->stepX=step.x;b->stepY=step.y;w.dpi=dpi;f.coverLayout=style;f.showFolderName=title;f.name=longName?L"中英文混排的长文件夹名称 Long folder name that must not move the outline":L"工具";
            auto ref=w.CardBounds(card.key);float top=ref.top;float firstLeft=0,firstHeight=0;
            for(int columns:{2,4})for(int rows:{1,2,4,7}){
                b->positions[f.key]={3,2,columns,rows};auto allocated=w.RootBounds(f.key);auto cover=w.CoverLayout(f,allocated);auto painted=w.RootSurfaceBounds(f.key);++scenes;
                if(columns==2&&rows==1){firstLeft=painted.left;firstHeight=painted.bottom-painted.top;}
                check(std::abs(painted.top-top)<.002f,"Footprint changed the top anchor relative to the neighbouring card");
                check(std::abs(painted.left-firstLeft)<.002f,"Footprint changed the left grid anchor");
                check(std::abs((painted.bottom-painted.top)-firstHeight-(rows-1)*step.y)<.002f,"Footprint height does not grow by its legal grid rows");
                check(std::abs(painted.top-cover.bounds.top)<.002f&&std::abs(painted.bottom-cover.bounds.bottom)<.002f,"Draw and surface/hit geometry diverged");
                check(w.Hit((painted.left+painted.right)/2,painted.top+.5f)==f.key,"Painted top edge is not in the folder hit region");
                JsonObject sample;Put(sample,L"dpi",dpi);Put(sample,L"stepX",step.x);Put(sample,L"stepY",step.y);Put(sample,L"style",std::wstring(style));Put(sample,L"columns",columns);Put(sample,L"rows",rows);Put(sample,L"topDelta",painted.top-top);Put(sample,L"secondary",secondary);Put(sample,L"title",title);Put(sample,L"longName",longName);samples.Append(sample);
            }
        }
        b->stepX=b->stepY=96;b->positions[f.key]={3,2,2,1};
        WNDCLASSW type{};type.lpfnWndProc=Proc;type.hInstance=GetModuleHandleW(nullptr);type.lpszClassName=L"MagicOwnedFolderAnchor";RegisterClassW(&type);
        w.hwnd=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_NOREDIRECTIONBITMAP,type.lpszClassName,L"Owned folder anchor",WS_POPUP,20,20,1000,900,nullptr,nullptr,type.hInstance,nullptr);require(w.hwnd!=nullptr,"Owned anchor HWND failed");SetWindowLongPtrW(w.hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&w));w.Initialize();ShowWindow(w.hwnd,SW_SHOWNOACTIVATE);w.everShown=true;
        for(float dpi:{96.f,144.f,192.f,288.f})for(auto style:{L"",L"grid-3x3",L"hero",L"app-drawer"}){
            w.dpi=dpi;w.width=1000;w.height=900;w.root.Size({1000*dpi/96,900*dpi/96});
            SetWindowPos(w.hwnd,nullptr,dpi>=192?-1800:20,dpi>=192?-300:20,LONG(1000*dpi/96),LONG(900*dpi/96),SWP_NOACTIVATE|SWP_NOZORDER);
            f.showFolderName=dpi==96||dpi==192;f.name=dpi==144||dpi==192?L"中英文混排的长文件夹名称 Long folder title":L"工具";f.coverLayout=style;b->positions[f.key]={3,2,2,1};
            NativeFolderResizeScene scene;auto allocated=w.RootBounds(f.key);auto before=w.CoverLayout(f,allocated);scene.Update(w,f,allocated,before,false);scene.layer.IsVisible(true);
            auto identity=scene.pieces.at(f.items[0].key).icon.visual;auto original=scene.frame.root.Offset();
            b->positions[f.key]={3,2,2,4};auto after=w.CoverLayout(f,w.RootBounds(f.key));
            auto batch=app.graphics.compositor.CreateScopedBatch(CompositionBatchTypes::Animation);auto done=std::make_shared<bool>(false);auto token=batch.Completed([done](auto&&,auto&&){*done=true;});
            scene.Update(w,f,w.RootBounds(f.key),after,true);batch.End();
            check(scene.frame.clip.TryGetAnimationController(L"Size")!=nullptr,"Retained outline skipped its resize animation");
            auto &piece=scene.pieces.at(f.items[0].key).icon;
            check(piece.visual==identity&&(piece.visual.TryGetAnimationController(L"Offset")||piece.visual.TryGetAnimationController(L"Size")),"Resize rebuilt a file instead of retaining its reflow animation");
            check(std::abs(original.y-after.bounds.top*dpi/96)<.01f&&std::abs(original.x-after.bounds.left*dpi/96)<.01f,"Retained resize requested movement of the fixed top/left edges");
            Pump(55);auto middle=scene.frame.root.Offset();
            check(middle==original&&std::abs(scene.layout->bounds.top-before.bounds.top)<.002f,"Mid-animation source/target origins changed the anchor");
            auto until=GetTickCount64()+2000;while(!*done&&GetTickCount64()<until)Pump(5);check(*done,"Real compositor resize batch did not complete");if(*done)++batches;batch.Completed(token);
            check(scene.bytes<=scene.budget&&scene.budget<=8*1024*1024,"Resize scene exceeded its existing budget");peak=std::max(peak,scene.bytes);
            scene.Release();check(scene.layer&&!scene.layer.Parent()&&!scene.frame.root,"Released resize layer remained attached to its source");
        }
        // Actual grip messages keep the opposite edges and the saved grid slot.
        w.dpi=96;f.coverLayout=L"grid-3x3";b->positions[f.key]={3,2,2,1};w.focusKey=f.key;w.selected={f.key};w.ShowFolderResizeGrip(f.key);
        auto original=b->positions[f.key];auto cover=w.CoverLayout(f,w.RootBounds(f.key));POINT grip{LONG(cover.bounds.right-1),LONG(cover.bounds.bottom-1)};
        SendMessageW(w.hwnd,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(grip.x,grip.y));require(w.folderResize.has_value(),"Actual resize grip did not enter draft mode");
        SendMessageW(w.hwnd,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(grip.x+192,grip.y+288));require(w.folderResize->scene!=nullptr,"Actual grip lost retained scene");
        auto preview=w.PreviewFolderCover(f,w.RootBounds(f.key));check(std::abs(preview.bounds.left-cover.bounds.left)<.002f&&std::abs(preview.bounds.top-cover.bounds.top)<.002f,"Grip moved the opposite anchor edges");
        check(b->positions[f.key].x==original.x&&b->positions[f.key].y==original.y&&b->positions[f.key].w==original.w&&b->positions[f.key].h==original.h,"Draft changed the saved placement");
        SendMessageW(w.hwnd,WM_KEYDOWN,VK_ESCAPE,0);check(!w.folderResize,"Escape retained the resize scene");
        w.ReleaseSurfaces(true);SetWindowLongPtrW(w.hwnd,GWLP_USERDATA,0);DestroyWindow(w.hwnd);w.hwnd=nullptr;app.callbacks.clear();
        report.Insert(L"allPass",JsonValue::CreateBooleanValue(failures.Size()==0));
    }catch(hresult_error const &e){report.Insert(L"allPass",JsonValue::CreateBooleanValue(false));Put(report,L"error",std::wstring(e.message()));}catch(std::exception const &e){report.Insert(L"allPass",JsonValue::CreateBooleanValue(false));Put(report,L"error",std::wstring(to_hstring(e.what())));}
    Put(report,L"checks",checks);Put(report,L"scenes",scenes);Put(report,L"realBatches",batches);Put(report,L"peakBytes",static_cast<double>(peak));report.Insert(L"failures",failures);report.Insert(L"samples",samples);
    std::ofstream(std::filesystem::path(output)/L"folder-anchor.json")<<to_string(report.Stringify());return report.GetNamedBoolean(L"allPass",false);
}
}
