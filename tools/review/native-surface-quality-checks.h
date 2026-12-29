#pragma once

// Direct2D artwork rendered at physical pixel density, without creating a
// desktop window or touching the active clipboard.
inline int CheckSurfaceQuality(std::wstring const &directory)
{
    std::filesystem::path output=directory;
    std::filesystem::create_directories(output);
    App app;
    app.graphics.Start();
    app.model.preferences=JsonObject{};
    int checks=0;
    auto expect=[&](bool ok,char const *why){
        ++checks;
        if(!ok)throw std::runtime_error(why);
    };
    JsonObject report;
    JsonArray network, edges, powerCorners;
    NativeShell shell(app);
    NativeBar bar(app,shell,L"owned",false);
    bar.iconSize=16;
    bar.padding=8;
    auto item=JsonObject::Parse(LR"({"nativeModule":"magic.network-usage","content":[{"kind":"icon","value":"FaWifi"},{"kind":"text"}]})");
    auto label=item.GetNamedArray(L"content").GetObjectAt(1);
    wchar_t widest=L'0';
    for(wchar_t digit=L'1';digit<=L'9';++digit)
        if(bar.MeasureToolbarText(std::wstring(1,digit),12.8f)>bar.MeasureToolbarText(std::wstring(1,widest),12.8f))widest=digit;
    auto oldNumber=std::wstring(4,widest)+L"."+widest;
    float legacy=0;
    for(auto units:{L" KB/s",L" MB/s",L" GB/s",L" TB/s",L" PB/s",L" EB/s"}){
        auto leg=oldNumber+units;
        legacy=std::max(legacy,bar.MeasureToolbarText(L"↓ "+leg+L" ↑ "+leg,12.8f));
    }
    legacy+=bar.iconSize+bar.padding;
    float candidate=bar.ToolbarMetricWidth(item)+bar.padding;
    expect(legacy>candidate,"The revised network width did not reclaim the legacy reserve");
    for(auto rate:{L"↓ 14 KB/s ↑ 11 KB/s",L"↓ 99.9 MB/s ↑ 999 KB/s",L"↓ 999 GB/s ↑ 99.9 GB/s",
                    L"↓ 999+ GB/s ↑ 999+ GB/s",L"↓ 999 KB/s ↑ 999 MB/s"}){
        Put(label,L"value",std::wstring(rate));
        float width=bar.ItemWidth(item),ink=bar.ToolbarContentWidth(item);
        expect(std::abs(width-candidate)<.01f&&width+.01f>=ink+bar.padding,
               "A supported network rate exceeds the fixed width");
        JsonObject sample;
        Put(sample,L"label",std::wstring(rate));
        Put(sample,L"contentDip",ink);
        Put(sample,L"widthDip",width);
        network.Append(sample);
    }
    Put(report,L"networkOldDip",legacy);
    Put(report,L"networkNewDip",candidate);
    report.Insert(L"networkSamples",network);

    std::set<std::wstring> glyphs;
    std::vector<std::pair<std::wstring,std::wstring>> icons;
    for(auto const &[name,asset]:NativeLucideAssets::Aliases){
        if(!name.starts_with(L"module-menu:"))continue;
        expect(NativeLucideAssets::Svg.contains(asset)&&glyphs.insert(asset).second,
               "A module icon duplicates another icon or has no local SVG");
        icons.emplace_back(name,asset);
    }
    expect(icons.size()==30&&NativeLucideAssets::Aliases.contains(L"module-menu:magic.stage-manager")&&
        NativeLucideAssets::Aliases.contains(L"module-menu:magic.pages"),
        "The complete module icon mapping is unavailable");
    float iconGalleryHeight=14+44*static_cast<float>((icons.size()+6)/7);
    for(float dpi:{96.f,288.f})
        AppearancePng(app.graphics,(output/(L"module-icons-"+std::to_wstring(static_cast<int>(dpi))+L".png")).wstring(),340,iconGalleryHeight,dpi,[&](auto dc){
            dc->Clear(D2D1::ColorF(0xe3f0fc));
            NativePaint p(dc,app.graphics,false);
            for(size_t i=0;i<icons.size();++i){
                float x=22+44*static_cast<float>(i%7),y=14+44*static_cast<float>(i/7);
                p.Icon(icons[i].first,{x,y,x+24,y+24},p.theme.Ink());
            }
        });

    struct Case{wchar_t const *id;int width,height;float dpi,step;};
    const Case cases[]{
        {L"640x360-100",640,360,96,72},
        {L"1366x768-125",1366,768,120,96},
        {L"3840x2160-150",3840,2160,144,128},
        {L"7680x4320-100",7680,4320,96,165.5f},
        {L"7680x4320-300",7680,4320,288,165.5f}
    };
    for(auto const &mode:cases)for(bool dark:{false,true})for(bool folder:{false,true}){
        // Use the production grid geometry with a fractional origin to stress
        // the arc near the physical pixel phase, independent of screen origin.
        auto body=NativeCardGeometry::FromAllocated({13.35f,17.45f,13.35f+mode.step*184/96,17.45f+mode.step*184/96},2,2);
        float width=body.right-body.left,height=body.bottom-body.top,radius=NativeCardGeometry::Radius(width,2);
        const D2D1_RECT_F local{0,0,width,height};
        Preview70Theme theme;theme.dark=dark;
        auto fill=folder?NativeFolderAppearance::Tint(theme,true):NativeCardSurface::Background(dark);
        auto stroke=folder?NativeFolderAppearance::Border(dark,false):NativeContour::Band(NativeContour::Kind::Surface,dark);
        auto name=std::wstring(mode.id)+(dark?L"-dark":L"-light")+(folder?L"-folder":L"-card");
        for(bool legacyPaint:{true,false}){
            auto file=name+(legacyPaint?L"-before.png":L"-after.png");
            AppearancePng(app.graphics,(output/file).wstring(),body.right+10,body.bottom+10,mode.dpi,[&](auto dc){
                dc->SetTransform(D2D1::Matrix3x2F::Translation(body.left,body.top));
                NativePaint paint(dc,app.graphics,dark);
                paint.cardRadius=radius;
                if(legacyPaint){
                    paint.Fill(local,fill,radius);
                    if(folder){
                        auto half=NativeFolderAppearance::BorderWidth(false)/2;
                        dc->DrawRoundedRectangle(NativeContour::Inset(local,radius,half),paint.Color(stroke),2*half);
                    }else NativeContour::Draw(dc,local,radius,NativeContour::Kind::Surface,radius/24,dark);
                }else if(folder){
                    NativeContour::RoundedLayer clip(app.graphics,dc,local,radius);
                    dc->FillRectangle(NativeContour::Padded(local),paint.Color(fill));
                    NativeFolderAppearance::DrawBorder(paint,local,radius,false);
                }else NativeCardSurface::Paint(paint,width,height,true);
            });
        }
        JsonObject sample;
        Put(sample,L"id",name);
        Put(sample,L"screenWidth",static_cast<double>(mode.width));Put(sample,L"screenHeight",static_cast<double>(mode.height));
        Put(sample,L"dpi",mode.dpi);
        Put(sample,L"left",body.left);Put(sample,L"top",body.top);Put(sample,L"right",body.right);Put(sample,L"bottom",body.bottom);
        Put(sample,L"radius",radius);
        Put(sample,L"fillAlpha",fill.a);
        Put(sample,L"strokeAlpha",stroke.a);
        Put(sample,L"strokeWidth",folder?NativeFolderAppearance::BorderWidth(false):radius/12);
        edges.Append(sample);
    }
    report.Insert(L"edges",edges);
    expect(!app.graphics.cornerMasks.empty()&&app.graphics.cornerMaskBytes<=NativeContour::CoverageBudget,
           "Physical-pixel corner masks fell back or exceeded their budget");
    Put(report,L"retainedCornerMaskBytes",static_cast<double>(app.graphics.cornerMaskBytes));
    app.graphics.Trim();
    expect(app.graphics.cornerMasks.empty()&&app.graphics.cornerMaskBytes==0,"Trimming retained corner masks");

    NativePopup power(app);
    power.kind=L"@magic/power-menu";
    power.packet=JsonObject::Parse(LR"({"account":{"name":"桌面用户"},"data":{"rows":[{"id":"lock","label":"锁定","control":"button"},{"id":"sleep","label":"睡眠","control":"button"},{"id":"restart","label":"重新启动","control":"button"},{"id":"shutdown","label":"关机","control":"button"},{"id":"settings","label":"设置","control":"button"},{"id":"exit","label":"退出社区版","control":"button"}],"powerTimers":{"sleep":{"history":[30,45,90]}}}})");
    power.materialPreview=true;
    for(float dpi:{96.f,120.f,288.f})for(bool dark:{false,true}){
        power.dpi=dpi;
        power.dark=dark;
        power.width=power.height=380;
        power.powerTimerSelection.clear();
        power.BuildRows();
        auto find=[&](std::wstring_view id){
            auto found=std::find_if(power.rows.begin(),power.rows.end(),[&](auto const &r){return r.id==id;});
            expect(found!=power.rows.end(),"Power fixture is missing an action");
            return static_cast<int>(std::distance(power.rows.begin(),found));
        };
        for(auto action:{L"lock",L"sleep",L"restart",L"shutdown",L"settings",L"exit"}){
            auto index=find(action);
            expect(power.InteractionRegion(index).radius==NativePowerMenu::ActionRadius,"Power action feedback radius differs");
            expect(!power.PowerActionOwnsFeedback(power.rows[index]),"An idle power action hid generic feedback");
        }
        auto prefix=std::wstring(L"power-")+(dark?L"dark-":L"light-")+std::to_wstring(static_cast<int>(dpi));
        auto render=[&](std::wstring const &state){
            AppearancePng(app.graphics,(output/(prefix+L"-"+state+L".png")).wstring(),power.width,power.height,dpi,[&](auto dc){power.PaintPreview70(dc);});
        };
        auto index=find(L"sleep");
        auto rect=power.rows[index].rect;
        power.hover=power.focus=-1;
        render(L"idle");
        power.hover=power.focus=index;
        render(L"focused");
        for(auto action:{L"lock",L"sleep",L"restart",L"shutdown",L"exit"}){
            power.armed=action;
            power.armedUntil=GetTickCount64()+3000;
            expect(power.PowerActionOwnsFeedback(power.rows[find(action)]),"Armed tile can draw a second incompatible feedback layer");
            if(power.armed==L"sleep")render(L"armed");
        }
        power.armed.clear();
        power.armedUntil=0;
        power.powerTimerSelection=L"sleep";
        power.height=522;
        power.BuildRows();
        expect(power.PowerActionOwnsFeedback(power.rows[find(L"sleep")]),"Timer selection did not replace generic feedback");
        for(size_t i=0;i<power.rows.size();++i){
            auto const &row=power.rows[i];
            if(!row.action.starts_with(L"power-timer-")||row.offscreen)continue;
            expect(power.InteractionRegion(static_cast<int>(i)).radius==power.PowerControlRadius(row),"Timer control has a different feedback radius");
        }
        power.hover=power.focus=find(L"sleep");
        render(L"timer");
        JsonObject sample;
        Put(sample,L"id",prefix);Put(sample,L"dpi",dpi);Put(sample,L"left",rect.left);Put(sample,L"top",rect.top);
        Put(sample,L"right",rect.right);Put(sample,L"bottom",rect.bottom);Put(sample,L"radius",NativePowerMenu::ActionRadius);
        powerCorners.Append(sample);
    }
    report.Insert(L"powerCorners",powerCorners);

    auto &cut=app.cutFeedback;
    auto files=DesktopCutFeedback::FileKeys(JsonArray::Parse(LR"(["item:file","item:file","item:folder","item:shortcut","card:owned"])"));
    expect(files.size()==3&&cut.Accepts(20,20,0)&&!cut.Accepts(20,21,0)&&!cut.Accepts(0,0,0),"Cut feedback accepted invalid or superseded clipboard contents");
    expect(cut.Accepts(20,23,0,14,14)&&!cut.Accepts(20,23,0,14,15)&&!cut.Accepts(20,23,0,14,0),
        "Only the same file cut can survive clipboard format rendering");
    ++cut.cancelGeneration;
    expect(!cut.Accepts(20,20,0)&&cut.Accepts(20,20,1),"A late cut reply undid Escape");
    Tile file;file.key=L"item:file";file.name=L"桌面文件.txt";file.target=L"C:\\fixture\\example.txt";
    Tile folder;folder.key=L"item:folder";folder.name=L"普通文件夹";folder.isFolder=true;
    Tile shortcut;shortcut.key=L"item:shortcut";shortcut.name=L"快捷方式";shortcut.target=L"C:\\fixture\\example.lnk";
    Tile other;other.key=L"item:other";other.name=L"其他文件";
    Board board;
    board.id=L"owned";
    board.originX=6;board.originY=8;board.stepX=board.stepY=96;
    board.tiles={file,folder,shortcut,other};
    board.positions={{file.key,{0,0,1,1}},{folder.key,{1,0,1,1}},{shortcut.key,{2,0,1,1}},{other.key,{3,0,1,1}}};
    app.model.boards.push_back(std::move(board));
    Window desktop(app,L"owned");
    desktop.dpi=144;
    desktop.width=400;desktop.height=125;desktop.materialPreview=true;
    com_ptr<ID2D1DeviceContext> iconContext;
    check_hresult(app.graphics.d2d->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,iconContext.put()));
    auto bitmapProperties=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED));
    std::array<uint32_t,16*24> shellPixels;
    for(auto const *item:{&file,&shortcut}){
        shellPixels.fill(item==&file?0xffeef7ff:0xff20c8a0);
        auto &icon=desktop.icons[item->key];
        check_hresult(iconContext->CreateBitmap({16,24},shellPixels.data(),16*4,&bitmapProperties,icon.bitmap.put()));
        icon.bytes=sizeof(shellPixels);
    }
    auto *grid=app.model.Find(desktop.boardId);
    for(float step:{72.f,96.f,165.5f}){
        grid->stepX=grid->stepY=step;
        const auto first=desktop.RootBounds(file.key),second=desktop.RootBounds(folder.key);
        expect(second.left-first.right>=6.f,"Adjacent desktop selection plates touch on a compact grid");
    }
    const D2D1_RECT_F pane{12,12,302,310};
    auto folderFirst=FolderCellBounds(pane,3,0,0),folderSecond=FolderCellBounds(pane,3,0,1);
    expect(folderSecond.left-folderFirst.right>=14.99f,"Expanded folder tiles lost their selection gap");
    grid->stepX=grid->stepY=96;
    const auto first=desktop.RootBounds(file.key),second=desktop.RootBounds(folder.key);
    JsonObject gap;
    Put(gap,L"left",first.right);Put(gap,L"right",second.left);
    Put(gap,L"middle",(first.top+first.bottom)/2);Put(gap,L"dpi",desktop.dpi);
    report.Insert(L"desktopSelectionGap",gap);
    desktop.selected={file.key,folder.key,shortcut.key};
    for(bool active:{false,true}){
        cut.keys=active?files:std::set<std::wstring>{};
        expect(cut.IconOpacity(file.key)==(active?.5f:1.f)&&
            cut.IconOpacity(shortcut.key)==(active?.5f:1.f)&&cut.IconOpacity(other.key)==1,
            "Cut feedback did not isolate the selected file batch");
        AppearancePng(app.graphics,(output/(active?L"desktop-cut.png":L"desktop-normal.png")).wstring(),
            desktop.width,desktop.height,desktop.dpi,[&](auto dc){
                dc->Clear(D2D1::ColorF(0x3974b0));
                for(size_t i=0;i<grid->tiles.size();++i){
                    auto const &tile=grid->tiles[i];
                    desktop.PaintTile(dc,tile,desktop.RootBounds(tile.key),static_cast<int>(i));
                }
            });
    }
    Put(report,L"checks",static_cast<double>(checks));
    report.Insert(L"allPass",JsonValue::CreateBooleanValue(true));
    std::ofstream(output/L"checks.json")<<to_string(report.Stringify());
    return 0;
}
