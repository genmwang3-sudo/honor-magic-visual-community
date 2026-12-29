#pragma once
// Actual native layouts/painters and gesture lifetimes, with owned packets only.
// Hidden fixture HWNDs never become desktop surfaces or invoke device commands.
inline int CheckPanelRedesign(std::wstring const &output){
    std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.synthetic=true;app.model.preferences=JsonObject::Parse(LR"JSON({"windowAnimations":true})JSON");app.model.saverKnown=true;app.model.saverActive=false;
    app.relay=CreateWindowExW(0,L"STATIC",L"Owned panel relay",0,0,0,0,0,HWND_MESSAGE,nullptr,GetModuleHandleW(nullptr),nullptr);
    int checks=0,images=0;size_t peak=0;
    auto expect=[&](bool pass,char const *why){if(!pass){std::ofstream(std::filesystem::path(output)/L"failure.txt")<<checks<<" "<<why;throw std::runtime_error(why);}++checks;};
    struct Pixels{UINT width=0,height=0;std::vector<BYTE> data;BYTE At(int x,int y,int channel)const{return data[(static_cast<size_t>(y)*width+x)*4+channel];}};
    auto read=[&](std::wstring const &file){Pixels p;com_ptr<IWICBitmapDecoder> decoder;check_hresult(app.graphics.wic->CreateDecoderFromFilename(file.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnLoad,decoder.put()));com_ptr<IWICBitmapFrameDecode> frame;check_hresult(decoder->GetFrame(0,frame.put()));check_hresult(frame->GetSize(&p.width,&p.height));com_ptr<IWICFormatConverter> convert;check_hresult(app.graphics.wic->CreateFormatConverter(convert.put()));check_hresult(convert->Initialize(frame.get(),GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom));p.data.resize(static_cast<size_t>(p.width)*p.height*4);check_hresult(convert->CopyPixels(nullptr,p.width*4,static_cast<UINT>(p.data.size()),p.data.data()));return p;};
    auto find=[&](NativePopup const&p,std::wstring const&id)->PopupRow const&{for(auto const&r:p.rows)if(r.id==id||r.key==id)return r;throw std::runtime_error("Missing panel operation");};
    auto fixture=[&](std::wstring const &name){
        JsonObject p;
        if(name.starts_with(L"bt"))p=CompactBluetoothPacket(8);
        else if(name.starts_with(L"wifi")){p=CompactWifiPacket();if(name==L"wifi-multiple"){
            auto rows=p.GetNamedObject(L"data").GetNamedArray(L"rows");for(auto suffix:{L"bb",L"cc"}){auto group=L"wifi-group:"+std::wstring(suffix);JsonObject r;Put(r,L"id",group);Put(r,L"networkGroup",group);Put(r,L"label",std::wstring(suffix)==L"bb"?L"家庭网络":L"访客 Wi-Fi");rows.Append(r);
                JsonObject action;Put(action,L"id",L"network:"+std::wstring(suffix));Put(action,L"networkGroup",group);Put(action,L"label",L"连接");rows.Append(action);}}}
        else if(name.starts_with(L"center"))p=JsonObject::Parse(LR"JSON({"data":{"rows":[{"id":"radio:WiFi","label":"无线网络","control":"toggle","value":1},{"id":"radio:Bluetooth","label":"蓝牙","control":"toggle","value":0},{"id":"night","label":"护眼模式","control":"toggle","value":1},{"id":"dark","label":"深色模式","control":"toggle","value":0},{"id":"brightness:one","label":"亮度","control":"range","value":0.84},{"id":"volume:one","label":"音量","control":"range","value":0.55},{"id":"mute:one","label":"静音","control":"toggle","value":0},{"id":"default:one","label":"扬声器 (Realtek Audio)","active":true,"detail":"当前输出设备"},{"id":"default:two","label":"蓝牙耳机"},{"id":"default:three","label":"显示器音频"},{"id":"power","label":"电量与性能"},{"id":"system-power","label":"电源"},{"id":"quick-settings","label":"系统设置"}]}})JSON");
        else if(name.starts_with(L"sound")){p=CompactSoundPacket();if(name==L"sound-basic"){JsonArray simple;for(auto const &value:p.GetNamedObject(L"data").GetNamedArray(L"rows")){auto id=Str(value.GetObject(),L"id");if(id==L"volume:microphone"||id==L"mute:microphone"||id.starts_with(L"session:")||id.starts_with(L"mute:session:"))continue;simple.Append(value);}p.GetNamedObject(L"data").Insert(L"rows",simple);}if(name==L"sound-mixer"){auto rows=p.GetNamedObject(L"data").GetNamedArray(L"rows");JsonObject track;Put(track,L"id",L"track:owned");Put(track,L"label",L"Native sound preview");Put(track,L"detail",L"Owned artist");rows.Append(track);for(auto action:{L"prev",L"play",L"next"}){JsonObject r;Put(r,L"id",L"player:owned:"+std::wstring(action));Put(r,L"label",std::wstring(action));rows.Append(r);}}}
        else if(name==L"battery")p=JsonObject::Parse(LR"JSON({"data":{"rows":[{"id":"power-status","label":"100%","detail":"已连接电源","batteryPercent":100,"acConnected":true},{"id":"power-mode","label":"Windows 电源模式","detail":"平衡"},{"id":"saver","label":"Windows 节电模式","detail":"已关闭"},{"id":"honor-mode","label":"荣耀性能模式","detail":"暂不可用","enabled":false},{"id":"battery:owned","label":"AP16L5J","detail":"电池健康度 84% · 循环次数 220","healthPercent":84,"cycleCount":220},{"id":"honor-manager","label":"荣耀电脑管家"},{"id":"quick-back","label":"快捷设置"},{"id":"system-power","label":"电源设置"}]}})JSON");
        else if(name==L"ime")p=JsonObject::Parse(LR"JSON({"data":{"layouts":[{"id":"zh","handle":"1","language":"简体中文（中国大陆）","name":"zh-CN","active":true},{"id":"en","handle":"2","language":"English (United States)","name":"en-US"}]}})JSON");
        else if(name==L"music")p=JsonObject::Parse(LR"JSON({"data":{"nativeMusicView":true,"rows":[{"id":"source:owned","label":"示例播放器","detail":"本地合成标题","control":"music-source","active":true}]}})JSON");
        else if(name.starts_with(L"user"))p=JsonObject::Parse(LR"JSON({"account":{"name":"DemoUser","honorSignedIn":true},"data":{}})JSON");
        else if(name.starts_with(L"notice"))p=JsonObject::Parse(LR"JSON({"data":{"rows":[{"id":"focus","label":"免打扰","active":false},{"id":"clear","label":"清除全部"},{"id":"notification:owned","label":"日历","detail":"项目评审\n请提前准备设计资料，长正文应当换行并完整显示。"},{"id":"dismiss:owned","label":"清除此通知"},{"id":"notification-settings","label":"通知设置"}]}})JSON");
        else {JsonObject data;JsonArray rows;for(int i=0;i<12;++i){JsonObject r;Put(r,L"id",L"tray:"+std::to_wstring(i));Put(r,L"label",L"应用 / App "+std::to_wstring(i));Put(r,L"control",L"tray");r.Insert(L"active",JsonValue::CreateBooleanValue(i%2==0));rows.Append(r);}data.Insert(L"rows",rows);p.Insert(L"data",data);}
        if(!p.HasKey(L"account"))p.Insert(L"account",JsonObject{});Put(p,L"token",L"owned-panel");JsonObject payload,position;Put(position,L"x",500.);Put(position,L"y",50.);payload.Insert(L"desiredPosition",position);Put(payload,L"alignX",L"Center");Put(payload,L"alignY",L"Start");p.Insert(L"payload",payload);return p;
    };
    auto configure=[&](NativePopup &p,std::wstring const &name){p.packet=fixture(name);p.kind=name.starts_with(L"bt")?L"@magic/bluetooth-popup":name.starts_with(L"wifi")?L"@magic/network-popup":name.starts_with(L"sound")||name==L"music"?L"@magic/media-popup":name==L"battery"||name.starts_with(L"center")?L"@magic/quick-settings":name==L"ime"?L"@magic/keyboard-selector":name.starts_with(L"user")?L"@magic/user-menu":name.starts_with(L"notice")?L"@magic/notifications":L"@magic/system-tray";p.generic=p.Data().HasKey(L"rows");p.width=name==L"battery"||name==L"ime"||name.starts_with(L"user")||name.starts_with(L"notice")?330.f:name.starts_with(L"tray")?NativePanelLayout::TrayWidth(name==L"tray-list"):name==L"music"?480.f:360.f;p.height=1100;p.caption=name.starts_with(L"bt")?L"蓝牙":name.starts_with(L"wifi")?L"网络":name.starts_with(L"sound")?L"声音":name==L"ime"?L"键盘布局":L"";p.trayList=name==L"tray-list";p.bluetoothExpanded=name==L"bt-expanded"?L"device:0":L"";p.networkExpanded=name==L"wifi-expanded"||name==L"wifi-multiple"?L"wifi-group:aa":L"";p.audioAdvanced=name==L"sound-mixer";p.quickDevices=name==L"center-devices";if(name==L"user-confirm"){p.armed=L"shutdown";p.armedUntil=GetTickCount64()+3000;}};
    std::vector<std::wstring> names{L"bt",L"bt-expanded",L"wifi",L"wifi-expanded",L"wifi-multiple",L"center",L"center-devices",L"sound",L"sound-basic",L"sound-mixer",L"battery",L"ime",L"notice",L"user",L"user-confirm",L"tray-grid",L"tray-list",L"music"};
    for(auto const &name:names)for(float dpi:{96.f,120.f,144.f,192.f,288.f})for(bool narrow:{false,true}){
        NativePopup p(app);configure(p,name);p.dpi=dpi;if(narrow)p.width=std::min(280.f,p.width);p.BuildRows();p.height=p.FunctionalHeight({0,0,4000,4000},dpi/96);p.BuildRows();
        std::set<std::wstring> ids;for(auto const &r:p.rows){expect(ids.insert(r.key).second,"Duplicate row identity");if(!r.offscreen){auto v=p.VisualRowBounds(static_cast<int>(&r-p.rows.data()));expect(v.right>v.left&&v.bottom>v.top,"Visible row has empty UIA/input rectangle");}}
        expect(p.MaterialRadius()==14,"Frame/backdrop/morph radius differs");
        if(name.starts_with(L"wifi")){
            auto const &footer=find(p,L"network-settings");expect(footer.rect.left==24&&footer.rect.right==p.width-24,"Network content/footer have asymmetric insets");
            float last=p.functionalTop;for(auto const &r:p.rows)if(r.rect.right>0&&!p.functionalPinned.contains(r.id))last=std::max(last,r.rect.bottom);
            expect(p.functionalExtent>=last,"Network footer clips placed content without scrolling");
            if(name==L"wifi-multiple"){auto a=find(p,L"wifi-group:bb").rect,b=find(p,L"wifi-group:cc").rect;expect(a.top>=find(p,L"network:one").rect.bottom+14&&b.top>=a.bottom+14,"Network groups lost their separator spacing");expect(p.functionalSections.size()==2,"Network groups have missing or duplicate dividers");}
        }
        if(name.starts_with(L"center")){
            expect(p.functionalPinned.contains(L"quick-settings")&&p.functionalPinned.contains(L"system-power"),"Control center lost its pinned footer actions");
            auto const &first=find(p,name==L"center-devices"?L"default:one":L"radio:WiFi");expect(first.rect.left==24,"Control center content does not align with the shared inset");
            for(size_t i=1;i<p.functionalFrames.size();++i)expect(p.functionalFrames[i].rect.top>p.functionalFrames[i-1].rect.bottom,"Control center dividers intersect their content");
            if(name==L"center"){auto const &wifi=find(p,L"radio:WiFi"),&bt=find(p,L"radio:Bluetooth"),&eye=find(p,L"night"),&dark=find(p,L"dark");expect(wifi.rect.top==bt.rect.top&&bt.rect.top==eye.rect.top&&eye.rect.top==dark.rect.top&&wifi.rect.right<bt.rect.left&&bt.rect.right<eye.rect.left&&eye.rect.right<dark.rect.left,"Control-center shortcuts wrapped or overlap");
                auto mute=find(p,L"mute:one").rect,track=p.RangeTrack(find(p,L"volume:one"));expect(std::abs(mute.top+mute.bottom-track.top-track.bottom)<.001f,"Volume icon is not vertically centered on the slider");
                for(auto id:{L"radio:WiFi",L"radio:Bluetooth",L"night",L"dark"}){auto const &r=find(p,id);expect(NativeNoticeHeight(app.graphics,r.label,r.rect.right-r.rect.left-4,NativePanelType::Body,500)<=r.rect.bottom-r.rect.top-44+.01f,"Shortcut label clips instead of wrapping at narrow widths");}}
        }
        if(name.starts_with(L"bt")){expect(find(p,L"bt-settings").rect.bottom==p.height-18&&find(p,L"bt-find").rect.bottom==p.height-58,"Bluetooth footer actions overlap the body");expect(find(p,L"bt-discover").rect.right-find(p,L"bt-discover").rect.left==24,"Refresh takes a full row");}
        if(name.starts_with(L"sound")){
            if(name!=L"sound-basic")expect(find(p,L"default:three").rect.bottom<find(p,L"@layout:audio-advanced").rect.top,"Mixer precedes output devices");
            expect(find(p,L"audio-settings").rect.top>p.functionalBottom,"Sound settings overlaps content");float last=p.functionalTop;
            // A high-DPI viewport can legitimately scroll a following section
            // out of view. Test the full laid-out body, excluding hidden rows
            // at negative coordinates, rather than just its visible subset.
            for(auto const &r:p.rows)if(r.rect.right>0&&!p.functionalPinned.contains(r.id))last=std::max(last,r.rect.bottom);
            expect(p.functionalExtent>=last,"Sound extent omits a placed control");if(p.functionalOverflow<.5f)expect(find(p,L"default:three").rect.bottom<=p.functionalBottom,"Sound footer clips the final output device without enabling scrolling");
            for(auto const &s:p.functionalSections)if(s.label.empty())expect(s.rect.top<=last,"Sound preferences have duplicate trailing separators");
        }
        if(name==L"battery"){expect(find(p,L"quick-back").offscreen&&find(p,L"system-power").offscreen,"Removed power footer is still visible");auto r=find(p,L"honor-manager").rect;expect(r.left==24&&r.right==p.width-24,"PC Manager does not fill the content width");expect(p.functionalFrames.size()==4,"Power sections no longer include the manager separator");}
        if(name==L"ime"){expect(std::count_if(p.rows.begin(),p.rows.end(),[](auto const&r){return r.action==L"keyboard-select"&&!r.offscreen;})==2,"Input layout clipped a language above its footer");expect(find(p,L"settings").rect.top-7>p.rows[1].rect.bottom,"Keyboard footer separator intersects a language row");}
        if(p.DividerPanel()){
            int i=0;while(i<static_cast<int>(p.rows.size())&&(!p.rows[i].enabled||p.rows[i].offscreen||p.rows[i].control==L"label"))++i;
            expect(i<static_cast<int>(p.rows.size()),"Flat panel has no testable control");p.popupRoot=app.graphics.compositor.CreateContainerVisual();p.interactionPoint={p.rows[i].rect.left+5,p.rows[i].rect.top+10};p.SyncInteraction(i);
            expect(p.interactionVisual.root&&!p.interactionVisual.rim.IsVisible()&&!p.interactionVisual.light.IsVisible()&&p.interactionVisual.geometry.CornerRadius().x==0,"Flat panel hover restored a rounded outline or light");
            p.interactionVisual.Release(p.popupRoot);expect(p.popupRoot.Children().Count()==0,"Flat hover graph survived release");
        }
        if(name.starts_with(L"tray")){
            expect(p.TrayCount()==12,"Layout controls entered tray app identities");
            for(auto action:{L"tray-anchor-edit",L"tray-grid",L"tray-list"})
                expect(std::count_if(p.rows.begin(),p.rows.end(),[&](auto const&r){return r.action==action&&r.control!=L"tray"&&!r.offscreen;})==1,
                    "Tray header control is missing, duplicated or counted as an app");
            expect(p.rows.size()==15,"Tray panel added an unexpected control");
            for(auto const&r:p.rows)if(r.control==L"tray")expect(r.rect.right<=p.width-22,"Tray app leaves the frame");
        }
        if(name==L"user"){expect(p.functionalFrames.size()==4,"User actions lost their semantic groups");auto signedIn=p.UserMenuHeight();p.packet.GetNamedObject(L"account").Insert(L"honorSignedIn",JsonValue::CreateBooleanValue(false));p.BuildRows();expect(p.UserMenuHeight()==signedIn-34,"Signed-out account retains its row height");}
    }
    for(auto const&name:names)for(int theme=0;theme<4;++theme){
        if(theme==3&&name!=L"ime"&&!name.starts_with(L"sound")&&!name.starts_with(L"wifi")&&!name.starts_with(L"center")&&name!=L"battery"&&name!=L"music"&&name!=L"user-confirm")continue;
        NativePopup p(app);configure(p,name);p.dark=theme==1||theme==3;p.dpi=192;p.materialPreview=true;p.BuildRows();p.height=p.FunctionalHeight({0,0,4000,4000},2);p.BuildRows();auto bg=D2D1::ColorF(theme==1?0x30343d:theme==2?0xe5e5e5:0x6daee2);
        app.graphics.panelShadowMasks.clear();app.graphics.panelShadowMaskBytes=0;auto file=output+L"/"+name+L"-"+std::to_wstring(theme)+L".png";
        AppearancePng(app.graphics,file,p.width,p.height,192,[&](auto c){NativePaint paint(c,app.graphics,p.dark);paint.Fill({0,0,p.width,p.height},bg,0);p.PaintPreview70(c);});++images;
        if(theme<2&&(name==L"wifi"||name==L"bt"||name==L"user"||name==L"notice")){
            auto const &target=find(p,name==L"wifi"?L"wifi-group:aa":name==L"bt"?L"device:0":name==L"user"?L"settings":L"notification:owned");
            int index=static_cast<int>(&target-p.rows.data());auto hover=p.InteractionRegion(index).Visible();p.hover=index;
            auto hovered=output+L"/"+name+L"-hover-"+std::to_wstring(theme)+L".png";
            AppearancePng(app.graphics,hovered,p.width,p.height,192,[&](auto c){NativePaint paint(c,app.graphics,p.dark);paint.Fill({0,0,p.width,p.height},bg,0);p.PaintPreview70(c);});++images;
            auto idle=read(file),active=read(hovered);int x=static_cast<int>((hover.left+2)*2),y=static_cast<int>((hover.top+2)*2);
            expect(idle.At(x,y,0)!=active.At(x,y,0),"Compact row lost its flat corner hover fill");
        }
        NativePanelShadow::Atlas atlas{p.MaterialRadius(),2};expect(app.graphics.panelShadowMasks.size()==1&&app.graphics.panelShadowMasks.contains(atlas.Key(p.dark)),"Panel shadow and material do not share the same rounded boundary");
        if(name==L"center"||name==L"user-confirm"){
            auto pixels=read(file);struct Ink{int top=INT_MAX,bottom=-1,count=0;float Center()const{return (top+bottom)/2.f;}};
            auto ink=[&](D2D1_RECT_F rect,bool danger=false){Ink result;for(int y=static_cast<int>(std::ceil(rect.top*2));y<static_cast<int>(rect.bottom*2);++y)for(int x=static_cast<int>(std::ceil(rect.left*2));x<static_cast<int>(rect.right*2);++x){bool visible=false;
                if(danger)visible=pixels.At(x,y,2)>pixels.At(x,y,1)+20&&pixels.At(x,y,2)>pixels.At(x,y,0)+10;
                else for(int channel=0;channel<3;++channel)visible|=std::abs(pixels.At(x,y,channel)-pixels.At(32,y,channel))>12;
                if(visible){result.top=std::min(result.top,y);result.bottom=std::max(result.bottom,y);++result.count;}}return result;};
            if(name==L"center")for(auto id:{L"brightness:one",L"volume:one"}){auto const &r=find(p,id);auto track=p.RangeTrack(r);float cy=(track.top+track.bottom)/2;auto glyph=ink({r.rect.left+11,cy-10,r.rect.left+31,cy+10}),number=ink({r.rect.right-40,cy-14,r.rect.right,cy+14});
                expect(glyph.count>15,"Brightness/volume glyph is missing when both devices have the same ID suffix");expect(number.count>15&&std::abs(number.Center()-cy*2)<=3.5f,"Slider percentage is not vertically centered on its track");expect(std::abs(glyph.Center()-cy*2)<=2,"Slider icon is not vertically centered on its track");}
            else{auto const &r=find(p,L"shutdown");auto hint=p.ConfirmationBounds(r);auto label=ink({r.rect.left+36,r.rect.top,hint.left-8,r.rect.bottom},true),message=ink(hint,true),glyph=ink({r.rect.left+6,r.rect.top,r.rect.left+22,r.rect.bottom},true);
                expect(label.count>15&&message.count>15&&glyph.count>15,"Shutdown confirmation lost its label, countdown or icon");expect(std::abs(label.Center()-message.Center())<=2,"Shutdown label and confirmation hint have different text centers");expect(std::abs(label.Center()-glyph.Center())<=3,"Shutdown icon and text are vertically misaligned");}
        }
        if(p.DividerPanel()){
            auto pixels=read(file);auto equal=[&](float x,float y,float bx,float by){for(int channel=0;channel<4;++channel)expect(pixels.At(static_cast<int>(x*2),static_cast<int>(y*2),channel)==pixels.At(static_cast<int>(bx*2),static_cast<int>(by*2),channel),"Flat panel regained an internal rounded frame or fill");};
            auto line=[&](float y){int x=static_cast<int>(p.width),py=static_cast<int>(y*2);bool present=false;for(int dy=-1;dy<=1;++dy)for(int channel=0;channel<3;++channel)present|=pixels.At(x,py+dy,channel)!=pixels.At(x,py+5,channel);expect(present,"Expected panel separator is missing");};
            if(name==L"ime"){auto const &active=p.rows.front();equal(active.rect.left+1,active.rect.top+24,active.rect.left-2,active.rect.top+24);line(p.rows[1].rect.top-2.25f);auto const &footer=find(p,L"settings");line(footer.rect.top-7);}
            if(name.starts_with(L"sound")){auto const &active=find(p,L"default:one");float y=(active.rect.top+active.rect.bottom)/2;equal(active.rect.left+1,y,active.rect.left-2,y);auto const &footer=find(p,L"audio-settings");equal(p.width/2,footer.rect.top+1,p.width/2,footer.rect.top-2);line(footer.rect.top-7);}
            if(name==L"battery")for(size_t i=0;i<p.functionalFrames.size();++i){auto const &r=p.functionalFrames[i].rect;equal(p.width/2,r.top+1,p.width/2,r.top-2);if(i)line(r.top-4);}
            if(name.starts_with(L"wifi")){
                for(auto const &r:p.rows)if(!r.offscreen&&(r.id.starts_with(L"wifi-group:")||r.id.starts_with(L"network:")||r.id.starts_with(L"forget-network:")||r.id==L"network-settings"))equal((r.rect.left+r.rect.right)/2,r.rect.top+1,16,r.rect.top+1);
                auto const &selected=find(p,L"wifi-group:aa");equal(selected.rect.left+1,selected.rect.top+19,16,selected.rect.top+19);line(55);line(find(p,L"network-settings").rect.top-7);
                for(auto const &s:p.functionalSections)if(s.rect.top>=p.functionalTop&&s.rect.top<p.functionalBottom)line(s.rect.top);
            }
            if(name.starts_with(L"center")){
                for(size_t i=0;i<p.functionalFrames.size();++i){auto const &r=p.functionalFrames[i].rect;if(r.top>=p.functionalTop&&r.top+1<p.functionalBottom)equal(p.width/2,r.top+1,16,r.top+1);
                    if(i){float y=(p.functionalFrames[i-1].rect.bottom+r.top)/2;if(y>=p.functionalTop&&y<p.functionalBottom)line(y);}}
                line(find(p,L"quick-settings").rect.top-7);
                auto const &active=find(p,name==L"center"?L"radio:WiFi":L"default:one");float x=name==L"center"?(active.rect.left+active.rect.right)/2:active.rect.left+18,y=name==L"center"?active.rect.top+22:(active.rect.top+active.rect.bottom)/2;
                expect(pixels.At(static_cast<int>((x+10)*2),static_cast<int>(y*2),0)>pixels.At(static_cast<int>((x+10)*2),static_cast<int>(y*2),2)+50,"Flat control center lost its blue active-device indicator");
            }
        }
    }
    // Same identity moves between grid/list slots; finite composition-only
    // rasters are released even on interruption, cancellation or power downgrade.
    for(float dpi:{96.f,192.f,288.f})for(bool list:{false,true}){
        NativePopup p(app);configure(p,list?L"tray-grid":L"tray-list");p.token=L"owned-panel";p.dpi=dpi;p.BuildRows();p.height=p.FunctionalHeight({0,0,4000,4000},dpi/96);p.BuildRows();float unit=dpi/96;
        p.hwnd=CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP,L"STATIC",L"Owned hidden panel",WS_POPUP,-30000,-30000,static_cast<int>(p.width*unit),static_cast<int>(p.height*unit),nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);p.popupRoot=app.graphics.compositor.CreateContainerVisual();p.visual=app.graphics.compositor.CreateSpriteVisual();p.popupRoot.Children().InsertAtTop(p.visual);p.visible=true;p.resizePainting=true;p.Draw();
        auto old=p.surface;auto oldBytes=p.surfaceBytes;auto oldRows=p.rows;float oldWidth=p.width,oldHeight=p.height;bool oldList=p.trayList;RECT before{};GetWindowRect(p.hwnd,&before);p.trayList=list;p.width=NativePanelLayout::TrayWidth(list);p.BuildRows();p.height=p.FunctionalHeight({0,0,4000,4000},unit);p.BuildRows();RECT after{before.left,before.top,before.left+static_cast<LONG>(std::ceil(p.width*unit)),before.top+static_cast<LONG>(std::ceil(p.height*unit))};NativePopupResize::PlaceFinal(p,after);p.surface=nullptr;p.surfaceBytes=0;p.Draw();p.resizePainting=false;
        auto motion=std::make_shared<NativePopupResize>();motion->Start(p,before,after,old,oldBytes,oldHeight,oldWidth,oldRows,oldList);p.resizeMotion=motion;p.resizeInputsBlocked=true;
        size_t retained=0;for(auto const&r:p.rows)if(r.control==L"tray"&&!r.offscreen&&std::any_of(oldRows.begin(),oldRows.end(),[&](auto const&o){return o.id==r.id&&o.control==L"tray"&&!o.offscreen;}))++retained;expect(motion->duration<=250&&motion->icons.size()==retained,"Tray morph lost visible retained identities or duration");expect(motion->previous.Scale().x==1&&motion->next.Scale().y==1,"Panel labels stretch during layout morph");expect(p.ResizeBytes()+p.surfaceBytes<=8*1024*1024,"Panel animation exceeded the raster budget");peak=std::max(peak,p.ResizeBytes()+p.surfaceBytes);expect(!IsWindowVisible(p.hwnd),"Fixture became visible");{NativeRenderScope drawing(app.relay);p.FinishResize();expect(p.resizeMotion&&p.ResizeBytes()>0&&!p.visual.IsVisible(),"Reentrant completion exposed the incomplete final foreground");}p.FinishResize();expect(!p.ResizeBytes()&&!p.resizeInputsBlocked&&p.popupRoot.Children().Count()==(p.materialVisual?2u:1u),"Completed morph retained surfaces/inputs");p.FinishHide();DestroyWindow(p.hwnd);p.hwnd=nullptr;
    }

    // Wi-Fi actions are one horizontal strip, with their original command IDs.
    // Exercise more than the usual connect/disconnect + forget pair as well.
    for(float width:{280.f,360.f})for(int count:{1,2,3,4,6}){
        NativePopup p(app);configure(p,L"wifi-expanded");p.width=width;p.height=600;auto data=p.Data();JsonArray rows;
        auto offered=data.GetNamedArray(L"rows");for(int i=0;i<4;++i)rows.Append(offered.GetAt(i));
        for(int i=0;i<count;++i){JsonObject action;Put(action,L"id",L"network:owned-"+std::to_wstring(i));Put(action,L"label",L"连接配置 "+std::to_wstring(i));Put(action,L"networkGroup",L"wifi-group:aa");rows.Append(action);}rows.Append(offered.GetAt(6));data.Insert(L"rows",rows);p.BuildRows();
        float top=-1,last=22;for(int i=0;i<count;++i){auto id=L"network:owned-"+std::to_wstring(i);auto const&r=find(p,id);if(top<0)top=r.rect.top;
            expect(r.rect.top==top&&r.rect.bottom==top+30,"Wi-Fi actions wrapped onto different rows");expect(std::abs(r.rect.top-find(p,L"wifi-group:aa").rect.bottom-NativePanelLayout::ActionGap)<.001f,"Wi-Fi action strip has no consistent gap below its network");expect(r.rect.left>=last&&r.rect.right<=width-22+.001f,"Wi-Fi actions overlap or leave the content width");last=r.rect.right;
            int hit=p.Hit((r.rect.left+r.rect.right)/2,(r.rect.top+r.rect.bottom)/2);expect(hit>=0&&p.rows[hit].id==id,"Horizontal Wi-Fi action lost its authenticated hit target");}
        auto sequence=app.nextId;p.Activate(static_cast<int>(&find(p,L"wifi-group:aa")-p.rows.data()));expect(app.nextId==sequence&&find(p,L"network:owned-0").offscreen,"Wi-Fi disclosure issued a command or failed to hide its action row");
    }
    // One concentric construction is used at all eight supported DPI scales.
    // Inspect the actual native and Composition geometry, then export alpha-only
    // stroke samples so antialiasing can be assessed independently of body tint.
    for(float dpi:{96.f,120.f,144.f,168.f,192.f,216.f,240.f,288.f})for(int style=0;style<3;++style){
        float scale=dpi/96,radius=style==0?14.f:style==1?10.f:9.5f;D2D1_RECT_F bounds{12,12,168,88};
        for(float inset:{-.25f,.25f,.75f}){auto r=NativeContour::Inset(bounds,radius,inset);
            expect(std::abs(r.rect.left+r.radiusX-(bounds.left+radius))<.0001f&&std::abs(r.rect.top+r.radiusY-(bounds.top+radius))<.0001f,"Corner arcs do not share a centre");
            expect(std::abs((r.rect.left-bounds.left)-(radius-r.radiusX))<.0001f,"Curved inset differs from straight inset");}
        auto kind=style==0?NativeContour::Kind::Surface:style==1?NativeContour::Kind::Inner:NativeContour::Kind::Selection;
        auto file=output+L"/border-"+std::to_wstring(style)+L"-"+std::to_wstring(static_cast<int>(dpi))+L".png";
        AppearancePng(app.graphics,file,180,100,dpi,[&](auto c){c->Clear(D2D1::ColorF(0,0));c->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);NativeContour::Draw(c,bounds,radius,kind);expect(c->GetAntialiasMode()==D2D1_ANTIALIAS_MODE_ALIASED,"Contour leaked its antialiasing state");});++images;
        auto root=app.graphics.compositor.CreateContainerVisual();NativeMorphFrame frame;frame.Create(app.graphics,root,{180*scale,100*scale},{180*scale,100*scale},radius*scale,D2D1::ColorF(0xffffff,.8f),false,app.graphics.compositor.CreateColorBrush({255,0,0,0}),scale);
        expect(std::abs(frame.outer.Offset().x+frame.outer.CornerRadius().x-radius*scale)<.0001f&&std::abs(frame.fringe.Offset().x+frame.fringe.CornerRadius().x-radius*scale)<.0001f,"Animated border uses a different corner centre");
        expect(!frame.root.Clip()&&frame.backdrop.Clip()&&frame.content.Clip()&&frame.rim.Shapes().Size()==3&&std::abs(frame.rim.Shapes().GetAt(2).as<CompositionSpriteShape>().StrokeThickness()-scale)<.0001f,"Animated contour has a seam or lost its separate content crop");frame.Release();
        NativeHoverVisual hover;hover.Sync(app.graphics.compositor,root,NativeRegion({0,0,180,100},{0,0,180,100},radius),{20,20},scale,false,false);
        expect(std::abs(hover.edgeGeometry.Offset().x+hover.edgeGeometry.CornerRadius().x-radius*scale)<.0001f,"Hover border uses a different corner centre");
        expect(!hover.root.Clip()&&hover.film.Clip()&&hover.light.Clip()&&hover.rim.Shapes().Size()==1,"Hover contour has a seam or a second edge clip");hover.Release(root);expect(root.Children().Count()==0,"Contour check retained its composition graph");
    }
    for(bool dark:{false,true}){auto theme=Preview70Theme{dark};auto stops=theme.Contour();for(auto const &v:stops)expect(std::abs(v.color.a-stops.front().color.a)<.001f,"Direction-dependent top highlight returned");expect(theme.Material(NativeMaterial::Menu,false).a==1,"Saver lost opaque material");}
    for(auto key:{L"Speaker",L"SpeakerMute",L"Microphone",L"WiFi4",L"Bluetooth",L"TbBluetooth",L"BsMouse",L"BsKeyboard",L"IoHeadset",L"IoPhonePortraitOutline",L"FaComputer",L"grid",L"list",L"battery-low",L"gauge",L"app-window"})expect(NativeLucideAssets::Svg.contains(NativePanelIcons::Key(key)),"Panel icon is missing from the embedded set");
    // Production Show/replace path, with the explicit synthetic+measurement
    // guard keeping every test HWND hidden and never taking the user's focus.
    {NativePopup p(app);int serial=0;std::shared_ptr<PopupLife> previousLife;
        for(auto name:{L"bt",L"wifi",L"sound",L"battery",L"notice",L"user",L"ime",L"bt"}){
            NativePopup probe(app);configure(probe,name);auto packet=probe.packet;Put(packet,L"kind",probe.kind);Put(packet,L"token",L"panel-switch:"+std::to_wstring(serial++));packet.GetNamedObject(L"data").Insert(L"measurement",JsonValue::CreateBooleanValue(true));
            previousLife=p.life;auto oldPacket=p.packet;p.Show(packet);p.ResetPanelMotion();if(previousLife)expect(!previousLife->owner,"Old authenticated UIA/command owner survived panel replacement");expect(!p.resizeMotion,"Prototype panel-to-panel resize/translation returned");expect(p.popupRoot.Offset().x==0&&p.popupRoot.Offset().y==0,"Panel replacement inherits a lateral offset");auto token=p.token;if(oldPacket)p.Update(oldPacket);expect(p.token==token,"Expired update changed the replacement panel");
            expect(!IsWindowVisible(p.hwnd),"Panel switch fixture became visible");expect(!p.ResizeBytes()&&!p.resizeInputsBlocked,"Panel switch did not release its transient resources");
        }
        p.Hide(false);p.FinishHide();expect(!p.surface&&!p.ResizeBytes(),"Hidden replacement panel retained surfaces");}
    DestroyWindow(app.relay);app.relay=nullptr;
    std::ofstream(std::filesystem::path(output)/L"checks.json")<<"{\"allPass\":true,\"checks\":"<<checks<<",\"images\":"<<images<<",\"peakTemporaryRasterBytes\":"<<peak<<",\"visibleWindowsCreated\":false,\"deviceCommandsExecuted\":false,\"formalDesktopLoaded\":false}";return 0;
}
