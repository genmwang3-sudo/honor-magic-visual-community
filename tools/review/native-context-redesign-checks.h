#pragma once
// The real renderer and authenticated row identities, exercised with owned data.
// No menu command invokes Shell, a device, the desktop or a user's files.
inline int CheckContextRedesign(std::wstring const &output){
    std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.synthetic=true;app.model.saverKnown=true;app.model.saverActive=false;app.model.preferences=JsonObject{};
    int checks=0,images=0;auto expect=[&](bool ok,char const *why){if(!ok){std::ofstream(std::filesystem::path(output)/L"failure.txt")<<checks<<" "<<why;throw std::runtime_error(why);}++checks;};
    {
        auto [label,access]=NativeContextStyle::ShellLabel(L"刷新(&E)\tF5");
        expect(label==L"刷新(E)\tF5"&&access==L'e',"Shell refresh accelerator is preserved");
        auto [escaped,none]=NativeContextStyle::ShellLabel(L"Rock && Roll");
        expect(escaped==L"Rock & Roll"&&none==0,"escaped ampersand must not bind a command");
        NativePopup menu(app);menu.kind=L"@magic/context-menu";menu.materialPreview=true;
        PopupRow refresh;refresh.id=L"desktop-refresh";refresh.detail=L"refresh";refresh.action=L"context";refresh.mnemonic=access;
        PopupRow disabled=refresh;disabled.id=L"disabled";disabled.enabled=false;
        menu.rows={disabled,refresh};
        std::wstring invoked;
        menu.contextAction=[&](std::wstring const &id){invoked=id;};
        menu.Key(VK_F5);
        expect(invoked==L"desktop-refresh","F5 did not execute the offered desktop refresh");
        invoked.clear();
        expect(menu.ContextMnemonic(L'E')&&invoked==L"desktop-refresh","access key did not execute its enabled row");
        expect(!menu.ContextShortcut(VK_F5,true)&&!menu.ContextMnemonic(L'W'),"unoffered shortcuts must not invoke a command");
        auto second=refresh;second.id=L"shell:duplicate";
        menu.rows={refresh,second};menu.focus=-1;invoked.clear();
        expect(menu.ContextMnemonic(L'E')&&menu.focus==0&&invoked.empty(),"duplicate access keys must move focus before invoking");
        expect(menu.ContextMnemonic(L'E')&&menu.focus==1&&invoked.empty(),"duplicate access keys must cycle");
    }
    auto file=JsonObject::Parse(LR"FIX({"menuStyle":"desktop","rows":[{"id":"shell:open","label":"打开\tEnter","detail":"open"},{"id":"shell:send","label":"发送到","detail":"sendto","control":"submenu"},{"id":"shell:path","label":"复制文件地址\tCtrl+Shift+C","detail":"copyaspath"},{"id":"shell:cut","label":"剪切","detail":"cut"},{"id":"shell:copy","label":"复制","detail":"copy"},{"id":"shell:rename","label":"重命名","detail":"rename"},{"id":"shell:delete","label":"删除","detail":"delete"},{"id":"shell:properties","label":"属性\tAlt+Enter","detail":"properties"},{"id":"separator","control":"separator"},{"id":"pages","label":"桌面页面","detail":"pages","control":"submenu"},{"id":"settings","label":"社区版设置","detail":"settings"}]})FIX");
    auto desktop=JsonObject::Parse(LR"FIX({"menuStyle":"desktop","rows":[{"id":"desktop-view","label":"查看","detail":"view","control":"submenu"},{"id":"desktop-refresh","label":"刷新","detail":"refresh"},{"id":"native-divider","control":"separator"},{"id":"grid-settings","label":"桌面图标设置","detail":"settings"},{"id":"desktop-sort","label":"排序方式","detail":"sort","control":"submenu"},{"id":"new-folder","label":"新建大文件夹","detail":"folder"},{"id":"new-card","label":"新建卡片","detail":"add"},{"id":"page-divider","control":"separator"},{"id":"pages","label":"桌面页面","detail":"pages","control":"submenu"},{"id":"page-delete","label":"删除当前空页","detail":"delete","control":"danger","enabled":false},{"id":"settings","label":"社区版设置","detail":"settings"},{"id":"feedback","label":"反馈问题","detail":"feedback"}]})FIX");
    auto pages=JsonObject::Parse(LR"FIX({"menuStyle":"desktop","rows":[{"id":"page-before","label":"在前面新建页面","detail":"add"},{"id":"page:0","label":"第 1 页","detail":"pages"},{"id":"page:1","label":"第 2 页","detail":"pages","checked":true},{"id":"page-after","label":"在后面新建页面","detail":"add"}]})FIX");
    auto toolbar=JsonObject::Parse(LR"FIX({"menuStyle":"toolbar","rows":[{"id":"modules","label":"模块","detail":"module","control":"submenu"},{"id":"separator","control":"separator"},{"id":"pin-custom","label":"固定自定义文件","detail":"file"},{"id":"separator2","control":"separator"},{"id":"lock","label":"锁定任务栏","detail":"lock"},{"id":"task-manager","label":"任务管理器","detail":"task-manager"},{"id":"winbridge","label":"临时显示Windows任务栏","detail":"winbridge"},{"id":"settings","label":"设置","detail":"settings"}]})FIX");
    for(int kind=0;kind<4;++kind)for(bool dark:{false,true})for(float dpi:{96.f,120.f,144.f,192.f,288.f}){
        NativePopup menu(app);menu.kind=L"@magic/context-menu";menu.dpi=dpi;menu.dark=dark;menu.materialPreview=true;menu.packet=JsonObject{};JsonObject data=JsonObject::Parse((kind==0?file:kind==1?desktop:kind==2?pages:toolbar).Stringify()),payload;Put(payload,L"contextDepth",kind==2?1.:0.);menu.packet.Insert(L"data",data);menu.packet.Insert(L"payload",payload);auto original=data.GetNamedArray(L"rows").Stringify();
        menu.LayoutContext(1920/(dpi/96)-12,1080/(dpi/96)-12,kind==2?240:300);menu.BuildRows();expect(menu.rows.size()==data.GetNamedArray(L"rows").Size(),"Menu dropped an offered command");
        for(size_t i=0;i<menu.rows.size();++i){auto const&r=menu.rows[i];auto source=data.GetNamedArray(L"rows").GetAt(static_cast<uint32_t>(i)).GetObject();expect(r.id==Str(source,L"id")&&r.label==Str(source,L"label")&&r.control==Str(source,L"control"),"Presentation changed command identity or order");
            if(r.enabled){auto b=r.rect;expect(menu.Hit((b.left+b.right)/2,(b.top+b.bottom)/2)==i,"Menu hit test differs from painted command");auto glyph=NativeContextStyle::Icon(r.id,r.detail);expect(!glyph.empty()&&NativeLucideAssets::Svg.contains(glyph),"Static community/Shell command lacks an embedded Lucide glyph");}}
        if(kind==0){for(int i=3;i<=6;++i)expect(menu.contextQuick[i]&&menu.rows[i].rect.top==menu.rows[3].rect.top,"File actions are not one in-place toolbar");expect(menu.rows[0].rect.top<menu.rows[3].rect.top,"Quick actions were moved ahead of Open");}
        if(kind==2)expect(menu.rows[2].active&&menu.MaterialRadius()==NativeContextLayout::ChildRadius,"Page selection or child radius lost");
        menu.contextExpanded=kind==0?L"shell:send":kind==1?L"pages":L"";menu.hover=kind==0?1:kind==1?8:kind==2?2:0;
        expect(menu.rows.size()==menu.contextQuick.size(),"Quick toolbar metadata is out of sync");
        auto before=app.nextId;menu.focus=-1;for(int n=0;n<static_cast<int>(menu.rows.size());++n)menu.Key(VK_TAB);expect(app.nextId==before,"Keyboard focus invoked a command");
        if(dpi==192){auto name=kind==0?L"file":kind==1?L"desktop":kind==2?L"pages":L"toolbar";AppearancePng(app.graphics,output+L"/"+name+(dark?L"-dark.png":L"-light.png"),menu.width,menu.height,dpi,[&](auto c){c->Clear(D2D1::ColorF(dark?0x303238:0xe8edf4));menu.PaintContext(c);});++images;}
        expect(data.GetNamedArray(L"rows").Stringify()==original,"Menu rendering mutated the authenticated packet");
    }
    for(auto glyph:{L"FaRegCircleUser",L"IoPower",L"IoTimeOutline",L"IoChevronDownCircleOutline",L"MagicBatteryNormal10",L"FaWifi",L"LuSettings2",L"IoNotificationsOutline",L"IoVolumeHighOutline",L"MagicMediaVideo",L"MagicMusicNote",L"MagicPcManager",L"BsWindows",L"PiTrashDuotone",L"LuCpu",L"FaMemory",L"BsDeviceHdd",L"IoDesktopOutline",L"RiUnpinLine",L"RiPushpinLine",L"MdOutlineAdminPanelSettings",L"RiEditBoxLine",L"CgExtensionRemove",L"CgExtensionAdd",L"TbRestore",L"RiFileAddLine",L"VscLock",L"PiChartLineFill",L"RiSettings4Fill"}){auto key=NativeContextStyle::Icon(L"owned",glyph);expect(!key.empty()&&NativeLucideAssets::Svg.contains(key),"Built-in bar/Dock menu fell back to the legacy atlas");}
    auto oldAccent=Preview70Theme::systemAccent;
    struct AccentSample{uint32_t color;wchar_t const *label;};
    const AccentSample samples[]={{0x0078d4,L"蓝色"},{0xff4343,L"红色"},{0x00b7c3,L"青色"},{0x62418b,L"深紫"},{0x484644,L"深灰"}};
    auto sampleRows=JsonObject::Parse(LR"FIX({"menuStyle":"desktop","rows":[{"id":"desktop-refresh","label":"刷新","detail":"refresh"},{"id":"desktop-sort","label":"排序方式","detail":"sort","control":"submenu"},{"id":"new-card","label":"新建卡片","detail":"add"}]})FIX");
    auto luminance=[](D2D1_COLOR_F c){
        auto linear=[](float v){return v<=.04045f?v/12.92f:std::pow((v+.055f)/1.055f,2.4f);};
        return .2126f*linear(c.r)+.7152f*linear(c.g)+.0722f*linear(c.b);
    };
    auto blend=[](D2D1_COLOR_F behind,D2D1_COLOR_F front){
        return D2D1::ColorF(std::lerp(behind.r,front.r,front.a),std::lerp(behind.g,front.g,front.a),
            std::lerp(behind.b,front.b,front.a));
    };
    float minimumContrast=100;
    AppearancePng(app.graphics,output+L"/context-menu-windows-accent.png",1210,460,144,[&](auto dc){
        dc->Clear(D2D1::ColorF(0xf2f5f9));
        D2D1_MATRIX_3X2_F surface;dc->GetTransform(&surface);
        for(bool dark:{false,true}){
            Preview70Theme theme{dark};
            NativePaint panel(dc,app.graphics,dark);
            float y=dark?230.f:0.f;
            panel.Fill({0,y,1210,y+230},D2D1::ColorF(dark?0x20242d:0xf2f5f9),0);
            panel.Text(dark?L"深色模式":L"浅色模式",{20,y+9,220,y+36},15,theme.Ink(),600);
            for(size_t i=0;i<std::size(samples);++i){
                auto const &sample=samples[i];
                Preview70Theme::systemAccent=D2D1::ColorF(sample.color);
                auto tint=NativeContextStyle::Hover(dark);
                auto base=blend(D2D1::ColorF(dark?0xffffff:0),theme.Material(NativeMaterial::Menu,true));
                float a=luminance(theme.Ink()),b=luminance(blend(base,tint));
                float contrast=(std::max(a,b)+.05f)/(std::min(a,b)+.05f);
                minimumContrast=std::min(minimumContrast,contrast);
                expect((dark?std::max({tint.r,tint.g,tint.b})<=.22f:tint.a<=.12f)&&contrast>=4.5f,
                    "The accent hover overpowered the menu text");
                float x=20+238.f*i;
                panel.Fill({x,y+45,x+12,y+57},Preview70Theme::systemAccent,3);
                panel.Text(sample.label,{x+19,y+38,x+200,y+64},13,theme.Ink());
                NativePopup menu(app);
                menu.kind=L"@magic/context-menu";menu.dark=dark;menu.materialPreview=true;menu.packet=JsonObject{};
                menu.packet.Insert(L"data",sampleRows);menu.packet.Insert(L"payload",JsonObject{});
                menu.LayoutContext(220,168,220);menu.BuildRows();
                expect(menu.contextColumns==1&&menu.rows.size()==3&&menu.rows.back().rect.right-menu.rows.back().rect.left>166,
                    "The color preview clipped its menu labels");
                menu.hover=1;menu.contextExpanded=L"desktop-sort";
                dc->SetTransform(D2D1::Matrix3x2F::Translation(x,y+65)*surface);
                menu.PaintContext(dc);
                dc->SetTransform(surface);
            }
        }
    });
    Preview70Theme::systemAccent=oldAccent;
    ++images;
    std::ofstream(std::filesystem::path(output)/L"checks.json")<<"{\"allPass\":true,\"minimumContrast\":"<<minimumContrast<<",\"checks\":"<<checks<<",\"images\":"<<images<<",\"visibleWindowsCreated\":false,\"shellCommandsExecuted\":false,\"formalDesktopLoaded\":false}";return 0;
}
