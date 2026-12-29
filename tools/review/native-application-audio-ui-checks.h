#pragma once
inline int CheckApplicationAudioUi(std::wstring const &output){
    std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.synthetic=true;app.model.preferences=JsonObject{};
    int checks=0,images=0;auto expect=[&](bool ok,char const *why){if(!ok){std::ofstream(std::filesystem::path(output)/L"failure.txt")<<checks<<" "<<why;throw std::runtime_error(why);}++checks;};
    auto input=[&](wchar_t const *file){std::ifstream f(std::filesystem::path(output)/file);std::string text((std::istreambuf_iterator<char>(f)),{});return JsonObject::Parse(to_hstring(text));};
    auto source=input(L"music-sources.json"),targets=input(L"targets.json"),card=input(L"application-card.json");
    for(float dpi:{96.f,144.f,192.f})for(bool dark:{false,true}){
        Preview70Theme::systemDark=dark;
        NativePopup panel(app);panel.kind=L"@magic/media-popup";panel.width=480;panel.height=400;panel.dpi=dpi;panel.dark=dark;panel.generic=true;panel.materialPreview=true;
        panel.packet=JsonObject{};panel.packet.Insert(L"data",source);panel.BuildRows();panel.width=panel.MusicWidth();panel.height=panel.FunctionalHeight({0,0,2400,2160},dpi/96);panel.BuildRows();panel.token=L"owned-audio-source";
        expect(panel.hwnd==nullptr,"Offscreen check owns no HWND");
        int appCount=0;for(size_t i=0;i<panel.rows.size();++i){auto const &r=panel.rows[i];if(r.control!=L"music-app-source")continue;++appCount;
            expect(!r.offscreen&&r.rect.right>r.rect.left&&panel.Hit((r.rect.left+r.rect.right)/2,(r.rect.top+r.rect.bottom)/2)==static_cast<int>(i),"Actual application source has visible matching hit region");
            expect(i+1<panel.rows.size()&&panel.rows[i+1].control==L"music-pin"&&r.rect.right<=panel.rows[i+1].rect.left,"Independent pin action does not overlap source");
            expect(r.action==L"native-command"&&panel.rows[i+1].action==L"native-command","Actual rows retain native command routing");

        }expect(appCount>0,"Managed source fixture reaches actual native layout");
        auto suffix=(dark?L"dark-":L"light-")+std::to_wstring(static_cast<int>(dpi));
        AppearancePng(app.graphics,output+L"/audio-sources-"+suffix+L".png",panel.width,panel.height,dpi,[&](auto c){NativePaint p(c,app.graphics,dark);p.Fill({0,0,panel.width,panel.height},D2D1::ColorF(dark?0x243548:0x9ac9f3),0);panel.PaintPreview70(c);});++images;
        NativePopup target(app);target.kind=L"@magic/media-popup";target.width=360;target.height=460;target.dpi=dpi;target.dark=dark;target.generic=true;target.materialPreview=true;target.packet=JsonObject{};target.packet.Insert(L"data",targets);target.BuildRows();target.height=target.FunctionalHeight({0,0,2400,2160},dpi/96);target.BuildRows();
        expect(target.functionalSections.empty()&&target.functionalOverflow==0,"No device Output section or clipped pin rows");
        expect(!target.MusicView(),"Pin sheet uses real generic toggle panel, not media transport view");
        int toggles=0;for(auto const&r:target.rows)if(r.control==L"toggle"){++toggles;expect(r.rect.right>r.rect.left,"Independent target toggle is laid out");}expect(toggles==2,"Exactly separate Dock and card toggles");
        AppearancePng(app.graphics,output+L"/audio-targets-"+suffix+L".png",target.width,target.height,dpi,[&](auto c){NativePaint p(c,app.graphics,dark);p.Fill({0,0,target.width,target.height},D2D1::ColorF(dark?0x243548:0x9ac9f3),0);target.PaintPreview70(c);});++images;
        NativeShell shell(app,false);NativeBar bar(app,shell,L"owned",true);bar.iconSize=48;bar.width=48;bar.height=48;bar.settings=JsonObject{};bar.data=JsonObject{};PopupRow row;row.id=L"app";row.rect={0,0,48,48};bar.rows={row};
        auto entry=JsonObject::Parse(LR"({"id":"app","key":"app","type":"AppOrFile","label":"自有应用","applicationAudioActive":false})");bar.entries={entry};
        auto dock=[&](std::wstring name){AppearancePng(app.graphics,output+L"/"+name+suffix+L".png",48,48,dpi,[&](auto c){bar.PaintDockItem(c,0);});++images;};
        dock(L"dock-idle-");entry.Insert(L"applicationAudioActive",JsonValue::CreateBooleanValue(true));dock(L"dock-active-");
        auto bytes=[&](std::wstring name){std::ifstream f(std::filesystem::path(output)/(name+suffix+L".png"),std::ios::binary);return std::string((std::istreambuf_iterator<char>(f)),{});};
        expect(bytes(L"dock-idle-")!=bytes(L"dock-active-"),"Audio activity changes actual Dock pixels");
        entry.Insert(L"dockMedia",JsonObject{});dock(L"dock-smtc-");expect(bytes(L"dock-idle-")==bytes(L"dock-smtc-"),"Real SMTC suppresses the app-only badge");
        app.model.mediaData=card;Window window(app,L"owned");Tile tile;tile.card=JsonObject::Parse(LR"({"type":"system.media","rows":2,"cols":4})");
        expect(!NativeMediaPlaying(card)&&!NativeMediaSeekSupported(tile,card),"App-only card cannot invent playing or seek");
        AppearancePng(app.graphics,output+L"/audio-card-"+suffix+L".png",400,180,dpi,[&](auto c){NativePaint p(c,app.graphics,dark);p.Fill({0,0,400,180},p.theme.Surface(),16);PaintNativeMedia(window,p,tile,400,180,false);});++images;
    }
    JsonObject result;Put(result,L"checks",double(checks));Put(result,L"images",double(images));result.Insert(L"allPass",JsonValue::CreateBooleanValue(true));Put(result,L"scope",std::wstring(L"Actual native layout, hit geometry and painters with managed synthetic fixture; no application HWND created, no desktop switch, no input or media actions."));std::ofstream(std::filesystem::path(output)/L"report.json")<<to_string(result.Stringify());return 0;
}
