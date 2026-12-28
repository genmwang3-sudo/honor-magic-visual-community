#pragma once
inline int CheckNov07Toolbar(std::wstring const &output){
    std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.synthetic=true;app.model.preferences=JsonObject{};
    NativeShell shell(app,false);NativeBar bar(app,shell,L"owned",false);bar.iconSize=16;bar.padding=8;bar.width=640;bar.height=48;bar.settings=JsonObject{};bar.data=JsonObject{};
    int checks=0,images=0;auto expect=[&](bool pass,char const *name){if(!pass){std::ofstream(std::filesystem::path(output)/L"failure.txt")<<name;throw std::runtime_error(name);}++checks;};
    SYSTEMTIME time{};time.wYear=2026;time.wMonth=11;time.wDay=7;time.wHour=13;time.wMinute=7;time.wSecond=9;
    for(auto locale:{L"en-US",L"en-GB",L"zh-CN",L"de-DE",L"ar-SA"})for(bool seconds:{false,true}){
        wchar_t date[256]{},clock[256]{},pattern[256]{};
        GetLocaleInfoEx(locale,seconds?LOCALE_STIMEFORMAT:LOCALE_SSHORTTIME,pattern,256);
        expect(GetDateFormatEx(locale,DATE_SHORTDATE,&time,nullptr,date,256,nullptr)>0,"system date fixture");
        expect(GetTimeFormatEx(locale,seconds?0:TIME_NOSECONDS,&time,pattern,clock,256)>0,"system time fixture");
        expect(NativeWindowsClock(time,seconds,locale)==std::wstring(date)+L" "+clock,"clock follows Windows 12/24-hour, locale and seconds format");
    }
    auto lyric=JsonObject::Parse(LR"({"id":"lyrics","nativeModule":"magic.music","type":"Music","playing":true,"hasPlayer":true,"canPause":true,"lyricsText":"短句"})");
    bar.entries={lyric};PopupRow row;row.id=row.key=L"lyrics";row.rect={0,0,296,48};bar.rows={row};
    float fixed=bar.ItemWidth(lyric);Put(lyric,L"lyricsText",std::wstring(L"这是一段用于测试截断与单行显示的较长歌词示例…"));expect(bar.ItemWidth(lyric)==fixed&&fixed==296,"lyrics fixed slot survives text changes");
    for(bool dark:{false,true})for(float dpi:{96.f,192.f}){
        bar.dpi=dpi;bar.dark=!dark;bar.data.Insert(L"dark",JsonValue::CreateBooleanValue(dark));Preview70Theme::systemDark=dark;
        app.model.preferences.Insert(L"transparentToolbar",JsonValue::CreateBooleanValue(true));
        for(bool mask:{false,true}){
            app.model.preferences.Insert(L"transparentToolbarMask",JsonValue::CreateBooleanValue(mask));
            auto name=std::wstring(dark?L"dark":L"light")+L"-"+std::to_wstring(static_cast<int>(dpi))+L"-"+(mask?L"mask":L"clear");
            AppearancePng(app.graphics,output+L"/"+name+L".png",640,96,dpi,[&](auto c){
                NativePaint paint(c,app.graphics,dark);paint.Fill({0,0,640,96},D2D1::ColorF(dark?.15f:.65f,dark?.18f:.7f,dark?.2f:.75f));
                bar.PaintPreview70(c);bar.PaintToolbarItem(c,0);
            });++images;
        }
        bar.toolbarCoveredByApplication=true;expect(!bar.TransparentToolbar(),"covered toolbar uses normal material despite mask option");bar.toolbarCoveredByApplication=false;
    }
    JsonObject report;Put(report,L"checks",static_cast<double>(checks));Put(report,L"images",static_cast<double>(images));report.Insert(L"allPass",JsonValue::CreateBooleanValue(true));Put(report,L"scope",std::wstring(L"Offscreen native renderer, Windows locale APIs; no live desktop or locale settings changed."));
    auto compositor=app.graphics.compositor;
    auto root=compositor.CreateContainerVisual();
    auto backdrop=compositor.CreateSpriteVisual(),foreground=compositor.CreateSpriteVisual();
    root.Children().InsertAtBottom(backdrop);root.Children().InsertAtTop(foreground);
    NativeToolbarBackground::TintLayer tint;
    NativeToolbarBackground::Palette colors{};
    for(int i=0;i<NativeToolbarBackground::Sections;i++)colors[i]=i%2?0x294e9bu:0xdd8844u;
    for(auto tier:{NativeTranslucency::Medium,NativeTranslucency::High})for(bool window:{false,true}){
        app.graphics.translucency=tier;
        tint.Apply(compositor,root,backdrop,colors,640,48,12,false,window);
        expect(tint.sprite.Opacity()==(window?1.f:.26f),"Adaptive tint lost its source strength in a glass tier");
        auto it=root.Children().First();expect(it.Current()==backdrop,"Tint is below the painted material");
        it.MoveNext();expect(it.Current()==tint.sprite,"Tint is below the painted material");
        it.MoveNext();expect(it.Current()==foreground,"Tint covered toolbar text");
        expect(root.Children().Count()==3,"Adaptive tint accumulated layers after a tier change");
        for(int i=0;i<NativeToolbarBackground::Sections;i++)
            expect(tint.brush.ColorStops().GetAt(i).Color()==NativeToolbarBackground::TintLayer::Color(colors[i]),"Sampled colors changed in the composition layer");
        std::reverse(colors.begin(),colors.end());
    }
    tint.Clear(root);expect(root.Children().Count()==2&&!tint.sprite,"Stopping sampling retained its tint layer");
    NativeToolbarBackground::Cadence cadence;
    expect(cadence.Observe(colors)==500,"A stable background polls too often");
    colors.fill(0x204030u);
    expect(cadence.Observe(colors)==200,"Changed scenery did not select the bounded fast cadence");
    for(int i=0;i<3;i++)cadence.Observe(colors);
    expect(cadence.Observe(colors)==500,"Static scenery did not return to the quiet cadence");
    report.Insert(L"checks",JsonValue::CreateNumberValue(checks));
    std::ofstream file(std::filesystem::path(output)/L"report.json");file<<to_string(report.Stringify());return 0;
}
