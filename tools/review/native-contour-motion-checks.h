#pragma once
// Real retained graphs without desktop takeover, input injection or a visible HWND.
inline int CheckContourMotion(std::wstring const &output){
    std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.synthetic=true;app.model.cardData=JsonObject{};app.model.preferences=JsonObject{};
    int count=0;size_t peakIcons=0,peakFlyout=0;auto expect=[&](bool ok,char const *why){if(!ok){std::ofstream(std::filesystem::path(output)/L"failure.txt")<<count<<" "<<why;throw std::runtime_error(why);}++count;};
    Board board;board.id=L"contour-fixture";board.stepX=board.stepY=96;board.originX=board.originY=0;Tile folder;folder.key=L"folder:owned";folder.folder=L"owned";folder.name=L"工作";
    for(int i=0;i<18;i++){Tile t;t.key=L"owned:"+std::to_wstring(i);t.name=L"应用 "+std::to_wstring(i+1);t.target=i%2?L"C:\\Windows\\notepad.exe":L"C:\\Windows\\explorer.exe";folder.items.push_back(t);}
    board.tiles.push_back(folder);board.positions[folder.key]={1,1,4,2};app.model.boards.push_back(board);
    for(bool dark:{false,true})for(float dpi:{96.f,192.f}){
        Preview70Theme::systemDark=dark;auto c=app.graphics.compositor;Window w(app,board.id);w.width=900;w.height=650;w.dpi=dpi;w.folderId=folder.folder;w.columns=6;w.panelRect={120,70,780,570};w.contentRect={144,134,756,546};
        // This manually arranged fixture must populate the same visible-row
        // metadata that production Window::Layout establishes before a morph.
        w.folderVisibleRows=3;
        w.root=c.CreateContainerVisual();w.folderMotion=c.CreateContainerVisual();w.root.Children().InsertAtTop(w.folderMotion);w.panel=c.CreateSpriteVisual();w.panel.Size({660*dpi/96,500*dpi/96});w.folderMotion.Children().InsertAtTop(w.panel);w.scrim=c.CreateSpriteVisual();
        for(bool closing:{false,true}){
            auto motion=std::make_shared<NativeFolderMorph>();expect(motion->Prepare(w,closing),"Folder graph preparation failed");w.folderMorph=motion;
            expect(motion->icons.size()==18&&motion->bytes>0&&motion->bytes<=8*1024*1024,"Folder icon scope or budget");peakIcons=std::max(peakIcons,motion->bytes);
            float halfBorder=NativeFolderAppearance::BorderWidth(false)*dpi/192;
            expect(motion->frame.unit==halfBorder&&motion->frame.outer.Offset().x==halfBorder,"Border width lost the actual folder stroke's DPI scaling");
            expect(w.folderMotion.Scale().x==1&&w.folderMotion.Scale().y==1,"Whole folder content was stretched");
            int mapped=0;for(auto const &i:motion->icons){mapped+=i.mapped;expect(i.compactScale.x==i.compactScale.y&&i.expandedScale.x==i.expandedScale.y,"Nonuniform icon scaling");}
            expect(mapped==11,"Four mini icons are not mapped independently");
            if(!closing){
                // Storyboard uses the same endpoints and native icon/material painters.
                // This is not a captured compositor animation or live backdrop.
                auto ease=[](float x){float lo=0,hi=1,t=0;for(int i=0;i<22;i++){t=(lo+hi)/2;float u=1-t,b=3*u*u*t*.22f+3*u*t*t*.36f+t*t*t;if(b<x)lo=t;else hi=t;}float u=1-t;return 3*u*u*t*.61f+3*u*t*t+t*t*t;};
                for(int step=0;step<=4;step++){float progress=step/4.f,k=ease(progress),unit=dpi/96;auto a=motion->cover,b=motion->opened;auto lerp=[&](float x,float y){return x+(y-x)*k;};D2D1_RECT_F rect{lerp(a.left,b.left),lerp(a.top,b.top),lerp(a.right,b.right),lerp(a.bottom,b.bottom)};
                    auto file=output+L"/folder-"+(dark?L"dark":L"light")+L"-"+std::to_wstring(static_cast<int>(dpi))+L"-"+std::to_wstring(step)+L".png";
                    AppearancePng(app.graphics,file,900,650,dpi,[&](auto dc){NativePaint paint(dc,app.graphics,dark);dc->Clear(D2D1::ColorF(dark?0x27282c:0xf4f4f6));paint.Fill({450,0,900,650},D2D1::ColorF(dark?0x383940:0xffffff),0);paint.Material(rect,NativeMaterial::Panel,true,lerp(NativeMetrics::PanelRadius,NativeMetrics::FloatingRadius));
                        dc->PushAxisAlignedClip(rect,D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);int i=0;for(auto const &icon:motion->icons){float x=rect.left+lerp(icon.closed.x,icon.opened.x)/unit,y=rect.top+lerp(icon.closed.y,icon.opened.y)/unit,side=icon.visual.Size().x*lerp(icon.compactScale.x,icon.expandedScale.x)/unit;dc->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(),nullptr,D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,D2D1::IdentityMatrix(),icon.mapped?1.f:k),nullptr);w.PaintIcon(dc,folder.items[i++],{x,y,x+side,y+side});dc->PopLayer();}dc->PopAxisAlignedClip();});
                }
            }
            motion->Animate(w,closing);expect(bool(motion->frame.clip.TryGetAnimationController(L"Size"))&&bool(motion->frame.outer.TryGetAnimationController(L"CornerRadius")),"Contour is not animated");
            expect(!w.folderMotion.TryGetAnimationController(L"Scale")&&bool(w.folderMotion.TryGetAnimationController(L"Offset")),"Folder reverted to whole-surface scaling");
            for(auto const &i:motion->icons)expect(bool(i.visual.TryGetAnimationController(L"Offset"))&&bool(i.visual.TryGetAnimationController(L"Scale")),"Independent icon motion missing");
            motion->Animate(w,!closing);expect(w.folderMotion.Children().Count()==1&&motion->frame.content.Children().Count()==19&&motion->frame.content.Clip()&&!w.folderMotion.Clip(),"Reversal lost the foreground crop or allocated a second graph");
            w.ResetFolderMorph();expect(!w.folderMorph&&motion->bytes==0&&w.folderMotion.Children().Count()==1&&!w.folderMotion.Clip(),"Folder morph retained resources after reset");
        }
        NativeFolderMorph denied;w.estimatedSurfaceBytes=SurfaceLimit;expect(!denied.Prepare(w,false)&&denied.bytes==0&&w.folderMotion.Children().Count()==1,"Total surface budget was ignored");
        NativePopup popup(app);popup.kind=L"@magic/flyouts";popup.dark=dark;popup.dpi=dpi;popup.width=380;popup.popupRoot=c.CreateContainerVisual();popup.popupScene=popup.popupRoot;popup.visual=c.CreateSpriteVisual();popup.popupRoot.Children().InsertAtTop(popup.visual);
        JsonObject data,packet;Put(data,L"title",std::wstring(L"通知"));Put(data,L"text",std::wstring(L"通知保留原始内容。\n第二行\n第三行\n第四行\n第五行\n第六行\n第七行\n第八行\n第九行\n第十行\n第十一行\n第十二行"));packet.Insert(L"data",data);popup.packet=packet;
        popup.BuildFlyout();float folded=popup.height;popup.flyoutExpanded=true;popup.BuildFlyout();float expanded=popup.height;expect(expanded>folded&&expanded<460,"Folded height not bounded");
        popup.hwnd=CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP,L"STATIC",L"Magic hidden fold contract",WS_POPUP,20,20,380,480,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);expect(popup.hwnd&&!IsWindowVisible(popup.hwnd),"Fold check created visible window");
        auto make=[&](float height){return app.graphics.composition.CreateDrawingSurface({popup.width*dpi/96,height*dpi/96},Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,Windows::Graphics::DirectX::DirectXAlphaMode::Premultiplied);};
        for(bool closing:{false,true}){
            float from=closing?expanded:folded,to=closing?folded:expanded;popup.height=to;popup.surface=make(to);auto old=make(from);popup.surfaceBytes=static_cast<size_t>(popup.width*dpi/96)*static_cast<size_t>(to*dpi/96)*4;auto cost=static_cast<size_t>(popup.width*dpi/96)*static_cast<size_t>(from*dpi/96)*4;
            auto motion=std::make_shared<NativeFlyoutResize>();motion->Start(popup,{20,20,20+static_cast<LONG>(380*dpi/96),20+static_cast<LONG>(from*dpi/96)},{20,20,20+static_cast<LONG>(380*dpi/96),20+static_cast<LONG>(to*dpi/96)},old,cost,from);popup.flyoutResize=motion;
            expect(motion->next.Scale().y==1&&motion->previous.Scale().y==1,"Fold stretched text");
            expect(bool(motion->frame.clip.TryGetAnimationController(L"Size"))&&bool(motion->next.TryGetAnimationController(L"Opacity")),"Fold expansion/collapse animation missing");
            expect(popup.FlyoutResizeBytes()+popup.surfaceBytes<=8*1024*1024&&!popup.visual.IsVisible(),"Fold graph budget or duplicate foreground");peakFlyout=std::max(peakFlyout,popup.FlyoutResizeBytes()+popup.surfaceBytes);
            popup.FinishFlyoutResize(false);expect(!popup.flyoutResize&&popup.FlyoutResizeBytes()==0&&popup.visual.IsVisible()&&popup.popupRoot.Children().Count()==1,"Fold surfaces leaked after settle");
        }
        JsonObject position,payload;Put(position,L"x",500.);Put(position,L"y",40.);payload.Insert(L"desiredPosition",position);popup.packet.Insert(L"payload",payload);popup.visible=true;popup.flyoutExpanded=false;popup.ResizeFlyout();
        SetWindowLongPtrW(popup.hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&popup));
        for(bool expandedState:{true,false}){popup.flyoutExpanded=expandedState;popup.ResizeFlyout(true);expect(bool(popup.flyoutResize)==NativeMotion(app.model),"Live fold handler did not select the motion policy");NativePopup::Proc(popup.hwnd,WM_TIMER,91,0);expect(!popup.flyoutResize&&popup.FlyoutResizeBytes()==0,"Fold cleanup timer did not settle");}
        app.model.saverKnown=true;app.model.saverActive=true;popup.flyoutExpanded=true;popup.ResizeFlyout(true);expect(!popup.flyoutResize&&popup.visual.IsVisible(),"Saver retained fold animation");app.model.saverKnown=false;app.model.saverActive=false;
        popup.visible=false;popup.Release();SetWindowLongPtrW(popup.hwnd,GWLP_USERDATA,0);DestroyWindow(popup.hwnd);popup.hwnd=nullptr;
    }
    std::ofstream out{std::filesystem::path(output+L"/checks.json")};out<<"{\"allPass\":true,\"checks\":"<<count<<",\"peakFolderIconBytes\":"<<peakIcons<<",\"peakFlyoutRasterBytes\":"<<peakFlyout<<",\"folderDurationMs\":200,\"foldDurationMs\":240,\"visibleWindowsCreated\":false,\"liveDesktopAccepted\":false}";return 0;
}
