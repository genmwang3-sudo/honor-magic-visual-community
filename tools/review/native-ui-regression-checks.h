#pragma once
// Real picker/card painters, corner surfaces and hidden native tray windows.
// The sampled trace is host/lifecycle evidence, not a live-desktop recording.
inline int CheckUiRegressions(std::wstring const &catalog,std::wstring const &output){
    std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.synthetic=true;app.model.components=true;app.model.saverKnown=true;app.model.saverActive=false;app.model.preferences=JsonObject::Parse(LR"({"windowAnimations":true})");
    app.relay=CreateWindowW(L"STATIC",L"Owned UI regression relay",0,0,0,0,0,HWND_MESSAGE,nullptr,GetModuleHandleW(nullptr),nullptr);
    int checks=0,images=0;auto expect=[&](bool value,char const *why){if(!value){std::ofstream(std::filesystem::path(output)/L"failure.txt")<<checks<<" "<<why;throw std::runtime_error(why);}++checks;};
    std::ifstream file{std::filesystem::path(catalog)};std::string text((std::istreambuf_iterator<char>(file)),{});app.model.cardDefinitions=JsonObject::Parse(to_hstring(text)).GetNamedArray(L"types");
    expect(app.model.cardDefinitions.Size()>=14,"Real card catalog lost a card");
    app.model.honorSignedIn=true;app.model.honorData=JsonObject{};
    app.model.mediaData=JsonObject::Parse(LR"({"available":true,"hasSession":true,"id":"owned","trackId":"owned-track","title":"我不曾忘记 · 示例音乐","artist":"演示歌手","appId":"QQMusic.exe","status":5,"positionMs":133000,"durationMs":230000,"canPlay":true,"canPause":true,"canPrevious":true,"canNext":true})");
    // The complete picker catches the thumbnail path missed by full-size galleries.
    for(bool dark:{false,true})for(float dpi:{96.f,144.f,192.f,288.f}){
        Preview70Theme::systemDark=dark;NativePopup p(app);p.kind=L"@magic/card-picker";p.packet=JsonObject::Parse(LR"({"data":{},"payload":{}})");p.width=1366;p.height=740;p.dpi=dpi;p.dark=dark;p.materialPreview=true;p.pickerType=L"system.weibo";p.BuildRows();
        expect(std::count_if(p.rows.begin(),p.rows.end(),[](auto const&r){return r.action==L"pick"&&!r.offscreen;})==14,"Full picker does not show all fourteen thumbnails");
        auto path=output+L"/picker-"+(dark?L"dark-":L"light-")+std::to_wstring(static_cast<int>(dpi));
        if(dpi<=192){AppearancePng(app.graphics,path+L".png",p.width,p.height,dpi,[&](auto c){c->Clear(D2D1::ColorF(dark?0x26313a:0xdce8f3));p.PaintPicker(c);});++images;}
        else for(int y=0;y<2;++y)for(int x=0;x<2;++x){AppearancePng(app.graphics,path+L"-tile-"+std::to_wstring(x)+std::to_wstring(y)+L".png",p.width/2,p.height/2,dpi,[&](auto c){c->Clear(D2D1::ColorF(dark?0x26313a:0xdce8f3));c->SetTransform(D2D1::Matrix3x2F::Translation(-x*p.width/2,-y*p.height/2));p.PaintPicker(c);});++images;}
    }
    // Narrow picker and all four one-row types, through the real selected preview.
    for(auto type:{L"system.clock",L"system.media",L"system.handoff",L"system.weather"})for(bool dark:{false,true}){
        Preview70Theme::systemDark=dark;NativePopup p(app);p.kind=L"@magic/card-picker";p.packet=JsonObject::Parse(LR"({"data":{},"payload":{}})");p.width=824;p.height=640;p.dpi=192;p.dark=dark;p.materialPreview=true;p.pickerType=type;p.BuildRows();auto sizes=p.PickerDefinition().GetNamedArray(L"sizes");
        bool found=false;for(unsigned i=0;i<sizes.Size();++i)if(Num(sizes.GetAt(i).GetObject(),L"rows")==1){p.pickerSize=i;found=true;break;}expect(found,"One-row variant missing from real picker");p.BuildRows();
        AppearancePng(app.graphics,output+L"/picker-"+std::wstring(type).substr(7)+(dark?L"-dark.png":L"-light.png"),p.width,p.height,192,[&](auto c){c->Clear(D2D1::ColorF(dark?0x26313a:0xdce8f3));p.PaintPicker(c);});++images;
    }
    Board board;board.id=L"owned-one-row";board.stepX=board.stepY=NativeCardGeometry::Cell;app.model.boards={board};Window card(app,board.id);card.materialPreview=true;
    for(auto type:{L"system.clock",L"system.media",L"system.handoff",L"system.weather"}){
        Tile tile;tile.key=L"owned";tile.card=JsonObject{};Put(tile.card,L"type",std::wstring(type));Put(tile.card,L"columns",2);Put(tile.card,L"rows",1);tile.card.Insert(L"settings",JsonObject{});
        for(auto cell:{float2{96,96},float2{165.5f,165.5f},float2{72,160},float2{160,80}}){
            auto bounds=NativeCardGeometry::FromGrid({0,0,2*cell.x,cell.y},cell.x/96);auto size=NativeCardGeometry::RenderContent(tile,bounds);
            expect(std::abs((bounds.right-bounds.left)/size.x-(bounds.bottom-bounds.top)/size.y)<.001f,"One-row glyph/icon transform is nonuniform");
            auto hit=NativeCardGeometry::Point(tile,bounds,(bounds.left+bounds.right)/2,(bounds.top+bounds.bottom)/2);expect(std::abs(hit.x-size.x/2)<.001f&&std::abs(hit.y-size.y/2)<.001f,"One-row pointer uses obsolete authoring height");
            if(std::wstring(type)==L"system.media")expect(NativeMediaActionAt(size.x-27,size.y/2,size.x,size.y,true)==2,"Compact music button and hit target disagree");
        }
        for(float dpi:{96.f,192.f,288.f}){
            Preview70Theme::systemDark=false;auto bounds=NativeCardGeometry::FromGrid({0,0,331,165.5f},165.5f/96);
            AppearancePng(app.graphics,output+L"/one-row-"+std::wstring(type).substr(7)+L"-"+std::to_wstring(static_cast<int>(dpi))+L".png",331,165.5f,dpi,[&](auto c){c->Clear(D2D1::ColorF(0x536e8c));card.PaintCard(c,tile,bounds);});++images;
        }
    }
    // Compact handoff must not capture the entire card before desktop drag sees
    // it. Exercise the real move/release routing without taking mouse capture,
    // entering OLE, connecting a backend or touching the real clipboard.
    {
        auto b=app.model.Find(board.id);Tile tile;tile.key=L"owned-handoff-drag";tile.isVirtual=true;tile.card=JsonObject::Parse(LR"({"id":"owned-handoff-drag","type":"system.handoff","columns":2,"rows":1,"settings":{}})");b->tiles={tile};b->positions={{tile.key,{0,0,2,1}}};
        Window w(app,board.id);w.width=800;w.height=600;w.selected.insert(tile.key);w.focusKey=tile.key;auto r=w.CardBounds(tile.key);auto capture=GetCapture();
        for(float part:{.25f,.75f}){
            POINT point{static_cast<LONG>(std::round(r.left+(r.right-r.left)*part)),static_cast<LONG>(std::round((r.top+r.bottom)/2))};
            expect(w.Hit(static_cast<float>(point.x),static_cast<float>(point.y))==tile.key,"Handoff fixture does not hit its card");
            expect(!w.HandoffPointer(WM_LBUTTONDOWN,static_cast<float>(point.x),static_cast<float>(point.y))&&w.handoffPressKey.empty()&&GetCapture()==capture,"Compact handoff intercepts desktop drag/capture");
            w.pressed=true;w.pressedKey=tile.key;w.pressedPoint=point;auto before=app.nextId;
            w.Message(WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(point.x+1,point.y));expect(w.pressed&&app.nextId==before,"Sub-threshold handoff movement became a drag");
            w.Message(WM_LBUTTONUP,0,MAKELPARAM(point.x,point.y));expect(!w.pressed&&app.nextId==before+1,"Compact handoff click no longer reaches copy/edit");
            w.pressed=true;w.pressedKey=tile.key;w.pressedPoint=point;before=app.nextId;
            int moved=point.x+GetSystemMetrics(SM_CXDRAG)+4;w.Message(WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(moved,point.y));
            expect(!w.pressed&&w.handoffPressKey.empty()&&app.nextId==before+1,"Compact handoff failed to prepare ordinary outbound drag");
            w.Message(WM_LBUTTONUP,0,MAKELPARAM(moved,point.y));expect(app.nextId==before+1,"Handoff drag release also invoked copy/edit");
            w.pressed=true;w.pressedKey=tile.key;before=app.nextId;w.Message(WM_CAPTURECHANGED,0,0);w.Message(WM_LBUTTONUP,0,MAKELPARAM(point.x,point.y));expect(!w.pressed&&app.nextId==before,"Canceled handoff gesture invoked an action");
        }
        expect(GetCapture()==capture,"Handoff fixture changed mouse capture");
    }
    // The same source mask is mirrored, retained, bounded and released by the bar.
    {
        auto host=app.graphics.compositor.CreateContainerVisual();NativeToolbarCorners layer;
        expect(layer.Sync(app.graphics,host,800,64,48)&&layer.rows==48&&layer.bytes==48*48*4,"Toolbar does not own its complete top corners");
        auto retained=get_abi(layer.surface);expect(!layer.Sync(app.graphics,host,800,64,48)&&get_abi(layer.surface)==retained,"Unchanged corner repaints/allocates");
        expect(layer.Sync(app.graphics,host,1000,64,48)&&get_abi(layer.surface)==retained&&layer.right.Offset().x==1000&&layer.right.Scale().x==-1,"Toolbar mirror or width reflow is incorrect");
        expect(layer.Sync(app.graphics,host,1000,32,80)&&layer.rows==32&&layer.bytes==80*32*4,"Large radius does not leave a bounded lower remainder");
        layer.Sync(app.graphics,host,4000,1200,2000);expect(layer.bytes<=1024*1024&&layer.radius==512,"Toolbar corner exceeded one MiB");
        expect(layer.Reset()&&host.Children().Count()==0&&!layer.surface&&!layer.bytes,"Toolbar corner graph retained resources");
    }
    {
        app.shell=std::make_unique<NativeShell>(app,false);auto owner=std::make_unique<NativeBar>(app,*app.shell,L"owned-corner",false);auto &bar=*owner;app.shell->bars[L"owned-corner"]=std::move(owner);
        RECT monitor{-30000,-30000,-29800,-29800};bar.full={monitor.left,monitor.top,monitor.right,monitor.top+40};bar.desktopCornerMonitor=monitor;bar.visible=true;
        bar.hwnd=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,L"STATIC",L"Owned corner bar",WS_POPUP,bar.full.left,bar.full.top,200,40,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);expect(bar.hwnd!=nullptr,"Owned bar HWND failed");ShowWindow(bar.hwnd,SW_SHOWNOACTIVATE);bar.barHost=app.graphics.compositor.CreateContainerVisual();
        for(int radius:{24,64}){
            bar.desktopCornerLayer.Sync(app.graphics,bar.barHost,200,40,radius);NativeDesktopCorners masks(&app);
            for(int i=0;i<4;++i){auto h=NativeDesktopCorners::Create(monitor.left+(i%2?200-radius:0),monitor.top+(i/2?200-radius:0),radius,i,&masks);expect(h!=nullptr,"Owned fallback mask failed");masks.windows.push_back({h,monitor,i,radius});}
            masks.Apply({},true);
            for(auto const &corner:masks.windows){bool top=corner.index<2;expect((IsWindowVisible(corner.window)!=FALSE)==(!top||radius>40),"Independent mask remains over the bar or bottom corner vanished");if(top&&radius>40){HRGN region=CreateRectRgn(0,0,0,0);GetWindowRgn(corner.window,region);RECT box{};GetRgnBox(region,&box);DeleteObject(region);expect(box.top==40&&box.bottom==radius,"Fallback mask overlaps delegated bar pixels");}}
            bar.edge=true;masks.Apply({},true);for(auto const &corner:masks.windows)expect(IsWindowVisible(corner.window),"Autohide did not restore fallback top corners");bar.edge=false;
            NativeDesktopCorners::Coverage full{monitor,true,false};masks.Apply(full,true);for(auto const &corner:masks.windows)expect(!IsWindowVisible(corner.window),"True fullscreen retained a fallback corner");masks.Close();
        }
        app.shell.reset();
    }
    // A fixed tray host never moves/shrinks at the compositor-to-live handoff.
    JsonArray trace;for(float dpi:{96.f,144.f,192.f,288.f}){
        NativePopup p(app);JsonObject packet=JsonObject::Parse(LR"({"kind":"@magic/system-tray","token":"owned-tray","data":{"measurement":true,"rows":[]},"payload":{"desiredPosition":{"x":900,"y":80},"alignX":"Center","alignY":"Start"}})");
        auto rows=packet.GetNamedObject(L"data").GetNamedArray(L"rows");for(int i=0;i<14;++i){JsonObject row;Put(row,L"id",L"owned:"+std::to_wstring(i));Put(row,L"label",i?L"应用 / App "+std::to_wstring(i):L"截屏快捷键: F1\n贴图快捷键: F3");Put(row,L"control",L"tray");rows.Append(row);}
        p.Show(packet);p.ResetPanelMotion();RECT suggestion=p.ContentScreenRect();SendMessageW(p.hwnd,WM_DPICHANGED,MAKELONG(static_cast<WORD>(dpi),static_cast<WORD>(dpi)),reinterpret_cast<LPARAM>(&suggestion));
        expect(p.trayHostFixed&&!IsWindowVisible(p.hwnd),"Tray test lost its hidden fixed host");RECT host{};GetWindowRect(p.hwnd,&host);
        for(bool list:{true,false,true,false}){
            auto action=list?L"tray-list":L"tray-grid";auto found=std::find_if(p.rows.begin(),p.rows.end(),[&](auto const&r){return r.action==action;});expect(found!=p.rows.end(),"Tray layout switch is missing");p.Activate(static_cast<int>(found-p.rows.begin()));
            auto motion=p.resizeMotion;RECT target=motion?motion->target:p.ContentScreenRect();ULONGLONG start=GetTickCount64();int duration=motion?motion->duration:0;
            for(int step:{0,25,50,75,100}){
                ULONGLONG due=start+duration*step/100;if(auto now=GetTickCount64();now<due)Sleep(static_cast<DWORD>(due-now));RECT sample{};GetWindowRect(p.hwnd,&sample);expect(EqualRect(&host,&sample),"Tray HWND moved during layout animation");
                JsonObject point;Put(point,L"dpi",dpi);Put(point,L"step",step);Put(point,L"durationMs",duration);Put(point,L"list",list?1:0);Put(point,L"left",sample.left);Put(point,L"top",sample.top);Put(point,L"width",sample.right-sample.left);Put(point,L"height",sample.bottom-sample.top);trace.Append(point);
                if(motion&&step==25)p.Update(JsonObject::Parse(p.packet.Stringify()));
            }
            p.FinishResize();RECT finalHost{};GetWindowRect(p.hwnd,&finalHost);auto panel=p.ContentScreenRect();expect(EqualRect(&host,&finalHost)&&EqualRect(&panel,&target),"Tray final handoff shifted/clipped the target");expect(!p.resizeMotion&&!p.ResizeBytes()&&p.visual.IsVisible()&&!p.resizeInputsBlocked,"Tray handoff lost its live frame");
            auto offset=p.visual.Offset();expect(std::abs(offset.x-(panel.left-host.left))<.1f&&std::abs(offset.y-(panel.top-host.top))<.1f,"Final raster uses stale envelope coordinates");
            com_ptr<IRawElementProviderSimple> provider;provider.attach(PopupProvider(p.life));auto fragment=provider.as<IRawElementProviderFragment>();UiaRect accessible{};check_hresult(fragment->get_BoundingRectangle(&accessible));expect(accessible.left==panel.left&&accessible.top==panel.top&&accessible.width==panel.right-panel.left&&accessible.height==panel.bottom-panel.top,"Tray UIA exposes the transparent host envelope");
            for(int i=0;i<static_cast<int>(p.rows.size());++i)if(!p.rows[i].offscreen&&p.rows[i].control==L"tray"){auto r=p.rows[i].rect;expect(p.Hit((r.left+r.right)/2+p.contentX,(r.top+r.bottom)/2+p.contentY)==i,"Fixed host changed tray input mapping");break;}
        }
        p.Hide(false);p.FinishHide();expect(!p.surface&&!p.ResizeBytes(),"Tray shutdown retained raster resources");
    }
    DestroyWindow(app.relay);app.relay=nullptr;
    std::ofstream(std::filesystem::path(output)/L"tray-host-trace.json")<<to_string(trace.Stringify());
    std::ofstream(std::filesystem::path(output)/L"checks.json")<<"{\"allPass\":true,\"checks\":"<<checks<<",\"images\":"<<images<<",\"hostSamples\":"<<trace.Size()<<",\"formalDesktopLoaded\":false,\"networkUsed\":false,\"realInputSent\":false}";return 0;
}
