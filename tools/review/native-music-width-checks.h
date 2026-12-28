#pragma once
#include "native-music-width-control.h"
inline int CheckMusicWidth(std::wstring const &output){
    App app;app.graphics.Start();app.model.synthetic=true;app.model.preferences=JsonObject{};
    int checks=0,images=0;auto expect=[&](bool ok,char const *why){if(!ok){std::ofstream(std::filesystem::path(output)/L"failure.txt")<<checks<<" "<<why;throw std::runtime_error(why);}++checks;};
    std::ifstream file(std::filesystem::path(output)/L"music-width-scenes.json");std::string bytes((std::istreambuf_iterator<char>(file)),{});
    expect(!bytes.empty()&&bytes.size()<2*1024*1024,"Managed fixture missing or unbounded");auto scenes=JsonArray::Parse(to_hstring(bytes));expect(scenes.Size()==48,"All eight stops, both modes and three real text projections are required");
    NativeShell shell(app,false);NativeBar bar(app,shell,L"owned",false);LegacyMusicWidthBar legacy(app,shell,L"owned",false);bar.iconSize=legacy.iconSize=24;bar.padding=legacy.padding=8;
    bool oldNegative=false;
    auto configure=[&](NativePopup &panel,JsonObject const &data,float w,float dpi,bool editing){
        panel.kind=L"@magic/media-popup";panel.width=w;panel.height=900;panel.dpi=dpi;panel.generic=true;panel.materialPreview=true;panel.musicEditing=editing;
        panel.musicTextLimit=static_cast<int>(Num(data,L"musicTextLimit",20));panel.musicAutoWidth=Bool(data,L"musicAutoWidth");panel.musicWidthConfigured=Bool(data,L"musicWidthConfigured");
        panel.musicSubmittedLimit=panel.musicTextLimit;panel.musicSubmittedAuto=panel.musicAutoWidth;panel.musicSubmittedWidth=panel.musicWidthConfigured;
        panel.musicAlways=panel.musicSubmittedAlways=Bool(data,L"musicCustomAlways");panel.musicSubmittedText=Str(data,L"musicCustomText");
        panel.packet=JsonObject{};panel.packet.Insert(L"data",data);panel.token=L"owned-music-width";panel.BuildRows();
        panel.height=panel.FunctionalHeight({0,0,2400,2600},dpi/96);panel.BuildRows();
    };
    for(uint32_t first=0;first<scenes.Size();first+=3){
        auto shortText=scenes.GetAt(first).GetObject().GetNamedObject(L"item"),longText=scenes.GetAt(first+2).GetObject().GetNamedObject(L"item");bool adaptive=Bool(shortText,L"musicAutoWidth");
        float widthShort=bar.ToolbarContentWidth(shortText),large=bar.ToolbarContentWidth(longText);
        expect(widthShort>=40&&large>=40&&large<=960,"Toolbar width must remain bounded");
        expect(adaptive?widthShort<large:widthShort==large,"Actual toolbar does not implement fixed/adaptive occupancy");
        expect(bar.ItemWidth(shortText)==widthShort+bar.padding,"Real item allocation differs from content width");
        if(adaptive){bool oldAccepts=legacy.LegacyWidth(shortText)<legacy.LegacyWidth(longText);expect(!oldAccepts,"Old-source method unexpectedly supports adaptive widths");oldNegative=true;}
        for(float dpi:{96.f,144.f,192.f}){
            NativePopup panel(app);auto data=scenes.GetAt(first+2).GetObject().GetNamedObject(L"panel");configure(panel,data,440,dpi,false);float closed=panel.width;
            auto closedHeight=panel.height;panel.musicEditing=true;panel.BuildRows();panel.height=panel.FunctionalHeight({0,0,2400,2600},dpi/96);panel.BuildRows();
            expect(panel.width==closed&&panel.height>closedHeight,"Editor expansion must only change height");
            for(size_t i=0;i<panel.rows.size();++i){auto const &row=panel.rows[i];if(row.offscreen)continue;auto v=panel.InteractionRegion(static_cast<int>(i)).Visible();
                expect(v.right>=v.left&&v.bottom>=v.top,"Music row has negative visible bounds");
                if(row.enabled&&v.right>v.left&&v.bottom>v.top)expect(panel.Hit((v.left+v.right)/2,(v.top+v.bottom)/2)==static_cast<int>(i),"Visible music input differs from actual layout");
            }
            expect(panel.hwnd==nullptr,"Offscreen music check created a popup HWND");
            if((Num(data,L"musicTextLimit")==8||Num(data,L"musicTextLimit")==20||Num(data,L"musicTextLimit")==60)&&dpi==144){
                for(bool dark:{false,true}){panel.dark=dark;Preview70Theme::systemDark=dark;auto suffix=std::to_wstring(panel.musicTextLimit)+(adaptive?L"-adaptive-":L"-fixed-")+(dark?L"dark":L"light");
                    AppearancePng(app.graphics,output+L"/music-editor-"+suffix+L".png",panel.width,panel.height,dpi,[&](auto c){NativePaint p(c,app.graphics,dark);p.Fill({0,0,panel.width,panel.height},D2D1::ColorF(dark?0x243548:0x9ac9f3),0);panel.PaintPreview70(c);});++images;
                }
            }
        }
    }
    for(bool adaptive:{false,true})for(bool dark:{false,true}){
        uint32_t first=static_cast<uint32_t>((3*2+(adaptive?1:0))*3);auto shortItem=scenes.GetAt(first).GetObject().GetNamedObject(L"item"),longItem=scenes.GetAt(first+2).GetObject().GetNamedObject(L"item");
        Preview70Theme::systemDark=dark;auto suffix=std::wstring(adaptive?L"adaptive-":L"fixed-")+(dark?L"dark":L"light");
        AppearancePng(app.graphics,output+L"/toolbar-width-"+suffix+L".png",1080,130,144,[&](auto c){
            NativePaint p(c,app.graphics,dark);p.Fill({0,0,1080,130},p.theme.Surface(),14);
            p.Text(adaptive?L"自动宽度 · 上限20字":L"固定占位 · 上限20字",{16,8,1040,34},13,p.theme.Muted());
            float x=16;for(auto item:{shortItem,longItem}){float w=bar.ToolbarContentWidth(item);p.Fill({x,48,x+w,96},p.theme.SectionFilm(),9);
                D2D1::Matrix3x2F previous;c->GetTransform(&previous);c->SetTransform(D2D1::Matrix3x2F::Translation(x,48)*previous);NativeMusicLayout::Paint(p,item,w,48,24);c->SetTransform(previous);x+=w+24;}
        });++images;
    }
    {
        std::ifstream f(std::filesystem::path(output)/L"music-width-empty.json");std::string raw((std::istreambuf_iterator<char>(f)),{});auto empty=JsonObject::Parse(to_hstring(raw));
        NativePopup panel(app);configure(panel,empty,440,96,true);panel.dark=false;Preview70Theme::systemDark=false;
        expect(Str(empty,L"musicPreviewText")==L"无来源回退","Empty-state preview did not use existing custom fallback");
        AppearancePng(app.graphics,output+L"/music-editor-empty-light-96.png",panel.width,panel.height,96,[&](auto c){NativePaint p(c,app.graphics,false);p.Fill({0,0,panel.width,panel.height},D2D1::ColorF(0x9ac9f3),0);panel.PaintPreview70(c);});++images;
    }
    auto data=scenes.GetAt(0).GetObject().GetNamedObject(L"panel");
    for(float dpi:{96.f,144.f,192.f})for(float w:{240.f,330.f,440.f}){
        NativePopup panel(app);configure(panel,data,w,dpi,true);panel.height=240;panel.scroll=999;panel.BuildRows();
        auto row=std::find_if(panel.rows.begin(),panel.rows.end(),[](auto const &r){return r.id==L"music-custom-text-limit";});expect(row!=panel.rows.end(),"Slider row missing");auto track=panel.RangeTrack(*row);
        expect(track.right>track.left&&track.top<track.bottom,"Narrow slider loses its legal travel");
        expect(panel.Hit(100,panel.functionalTop-3)==-1,"Scrolled editor steals header hit");
    }
    {
        NativePopup panel(app);configure(panel,data,440,96,true);
        auto find=[&](wchar_t const *id){return std::find_if(panel.rows.begin(),panel.rows.end(),[&](auto const&r){return r.id==id;});};
        auto range=find(L"music-custom-text-limit");panel.focus=static_cast<int>(range-panel.rows.begin());auto rect=range->rect;auto point=MAKELPARAM(static_cast<int>((rect.left+rect.right)/2),static_cast<int>((rect.top+rect.bottom)/2));
        app.pipe.outgoing.clear();panel.MusicWidthPointer(WM_KEYDOWN,VK_END,0);
        expect(panel.musicTextLimit==60&&!app.pipe.outgoing.empty(),"Keyboard must select and save the last stop");
        auto request=JsonObject::Parse(to_hstring(app.pipe.outgoing.back()));auto result=request.GetNamedObject(L"result");
        expect(Str(request,L"op")==L"popup-command"&&Str(result,L"id")==L"music-custom-text"&&Num(result,L"textLimit")==60&&Str(result,L"text")==Str(data,L"musicCustomText"),"Actual save packet lost text or width");
        expect(!result.HasKey(L"action")||Str(result,L"action")!=L"flyout-adjust","Width input reached audio adjustment");
        panel.MusicWidthPointer(WM_KEYDOWN,VK_HOME,0);expect(panel.musicTextLimit==8,"Keyboard Home must select 8");
        panel.MusicWidthPointer(WM_MOUSEWHEEL,MAKEWPARAM(0,60),point);expect(panel.musicTextLimit==8,"Partial wheel delta must accumulate");
        panel.MusicWidthPointer(WM_MOUSEWHEEL,MAKEWPARAM(0,60),point);expect(panel.musicTextLimit==12,"Accumulated wheel delta must select one stop");
        panel.MusicWidthPointer(WM_LBUTTONDOWN,0,point);expect(panel.musicWidthHeld,"Slider down did not begin local capture state");
        panel.MusicWidthPointer(WM_KEYDOWN,VK_ESCAPE,0);expect(!panel.musicWidthHeld&&panel.musicTextLimit==12,"Escape must restore the pre-gesture stop");
        for(UINT cancel:{WM_CAPTURECHANGED,WM_CANCELMODE,WM_DPICHANGED,WM_KILLFOCUS}){panel.MusicWidthPointer(WM_LBUTTONDOWN,0,point);panel.MusicWidthPointer(cancel,0,0);expect(!panel.musicWidthHeld,"Cancelled width gesture retained capture state");}
        auto centers=panel.RangeTrack(*range);float cy=(centers.top+centers.bottom)/2;
        for(int stop=0;stop<8;++stop){auto at=MAKELPARAM(static_cast<int>(std::round(NativeSlider::Position(centers,stop/7.f))),static_cast<int>(std::round(cy)));
            panel.MusicWidthPointer(WM_LBUTTONDOWN,0,at);panel.MusicWidthPointer(WM_LBUTTONUP,0,at);
            expect(panel.musicTextLimit==NativeMusicLayout::TextStops[stop]&&!panel.musicWidthHeld,"Pointer did not select and release an exact stop");
        }
        bool before=panel.musicAutoWidth;panel.MusicAction(*find(L"music-custom-auto-width"));expect(panel.musicAutoWidth!=before,"Actual toggle action did not change mode");
        JsonArray commands;for(auto const &wire:app.pipe.outgoing)commands.Append(JsonObject::Parse(to_hstring(wire)));
        std::ofstream(std::filesystem::path(output)/L"native-music-width-commands.json")<<to_string(commands.Stringify());
        app.pipe.outgoing.clear();panel.Release();expect(panel.rangeVisuals.empty()&&panel.toggleVisuals.empty()&&!panel.musicWidthHeld,"Editor cleanup retained controls");
    }
    {
        auto c=app.graphics.compositor;auto parent=c.CreateContainerVisual();NativeSliderVisual slider;slider.stepped=true;
        slider.Sync(c,parent,{20,10,240,30},{0,0,280,40},1,0,true,false,true,D2D1::ColorF(0x333333),D2D1::ColorF(0x0078d4));
        expect(slider.root.Shapes().Size()==12,"Step slider did not reuse the native rail with eight retained ticks");
        slider.Target(1,true,true);slider.Target(1,false,true);expect(slider.rest&&slider.rest.Duration()==std::chrono::milliseconds(340),"Discrete release did not use the shared 380/24 spring duration");
        slider.Target(3.f/7,false,false);float value=0;slider.state.TryGetScalar(L"Progress",value);expect(std::abs(value-3.f/7)<.0001f,"Reduced motion does not settle at an exact stop");
        slider.Release();expect(parent.Children().Count()==0,"Step slider leaked retained children");
    }
    expect(oldNegative,"No valid old-source negative was run");
    JsonObject report;Put(report,L"checks",double(checks));Put(report,L"images",double(images));report.Insert(L"allPass",JsonValue::CreateBooleanValue(true));report.Insert(L"oldSourceAdaptiveContractFails",JsonValue::CreateBooleanValue(oldNegative));report.Insert(L"applicationHwndCreated",JsonValue::CreateBooleanValue(false));report.Insert(L"realInputInjected",JsonValue::CreateBooleanValue(false));
    std::ofstream(std::filesystem::path(output)/L"report.json")<<to_string(report.Stringify());return 0;
}
