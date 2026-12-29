#pragma once
inline int CheckMusicApplicationAudio(std::wstring const &output){
    App app;app.graphics.Start();app.model.synthetic=true;app.model.preferences=JsonObject{};int checks=0,images=0;
    auto expect=[&](bool value,char const *why){if(!value){std::ofstream(std::filesystem::path(output)/L"failure.txt")<<checks<<" "<<why;throw std::runtime_error(why);}++checks;};
    std::ifstream file(std::filesystem::path(output)/L"scenes.json");std::string raw((std::istreambuf_iterator<char>(file)),{});expect(!raw.empty()&&raw.size()<1048576,"Own scene input missing or unbounded");auto scenes=JsonArray::Parse(to_hstring(raw));
    auto setup=[&](NativePopup &panel,JsonObject const &scene,float dpi,float width,bool dark){
        auto data=scene.GetNamedObject(L"data");panel.kind=L"@magic/media-popup";panel.width=width;panel.height=1200;panel.dpi=dpi;panel.dark=dark;panel.generic=true;panel.materialPreview=true;panel.musicEditing=Bool(scene,L"editing");
        panel.musicAlways=Bool(data,L"musicCustomAlways");panel.musicTextLimit=static_cast<int>(Num(data,L"musicTextLimit",20));panel.musicAutoWidth=Bool(data,L"musicAutoWidth");panel.musicWidthConfigured=Bool(data,L"musicWidthConfigured");panel.musicSubmittedText=Str(data,L"musicCustomText");
        panel.packet=JsonObject{};panel.packet.Insert(L"data",data);panel.token=L"owned-music-list";panel.BuildRows();panel.height=panel.FunctionalHeight({0,0,4000,3000},dpi/96);panel.BuildRows();
    };
    for(auto const &value:scenes){auto scene=value.GetObject();auto name=Str(scene,L"name");
        for(float dpi:{96.f,144.f,192.f})for(bool dark:{false,true})for(float width:{330.f,440.f}){
            Preview70Theme::systemDark=dark;NativePopup panel(app);setup(panel,scene,dpi,width,dark);
            auto find=[&](wchar_t const *id){return std::find_if(panel.rows.begin(),panel.rows.end(),[&](auto const&r){return r.id==id;});};
            if(panel.MusicView()){
                auto pencil=find(L"music-edit"),expand=find(L"music-application-audio-expand");expect(pencil!=panel.rows.end()&&!pencil->offscreen,"Pencil disappeared after adding disclosure");
                bool shown=Bool(panel.Data(),L"musicShowApplicationAudio"),expanded=Bool(panel.Data(),L"musicApplicationAudioExpanded");
                expect((expand!=panel.rows.end())==shown,"Expand button must exist only when the preference is enabled");
                int audio=0,standard=0;for(size_t i=0;i<panel.rows.size();++i){auto const&r=panel.rows[i];if(r.control==L"music-source")++standard;if(r.control==L"music-app-source"){
                    ++audio;expect(i+1<panel.rows.size()&&panel.rows[i+1].control==L"music-pin"&&r.rect.right<=panel.rows[i+1].rect.left,"Audio title and independent pin overlap");
                }}expect(standard==1,"Collapse removed the standard music source");expect((audio>0)==expanded,"Disclosure did not affect only application audio");
                if(shown){expect(expand->rect.right+8==pencil->rect.left&&expand->rect.top==pencil->rect.top&&expand->rect.bottom==pencil->rect.bottom,"Header buttons do not share the actual material inset");
                    auto rect=expand->rect;expect(panel.Hit((rect.left+rect.right)/2,(rect.top+rect.bottom)/2)==static_cast<int>(expand-panel.rows.begin()),"Disclosure paint and hit differ");}
                auto pref=find(L"music-show-application-audio");expect(pref!=panel.rows.end()&&pref->offscreen!=panel.musicEditing,"Display toggle is not confined to the pencil editor");
                if(panel.musicEditing){auto visible=panel.InteractionRegion(static_cast<int>(pref-panel.rows.begin())).Visible();expect(visible.right>visible.left&&visible.bottom>visible.top,"Editor display toggle is clipped away");}
            }else{int toggles=0;for(auto const &r:panel.rows)if(r.control==L"toggle")++toggles;expect(toggles==2,"Independent Dock/card target switches changed");}
            expect(panel.hwnd==nullptr,"No-window fixture created a popup HWND");
            if(width==440||dpi==144){auto suffix=name+L"-"+std::to_wstring(static_cast<int>(width))+L"-"+(dark?L"dark-":L"light-")+std::to_wstring(static_cast<int>(dpi));
                AppearancePng(app.graphics,output+L"/"+suffix+L".png",panel.width,panel.height,dpi,[&](auto c){NativePaint p(c,app.graphics,dark);p.Fill({0,0,panel.width,panel.height},D2D1::ColorF(dark?0x243548:0x9ac9f3),0);panel.PaintPreview70(c);});++images;
            }
        }
    }
    {
        JsonObject scene{nullptr};for(auto const &v:scenes)if(Str(v.GetObject(),L"name")==L"enabled-expanded-editor"){scene=v.GetObject();break;}expect(scene!=nullptr,"Expanded editor input scene missing");
        NativePopup panel(app);setup(panel,scene,96,440,false);
        auto index=[&](wchar_t const *id){auto r=std::find_if(panel.rows.begin(),panel.rows.end(),[&](auto const &r){return r.id==id;});expect(r!=panel.rows.end(),"Own command row missing");return static_cast<int>(r-panel.rows.begin());};
        app.pipe.outgoing.clear();panel.focus=index(L"music-application-audio-expand");panel.Key(VK_RETURN);
        expect(app.pipe.outgoing.size()==1,"Keyboard disclosure emitted more than one command");auto request=JsonObject::Parse(to_hstring(app.pipe.outgoing.back()));auto result=request.GetNamedObject(L"result");expect(Str(result,L"id")==L"music-application-audio-expand"&&Num(result,L"value")==0,"Keyboard collapse did not send the actual local command");
        panel.Activate(index(L"music-show-application-audio"));request=JsonObject::Parse(to_hstring(app.pipe.outgoing.back()));result=request.GetNamedObject(L"result");expect(Str(result,L"id")==L"music-show-application-audio"&&Num(result,L"value")==0,"Display switch failed to request disabled state");
        auto appRow=std::find_if(panel.rows.begin(),panel.rows.end(),[](auto const&r){return r.control==L"music-app-source";});panel.Activate(static_cast<int>(appRow-panel.rows.begin()));request=JsonObject::Parse(to_hstring(app.pipe.outgoing.back()));result=request.GetNamedObject(L"result");expect(Str(result,L"id")==appRow->id,"Application row no longer reaches its offered restore command");
        JsonArray commands;for(auto const &wire:app.pipe.outgoing)commands.Append(JsonObject::Parse(to_hstring(wire)));std::ofstream(std::filesystem::path(output)/L"native-commands.json")<<to_string(commands.Stringify());app.pipe.outgoing.clear();panel.Release();expect(panel.rangeVisuals.empty()&&panel.toggleVisuals.empty(),"Music controls retained visuals after release");
    }
    JsonObject report;Put(report,L"checks",double(checks));Put(report,L"images",double(images));report.Insert(L"allPass",JsonValue::CreateBooleanValue(true));report.Insert(L"applicationHwndCreated",JsonValue::CreateBooleanValue(false));report.Insert(L"realInputInjected",JsonValue::CreateBooleanValue(false));std::ofstream(std::filesystem::path(output)/L"report.json")<<to_string(report.Stringify());return 0;
}
