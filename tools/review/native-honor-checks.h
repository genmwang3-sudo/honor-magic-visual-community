#pragma once
// Developer-only offscreen checks, never called from the production message loop.
inline int CheckHonorIcons(App &app,NativeShell &shell){
    int count=0;auto expect=[&](bool ok,char const *message){if(!ok)throw std::runtime_error(message);++count;};
    auto item=JsonObject::Parse(LR"({"type":"AppOrFile","path":"C:/Apps/msedge.exe","icon":"native:application"})");
    auto white=HonorAppFile(item,L"honor-white"),clear=HonorAppFile(item,L"honor-translucent");
    expect(!white.empty()&&white!=clear,"Known app did not select distinct official variants");
    Put(item,L"path",std::wstring(L"C:/Apps/msedge-helper.exe"));expect(HonorApplication(item)==nullptr,"Partial executable falsely matched an app");
    Put(item,L"path",std::wstring(L"C:/Documents/msedge.txt"));expect(HonorApplication(item)==nullptr,"Document falsely matched an app");
    Put(item,L"path",std::wstring(L"C:/Links/Microsoft Edge.lnk"));expect(HonorApplication(item)==nullptr,"Shortcut filename was trusted as executable identity");
    Put(item,L"iconExecutable",std::wstring(L"C:/Apps/msedge.exe"));expect(HonorApplication(item)!=nullptr,"Resolved shortcut did not reuse executable catalog");
    Put(item,L"icon",std::wstring(L"C:/Owned/custom.png"));expect(HonorApplication(item)==nullptr,"Custom icon lost priority");
    Put(item,L"icon",std::wstring(L"native:application"));item.Remove(L"iconExecutable");Put(item,L"path",std::wstring(L"C:/Apps/Code.exe"));expect(HonorAppFile(item,L"honor-white")!=HonorAppFile(item,L"honor-translucent"),"Code/vscode cross-set pairing failed");
    Put(item,L"path",std::wstring(L"C:/Apps/Unknown.exe"));Put(item,L"label",std::wstring(L"ChatGPT"));expect(HonorApplication(item)==nullptr,"Window title spoofed application identity");
    Tile desktopApp;desktopApp.target=L"C:/Links/Renamed app.lnk";desktopApp.iconExecutable=L"C:/Apps/msedge.exe";expect(HonorDesktopFile(desktopApp,L"honor-white",false)==white,"Desktop app did not reuse white catalog");
    expect(HonorDesktopFile(desktopApp,L"honor-translucent",false)==clear,"Desktop app did not follow selected scheme");
    desktopApp.isFolder=true;expect(HonorDesktopFile(desktopApp,L"honor-white",false).empty(),"Ordinary folder icon was overwritten");
    expect(!HonorApplicationPath(L"C:/Apps/Q-Q.exe"),"Punctuation in an executable was ignored");
    auto explorer=HonorApplicationPath(L"aumid:Microsoft.Windows.Explorer");
    expect(explorer&&explorer==HonorApplicationPath(L"C:/Windows/explorer.exe"),"Explorer shortcut and app ID selected different icons");
    auto codex=HonorApplicationPath(L"aumid:OpenAI.Codex_2p2nqsd0c76g0!App");
    expect(codex&&codex==HonorApplicationPath(L"ChatGPT.exe"),"Known desktop identity did not use the existing artwork");
    Put(item,L"iconIdentity",std::wstring(L"aumid:Fixture.Web!App"));Put(item,L"iconExecutable",std::wstring(L"msedge.exe"));
    expect(!HonorApplication(item),"Web app borrowed its browser's icon despite explicit identity");
    Put(item,L"iconIdentity",std::wstring());Put(item,L"iconExecutable",std::wstring(L"steam:730"));
    expect(HonorApplication(item)&&HonorApplication(item)==HonorApplicationPath(L"cs2.exe"),
        "An async Steam shortcut identity did not retain its catalog artwork");
    Tile computer;computer.target=L"::{20D04FE0-3AEA-1069-A2D8-08002B30309D}";computer.isVirtual=true;
    auto startComputer=HonorApplicationPath(L"aumid:"+computer.target);
    for(auto scheme:{L"honor-white",L"honor-translucent"})
        expect(HonorDesktopFile(computer,scheme,false)==HonorSelectedAppFile(startComputer,scheme)&&
            !HonorDesktopFile(computer,scheme,false).empty(),"Start and desktop used different This PC assets");
    std::set<std::wstring> reused;
    for(auto const &asset:HonorAppAssets){
        if(std::wstring_view(asset.white)!=asset.translucent||!reused.insert(asset.white).second)continue;
        bool nativeWhite=std::wstring_view(asset.white).starts_with(L"library/DockIcon-白底/");
        expect(HonorSelectedAppFile(&asset,nativeWhite?L"honor-white":L"honor-translucent")==asset.white,"Available source variant disappeared");
        bool canConvert=nativeWhite&&HonorWhitePlateFallback(asset.white);
        expect(HonorSelectedAppFile(&asset,nativeWhite?L"honor-translucent":L"honor-white").empty()!=canConvert,
            "A missing variant silently used the wrong backplate");
    }
    Tile recycle;recycle.isVirtual=true;recycle.target=L"::{645FF040-5081-101B-9F08-00AA002F954E}";expect(HonorDesktopFile(recycle,L"honor-white",false)!=HonorDesktopFile(recycle,L"honor-white",true),"Recycle full/empty state lost");
    JsonObject module;Put(module,L"nativeModule",std::wstring(L"magic.battery"));
    for(int percent:{0,1,10,11,99,100})for(int ac:{0,1}){Put(module,L"batteryPercent",static_cast<double>(percent));Put(module,L"acLineStatus",static_cast<double>(ac));auto name=HonorModuleGlyph(module);expect(std::any_of(std::begin(HonorSvgAssets),std::end(HonorSvgAssets),[&](auto const &asset){return name==asset.name;}),"Battery state has no official resource");}
    Put(module,L"nativeModule",std::wstring(L"magic.audio"));module.Insert(L"dockMuted",JsonValue::CreateBooleanValue(true));expect(HonorModuleGlyph(module)==L"Honor:SpeakerMute","Mute icon does not reflect audio state");
    module.Insert(L"dockMuted",JsonValue::CreateBooleanValue(false));for(double volume:{0.,.01,.4,.9,1.}){Put(module,L"dockVolume",volume);expect(HonorModuleGlyph(module).starts_with(L"Honor:Speaker"),"Volume level missing");}
    Put(module,L"nativeModule",std::wstring(L"magic.bluetooth"));module.Insert(L"bluetoothOn",JsonValue::CreateBooleanValue(false));expect(HonorModuleGlyph(module)==L"Honor:BluetoothOff","Bluetooth off missing");
    module.Insert(L"bluetoothOn",JsonValue::CreateBooleanValue(true));expect(HonorModuleGlyph(module)==L"Honor:Bluetooth","Bluetooth on missing");
    Put(module,L"nativeModule",std::wstring(L"magic.network"));module.Insert(L"dockOnline",JsonValue::CreateBooleanValue(true));module.Insert(L"dockWifi",JsonValue::CreateBooleanValue(true));
    for(int signal:{1,25,26,50,51,75,76,100}){Put(module,L"wifiSignal",static_cast<double>(signal));expect(HonorModuleGlyph(module)==L"Honor:WiFi"+std::to_wstring((signal+24)/25),"WiFi strength boundary differs");}
    NativeToolbarSvg svg;
    auto output=app.model.fixtureRoot; // Set below by the gallery caller.
    unsigned long long begin=app.honor.decodes;size_t peak=0;
    AppearancePng(app.graphics,output+L"/honor-assets-check.png",640,360,192,[&](ID2D1DeviceContext *c){
        c->Clear(D2D1::ColorF(.5f,.5f,.5f));
        app.honor.Scheme(L"honor-white");expect(app.honor.Draw(app.graphics,c,white,{4,4,68,68}),"Official PNG decode failed");
        auto decoded=app.honor.decodes;expect(app.honor.Draw(app.graphics,c,white,{72,4,136,68})&&app.honor.decodes==decoded,"Repeated draw decoded the same PNG");
        app.honor.Scheme(L"honor-translucent");expect(app.honor.bytes==0&&app.honor.entries.empty(),"Scheme switch retained old bitmap allocation");
        expect(app.honor.Draw(app.graphics,c,clear,{140,4,204,68}),"Translucent PNG decode failed");
        expect(!app.honor.Draw(app.graphics,c,L"../outside.png",{0,0,40,40}),"Decoder accepted escaped path");
        int index=0;for(auto name:{L"Bluetooth",L"BluetoothOff",L"WiFi1",L"WiFi2",L"WiFi3",L"WiFi4",L"WiFiOff",L"Speaker0",L"Speaker1",L"Speaker2",L"Speaker3",L"SpeakerMute",L"Battery1",L"Battery10",L"BatteryAC1",L"BatteryAC10",L"Account",L"controlCenter",L"tray",L"keyboard",L"clock1",L"nonotify",L"havenotify",L"start-menu"}){
            float x=8.f+(index%12)*50,y=88.f+(index/12)*54;++index;
            expect(svg.Draw(c,L"Honor:"+std::wstring(name),{x,y,x+32,y+32},D2D1::ColorF(0xffffff)),"Official SVG unavailable in actual D2D parser");
        }
        // Cache pressure: both variants, many files, multiple raster sizes.
        for(auto const &asset:HonorAppAssets){expect(app.honor.Draw(app.graphics,c,asset.translucent,{0,220,256,360}),"Catalog PNG missing or invalid");peak=std::max(peak,app.honor.bytes);expect(app.honor.entries.size()<=48&&app.honor.bytes<=4*1024*1024,"Honor bitmap cache exceeded budget");}
        app.honor.Clear();svg.documents.clear();expect(app.honor.bytes==0&&app.honor.entries.empty()&&svg.documents.empty(),"Explicit release retained resources");
        for(int i=0;i<12;i++){app.honor.Scheme(i%2?L"honor-white":L"honor-translucent");expect(app.honor.Draw(app.graphics,c,i%2?white:clear,{300,220,348,268}),"Repeated scheme switch failed");app.honor.Clear();expect(app.honor.bytes==0,"Repeated scheme release leaked allocation");}
    });
    // In-memory copy of a Shell icon with the same sparse frame as the
    // reported 256 px Abaqus icon. Keep the fixture independent of Office/SIMULIA.
    constexpr UINT edge=256;
    std::vector<BYTE> rgba(edge*edge*4);
    for(UINT y=0;y<edge;++y)for(UINT x=0;x<edge;++x){
        size_t pixel=(y*edge+x)*4;
        if(x<3||y<3||x>=edge-3||y>=edge-3)rgba[pixel]=rgba[pixel+3]=77;
        if(x>=84&&x<172&&y>=80&&y<176){rgba[pixel]=230;rgba[pixel+1]=78;rgba[pixel+2]=24;rgba[pixel+3]=255;}
    }
    com_ptr<IWICBitmap> source;
    check_hresult(app.graphics.wic->CreateBitmapFromMemory(edge,edge,GUID_WICPixelFormat32bppPBGRA,edge*4,
        static_cast<UINT>(rgba.size()),rgba.data(),source.put()));
    UINT width=edge,height=edge;
    auto cropped=NativeIconContent(app.graphics.wic.get(),source.get(),width,height);
    expect(width==98&&height==98,"A sparse frame still made a Shell icon look undersized");
    auto preferences=app.model.preferences;
    app.model.preferences=JsonObject{};
    for(auto scheme:{L"honor-white",L"honor-translucent"})for(int dpi:{96,144,192}){
        Put(app.model.preferences,L"iconScheme",std::wstring(scheme));
        NativeBar dock(app,shell,L"honor-icon-owned",true);
        dock.settings=JsonObject{};dock.data=JsonObject{};dock.iconSize=48;
        NativePopup start(app);
        Window folder(app,L"honor-icon-owned");
        Tile qq;qq.key=L"owned:qq";qq.target=L"C:/Fixture/QQ.exe";
        Tile fallback;fallback.key=L"owned:fallback";fallback.target=L"C:/Fixture/fallback.exe";
        for(auto const &tile:{qq,fallback}){
            PopupRow row{};row.id=row.key=tile.key;row.rect={0,0,48,48};dock.rows.push_back(row);
            JsonObject entry;Put(entry,L"type",std::wstring(L"AppOrFile"));Put(entry,L"key",tile.key);
            Put(entry,L"iconIdentity",tile.target);dock.entries.push_back(entry);
        }
        start.resolvedExecutables[qq.key]=qq.target;
        auto path=output+L"/icon-frames-"+scheme+L"-"+std::to_wstring(dpi)+L".png";
        AppearancePng(app.graphics,path,120,184,static_cast<float>(dpi),[&](ID2D1DeviceContext *c){
            c->Clear(D2D1::ColorF(0,0.f));
            Icon icon;check_hresult(c->CreateBitmapFromWicBitmap(cropped.get(),nullptr,icon.bitmap.put()));
            icon.bytes=width*height*4;
            shell.icons[fallback.key]=icon;
            start.appearanceIcons.Store(fallback.key,icon);
            folder.icons[fallback.key]=icon;
            NativePaint p(c,app.graphics,false);
            for(int i=0;i<2;++i){
                float x=8.f+56*i;
                auto const &tile=i==0?qq:fallback;
                c->SetTransform(D2D1::Matrix3x2F::Translation(x,8));
                dock.PaintDockItem(c,i);
                c->SetTransform(D2D1::Matrix3x2F::Identity());
                start.PaintAppsIcon(p,dock.rows[i],{x,64,x+48,112},false,p.theme.Ink());
                folder.PaintFolderMember(p,tile,{x,120,x+48,168},scheme);
            }
        });
        shell.icons.erase(fallback.key);
    }
    app.model.preferences=preferences;
    app.honor.Clear();
    JsonObject metrics;metrics.Insert(L"allPass",JsonValue::CreateBooleanValue(true));Put(metrics,L"checks",count);Put(metrics,L"crossSchemeEntries",static_cast<double>(reused.size()));Put(metrics,L"decodedPngs",static_cast<double>(app.honor.decodes-begin));Put(metrics,L"peakCacheBytes",static_cast<double>(peak));Put(metrics,L"releasedBytes",static_cast<double>(app.honor.bytes));metrics.Insert(L"desktopActivated",JsonValue::CreateBooleanValue(false));
    std::ofstream report{std::filesystem::path(output+L"/honor-icon-checks.json")};report<<to_string(metrics.Stringify());
    return count;
}
