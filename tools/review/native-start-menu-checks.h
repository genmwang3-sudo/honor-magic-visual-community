#pragma once
#include "native-start-tile-spacing-checks.h"
inline int CheckStartMenuLayout(std::wstring const &output)
{
    std::filesystem::create_directories(output);
    App app;app.model.synthetic=true;app.model.preferences=JsonObject{};app.graphics.Start();
    int passed=0;
    auto expect=[&](bool ok,char const *reason){
        if(!ok){std::ofstream error{std::filesystem::path(output)/L"failure.txt"};error<<reason;throw std::runtime_error(reason);}
        ++passed;
    };
    expect(NativeStartTileSpacingChecks::Run(app,output),"Start tile icon and caption are not centered in their material bounds");
    NativePopup menu(app);menu.kind=L"@magic/apps-menu";menu.width=804;menu.height=NativeAppsPanel::Height;menu.materialPreview=true;
    struct Example{wchar_t const *label,*art;};
    const Example examples[]={{L"资源管理器",L"资源管理器"},{L"微信",L"Weixin"},{L"Microsoft Edge",L"msedge"},{L"Visual Studio",L"visual-studio"},
        {L"QQ 音乐",L"QQMusic"},{L"PowerPoint",L"POWERPNT"},{L"设置",L"微软设置"},{L"Visual Studio Code",L"vscode"},
        {L"哔哩哔哩",L"哔哩哔哩"},{L"Steam",L"Steam"},{L"Word",L"WINWORD"},{L"飞书",L"飞书"},
        {L"有道翻译官",L"有道翻译官"},{L"荣耀电脑管家",L"PCManager"},{L"OneNote",L"ONENOTE"},{L"Snipaste",L"Snipaste"},
        {L"荣耀笔记",L"荣耀笔记"},{L"腾讯会议",L"WeMeetApp"},{L"腾讯文档",L"TencentDocs"},{L"夸克",L"quark"},
        {L"Xmind",L"Xmind"},{L"Zotero",L"zotero"},{L"ToDesk",L"ToDesk"},{L"WinRAR",L"WinRAR"},
        {L"企业微信",L"WXWork"},{L"QQ",L"QQ"},{L"QQ 浏览器",L"QQBrowser"},{L"Outlook",L"olk"},
        {L"ChatGPT",L"ChatGPT"},{L"Chrome",L"chrome"},{L"Firefox",L"firefox"},{L"Excel",L"EXCEL"},
        {L"Acrobat Reader",L"adobe.acrobatreader"},{L"WPS PDF",L"wpspdf"},{L"PotPlayer",L"PotPlayerMini64"},{L"夸克文献",L"小绿鲸英文文献阅读器"},
        {L"芒果 TV",L"芒果TV"},{L"美图秀秀",L"XiuXiu"},{L"优酷",L"YOUKU"},{L"元宝",L"yuanbao"}};
    constexpr std::pair<wchar_t const *,wchar_t const *> footerShortcuts[]={
        {L"file",L"文档"},{L"download",L"下载"},{L"eighth-note",L"音乐"},
        {L"image",L"图片"},{L"video",L"视频"},{L"folder-open",L"文件资源管理器"}
    };
    auto addShortcuts=[&](JsonArray const &rows){
        for(auto const &[icon,label]:footerShortcuts){
            JsonObject shortcut;
            Put(shortcut,L"id",std::wstring(NativeAppsPanel::ShortcutPrefix)+icon);
            Put(shortcut,L"label",std::wstring(label));
            rows.Append(shortcut);
        }
    };
    auto packet=[&](int first,int count,int total,std::wstring_view view,bool demonstration=false){
        JsonObject root,data;JsonArray rows;
        Put(data,L"appsView",std::wstring(view));Put(data,L"appsStart",first);Put(data,L"appsLoaded",count);Put(data,L"appsTotal",total);
        data.Insert(L"appsCanGroup",JsonValue::CreateBooleanValue(view==L"favorites"));
        auto add=[&](std::wstring id,std::wstring label,std::wstring control=L"button"){
            JsonObject row;Put(row,L"id",id);Put(row,L"label",label);Put(row,L"control",control);rows.Append(row);return row;
        };
        add(L"search",L"搜索本机文件",L"text");add(L"apps-search-submit",L"Windows 搜索");
        if(view==L"edit"){
            Put(data,L"appsTitle",std::wstring(L"编辑文件夹"));Put(data,L"favoriteFolderName",std::wstring(L"办公"));
            add(L"apps-back",L"取消");add(L"folder-name",L"文件夹名称",L"text");
            add(L"apps-folder-hint",L"点选要放入文件夹的固定应用",L"label").Insert(L"enabled",JsonValue::CreateBooleanValue(false));
            add(L"apps-folder-save",L"完成");add(L"apps-folder-remove",L"解散文件夹");
        }else {
            add(L"apps-view",view==L"all"?L"已固定":L"全部应用");
            if(view!=L"all")add(L"apps-folder-add",L"新建文件夹");
        }
        if(count<total)add(L"apps-scroll",L"");
        for(int i=first;i<first+count;++i){
            auto const &sample=examples[i%static_cast<int>(std::size(examples))];
            auto row=add(L"app:"+std::to_wstring(i),demonstration&&view!=L"edit"&&i==3?L"办公":sample.label);
            if(demonstration&&view!=L"edit"&&i==3){
                row.Insert(L"folder",JsonValue::CreateBooleanValue(true));Put(row,L"folderKind",std::wstring(L"group"));
                JsonArray previews;
                for(int member:{4,5,6,7}){JsonObject preview;Put(preview,L"id",L"apps-folder-icon:"+std::to_wstring(member));previews.Append(preview);}
                row.Insert(L"folderIcons",previews);
            }
            if(demonstration&&view!=L"edit"&&i==10){
                row.Insert(L"folder",JsonValue::CreateBooleanValue(true));Put(row,L"label",std::wstring(L"Windows 工具"));
            }
            if(view==L"edit"&&i%3==0)row.Insert(L"active",JsonValue::CreateBooleanValue(true));
        }
        if(view!=L"edit")addShortcuts(rows);
        add(L"apps-power",L"电源");data.Insert(L"rows",rows);root.Insert(L"data",data);return root;
    };
    auto row=[&](std::wstring_view id)->PopupRow const & {
        auto found=std::find_if(menu.rows.begin(),menu.rows.end(),[&](auto const &r){return r.id==id;});
        expect(found!=menu.rows.end(),"Missing start menu fixture row");return *found;
    };
    auto visibleCount=[&](){return std::count_if(menu.rows.begin(),menu.rows.end(),[](auto const &r){return NativeAppsPanel::IsTile(r)&&!r.offscreen;});};
    auto checkFooter=[&](){
        auto const &power=row(L"apps-power");
        expect(!power.offscreen&&power.label==L"电源"&&power.rect.right==menu.width-NativeAppsPanel::Inset&&
            power.rect.right-power.rect.left==NativeAppsPanel::FooterButtonSize,
            "Power is not a named square button at the right edge");
        float previousRight=NativeAppsPanel::Inset;
        for(auto const &[icon,label]:footerShortcuts){
            auto const &shortcut=row(std::wstring(NativeAppsPanel::ShortcutPrefix)+icon);
            auto const &r=shortcut.rect;
            expect(NativeLucideAssets::Svg.contains(icon)&&!shortcut.offscreen&&shortcut.label==label&&
                r.left>=previousRight&&r.right<=power.rect.left&&r.top==power.rect.top&&r.bottom==power.rect.bottom&&
                menu.Hit((r.left+r.right)/2,(r.top+r.bottom)/2)==&shortcut-menu.rows.data(),
                "Shortcut order, local glyph or pointer target differs");
            previousRight=r.right;
        }
    };

    menu.packet=packet(0,96,240,L"favorites");menu.BuildRows();
    checkFooter();
    expect(menu.MaterialTier()==NativeMaterial::Panel&&std::abs(menu.MaterialRadius()-NativeMetrics::FloatingRadius)<.01f,"Start panel material contract changed");
    expect(NativeAppsPanel::IconSize==34&&visibleCount()==48,"Start app icons or compact grid density changed");
    expect(row(L"apps-power").rect.top>=menu.height-NativeAppsPanel::Footer&&!row(L"apps-power").offscreen,"Power is inaccessible");
    expect(row(L"apps-scroll").offscreen,"Transport control appeared on screen");
    menu.ScrollApps(2);
    expect(menu.scroll==2&&row(L"app:0").offscreen&&!row(L"app:16").offscreen&&visibleCount()==48,"Scroll did not advance by two complete grid rows");
    expect(row(L"apps-power").rect.top>=menu.height-NativeAppsPanel::Footer,"Power scrolls with the app grid");
    menu.appsPendingScroll=12;
    menu.packet=packet(80,96,240,L"favorites");menu.BuildRows();
    expect(menu.appsPendingScroll<0&&menu.scroll==12&&!row(L"app:96").offscreen&&row(L"app:95").offscreen&&visibleCount()==48,
        "Loading another app window did not land at the requested row");
    menu.ScrollApps(14);
    expect(!row(L"app:112").offscreen&&row(L"app:111").offscreen,"Second loaded window cannot scroll");

    int samples=static_cast<int>(std::size(examples));
    menu.scroll=0;menu.packet=packet(0,samples,samples,L"favorites",true);menu.BuildRows();
    // Decode the packaged artwork at the size requested by the 200% fixture.
    const UINT iconPixels=static_cast<UINT>(NativeAppsPanel::IconSize*2);
    com_ptr<ID2D1DeviceContext> receiver;check_hresult(app.graphics.d2d->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,receiver.put()));
    for(int i=0;i<samples;++i){
        if(i==3)continue;
        auto file=std::filesystem::path(L"assets/honor-icons/library/DockIcon-白底")/(std::wstring(examples[i].art)+L".png");
        com_ptr<IWICBitmapDecoder> decoder;
        if(FAILED(app.graphics.wic->CreateDecoderFromFilename(file.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnDemand,decoder.put())))continue;
        com_ptr<IWICBitmapFrameDecode> frame;check_hresult(decoder->GetFrame(0,frame.put()));
        com_ptr<IWICBitmapScaler> scaler;check_hresult(app.graphics.wic->CreateBitmapScaler(scaler.put()));
        check_hresult(scaler->Initialize(frame.get(),iconPixels,iconPixels,WICBitmapInterpolationModeHighQualityCubic));
        com_ptr<IWICFormatConverter> converter;check_hresult(app.graphics.wic->CreateFormatConverter(converter.put()));
        check_hresult(converter->Initialize(scaler.get(),GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom));
        Icon asset;check_hresult(receiver->CreateBitmapFromWicBitmap(converter.get(),nullptr,asset.bitmap.put()));
        asset.bytes=static_cast<size_t>(iconPixels)*iconPixels*4;menu.appearanceIcons.bytes+=asset.bytes;
        if(i>=4&&i<=7)menu.appearanceIcons.Store(L"apps-folder-icon:"+std::to_wstring(i),asset);
        menu.appearanceIcons.values.emplace(L"app:"+std::to_wstring(i),std::move(asset));
    }
    auto picture=[&](std::wstring const &name,bool dark,float dpi=192.f){
        menu.dark=dark;AppearancePng(app.graphics,output+L"/"+name+L".png",menu.width,menu.height,dpi,[&](auto c){
            NativePaint background(c,app.graphics,dark);background.Fill({0,0,menu.width,menu.height},D2D1::ColorF(dark?0x32618a:0x7bb5e1));
            menu.PaintPreview70(c);
        });
    };
    picture(L"start-pinned-light",false);
    expect(menu.appearanceIcons.values.at(L"@apps-windows-folder").bitmap!=nullptr,
        "Windows Programs folder did not render its native stock icon");
    auto pinsWithRecent=menu.packet.GetNamedObject(L"data").GetNamedArray(L"rows");
    for(int index=0;index<4;++index){
        JsonObject recent;
        Put(recent,L"id",L"apps-recent:"+std::to_wstring(index));
        Put(recent,L"label",L"最近的文档 "+std::to_wstring(index+1));
        pinsWithRecent.Append(recent);
    }
    menu.BuildRows();
    auto const &firstRecent=row(L"apps-recent:0");
    auto const &secondRecent=row(L"apps-recent:1");
    auto const &lastRecent=row(L"apps-recent:3");
    expect(!firstRecent.offscreen&&!lastRecent.offscreen&&firstRecent.rect.top==secondRecent.rect.top&&
        firstRecent.rect.right<secondRecent.rect.left&&firstRecent.rect.top-NativeAppsPanel::RecentHeading>=menu.appsRootGrid.viewport.bottom&&
        lastRecent.rect.bottom<menu.height-NativeAppsPanel::Footer&&
        menu.Hit(firstRecent.rect.left+12,firstRecent.rect.top+12)==&firstRecent-menu.rows.data(),
        "Recent items overlapped pinned apps, navigation or each other");
    picture(L"start-recent-light",false);
    menu.width=408;menu.height=420;menu.BuildRows();
    expect(!row(L"apps-recent:3").offscreen&&row(L"apps-recent:0").rect.top<row(L"apps-recent:1").rect.top&&
        visibleCount()>=menu.appsRootGrid.columns,"A narrow Start menu lost its recents or first pinned row");
    picture(L"start-recent-narrow-dark",true,144.f);
    menu.width=804;menu.height=NativeAppsPanel::Height;menu.BuildRows();
    auto position=[&](std::wstring_view id){return static_cast<int>(&row(id)-menu.rows.data());};
    int source=position(L"app:0"),target=position(L"app:1"),group=position(L"app:3");
    expect(menu.AppsDragSource(source)&&menu.AppsDragSource(group),"Pinned apps and folders can be reordered");
    expect(!menu.AppMenuRows(group).Size(),"Folder tile offers app installation operations");
    menu.pressedTray=source;menu.trayDragging=true;auto const hit=menu.rows[target].rect;
    menu.MoveAppsDrag((hit.left+hit.right)/2,(hit.top+hit.bottom)/2);
    expect(menu.appsGroupDragging&&menu.appsDropHover==target,"Drag target did not receive selection feedback");
    picture(L"start-drop-light",false);
    menu.MoveAppsDrag(hit.right-3,(hit.top+hit.bottom)/2);
    expect(menu.appsDrop.action==NativeAppsPanel::MoveAfter&&menu.appsRootShift.gap.right>0&&
        menu.appsRootShift.destinations.at(target).left<menu.rows[target].rect.left,"Adjacent icons did not make room for the drop");
    menu.MoveAppsDrag(0,0);
    expect(menu.appsDropHover==-1&&menu.ReleaseAppsPress(-1,0,0)&&!menu.appsGroupDragging&&menu.pressedTray==-1,
        "Dropping outside the grid did not cancel the gesture");

    auto withFolder=packet(0,samples,samples,L"favorites",true);
    auto data=withFolder.GetNamedObject(L"data");auto entries=data.GetNamedArray(L"rows");
    Put(data,L"appsFolderId",std::wstring(L"app:3"));Put(data,L"appsFolderTitle",std::wstring(L"办公"));
    Put(data,L"appsFolderTotal",2);data.Insert(L"appsCanMoveMembers",JsonValue::CreateBooleanValue(true));
    for(auto id:{L"app:inside:0",L"app:inside:1",L"apps-folder-close",L"apps-folder-edit",L"apps-folder-title"}){
        JsonObject item;Put(item,L"id",std::wstring(id));Put(item,L"label",std::wstring(id==std::wstring_view(L"app:inside:0")?L"Word":L"Excel"));entries.Append(item);
    }
    menu.width=NativeAppsPanel::Width;menu.height=NativeAppsPanel::Height;menu.packet=withFolder;menu.BuildRows();
    expect(menu.AppsFolderOpen()&&!row(L"app:0").offscreen&&!row(L"app:inside:0").offscreen,"Opened folder replaced the background pinned grid");
    expect(row(L"search").rect.top<menu.appsFolderBounds.top&&menu.Hit(row(L"app:0").rect.left+2,row(L"app:0").rect.top+2)<0,
        "Folder hid search or left underlying pins active");
    menu.pressedTray=position(L"app:inside:0");menu.trayDragging=true;
    auto rail=row(L"app:0").rect;
    menu.MoveAppsDrag(rail.left+5,(rail.top+rail.bottom)/2);
    expect(menu.appsDrop.action==NativeAppsPanel::ExtractBefore&&menu.appsRootShift.gap.right>0,
        "Dragging out did not prepare an insertion slot in the background");
    menu.ResetAppsDrag();
    picture(L"start-expanded-dark",true);
    menu.appsRenaming=true;
    picture(L"start-rename-light",false);
    picture(L"start-rename-dark",true);
    menu.appsRenaming=false;

    menu.packet=packet(0,16,16,L"edit",true);menu.BuildRows();
    expect(!row(L"folder-name").offscreen&&!row(L"apps-folder-save").offscreen&&!row(L"apps-folder-remove").offscreen,
        "Folder editor controls are missing");
    expect(row(L"app:0").active&&row(L"folder-name").rect.bottom<row(L"app:0").rect.top,"Folder selection or spacing is incorrect");
    expect(!menu.AppsDragSource(position(L"app:0")),"Folder editor must keep its click-to-select behavior");
    picture(L"start-edit-dark",true);

    auto searchPacket=JsonObject::Parse(LR"({"data":{"appsView":"search","appsSearchName":"QQ","appsSearchCategoryName":"应用","appsSearchCategoryId":"apps","appsSearchRow":"search-result:qq","rows":[{"id":"search","label":"QQ","control":"text"},{"id":"apps-search-submit","label":"资源管理器"},{"id":"apps-search-web","label":"在浏览器中搜索"},{"id":"apps-search-back","label":"返回"},{"id":"search-filter:all","label":"全部","active":true},{"id":"search-filter:apps","label":"应用"},{"id":"search-filter:files","label":"文件"},{"id":"search-filter:folders","label":"文件夹"},{"id":"search-filter:photos","label":"照片"},{"id":"search-result:qq","label":"QQ","detail":"应用","searchCategory":"apps","active":true},{"id":"search-result:music","label":"QQ 音乐","detail":"应用","searchCategory":"apps"},{"id":"search-result:document","label":"QQ 导出记录.docx","detail":"示例文档","searchCategory":"files"},{"id":"apps-search-open","label":"打开"},{"id":"apps-power","label":"电源"}]}})");
    addShortcuts(searchPacket.GetNamedObject(L"data").GetNamedArray(L"rows"));
    menu.packet=searchPacket;menu.BuildRows();
    checkFooter();
    auto checkWebSearch=[&]{
        auto const &search=row(L"search"),&explorer=row(L"apps-search-submit"),&web=row(L"apps-search-web");
        auto r=web.rect;
        expect(!web.offscreen&&web.label==L"在浏览器中搜索"&&search.rect.right<explorer.rect.left&&explorer.rect.right<r.left&&
            search.rect.right-search.rect.left>=95&&menu.Hit((r.left+r.right)/2,(r.top+r.bottom)/2)==position(web.id),
            "Browser search is clipped or overlaps the other search controls");
    };
    checkWebSearch();
    auto searchRows=searchPacket.GetNamedObject(L"data").GetNamedArray(L"rows");
    for(auto const &entry:searchRows){
        auto value=entry.GetObject();auto id=Str(value,L"id");
        if(id==L"search-result:qq"){Put(value,L"startPin",std::wstring(L"available"));value.Insert(L"canRunAs",JsonValue::CreateBooleanValue(true));}
        if(id==L"search-result:qq"||id==L"search-result:document")value.Insert(L"hasLocation",JsonValue::CreateBooleanValue(true));
    }
    auto hasAction=[](JsonArray const &commands,NativeAppsPanel::ContextAction action){
        return std::any_of(commands.begin(),commands.end(),[&](auto const &item){
            return Str(item.GetObject(),L"id")==std::to_wstring(static_cast<int>(action));
        });
    };
    using NativeAppsPanel::ContextAction;
    auto appMenu=menu.AppMenuRows(position(L"search-result:qq"));
    auto fileMenu=menu.AppMenuRows(position(L"search-result:document"));
    expect(hasAction(appMenu,ContextAction::PinStart)&&hasAction(appMenu,ContextAction::RunAs)&&
        hasAction(appMenu,ContextAction::PinDock)&&hasAction(appMenu,ContextAction::OpenLocation),
        "Search application options are missing");
    expect(fileMenu.Size()==3&&hasAction(fileMenu,ContextAction::CopyPath)&&!hasAction(fileMenu,ContextAction::RunAs),
        "File results offered application operations or lost Copy path");
    app.popup=std::make_unique<NativePopup>(app);
    app.popup->kind=menu.kind;app.popup->visible=true;
    app.popup->iconRequests={L"finished",L"pending",L"apps-recent:waiting"};app.popup->pendingAppearanceIcons={L"pending"};
    app.Packet(R"({"type":"icons-ready"})");
    expect(app.popup->iconRequests==std::set<std::wstring>{L"finished"}&&app.popup->pendingAppearanceIcons.empty(),
        "The icon completion packet retried more than the pending Start icons");
    app.popup->kind=L"@magic/notifications";app.popup->iconRequests={L"legacy"};
    app.Packet(R"({"type":"icons-ready"})");
    expect(app.popup->iconRequests.empty(),"Popup file icons lost their existing retry path");
    app.popup.reset();
    expect(row(L"search").rect.top<row(L"search-filter:all").rect.top&&
        row(L"search-filter:all").rect.bottom<row(L"search-result:qq").rect.top&&
        row(L"search-result:qq").rect.right<row(L"apps-search-open").rect.left,
        "Search results or details overlap a permanent control");
    expect(row(L"search-result:qq").active&&!menu.AppsFolderOpen(),"Search selection retained stale folder state");
    if(auto appIcon=menu.appearanceIcons.values.find(L"app:25");appIcon!=menu.appearanceIcons.values.end())
        menu.appearanceIcons.values.emplace(L"search-result:qq",appIcon->second);
    if(auto appIcon=menu.appearanceIcons.values.find(L"app:4");appIcon!=menu.appearanceIcons.values.end())
        menu.appearanceIcons.values.emplace(L"search-result:music",appIcon->second);
    auto searchData=searchPacket.GetNamedObject(L"data");
    auto searchExample=searchRows.GetAt(static_cast<UINT>(position(L"search-result:qq"))).GetObject();
    std::wstring longName=L"搜索结果––桌面反馈记录 "+std::wstring(110,L'界')+L".png";
    std::wstring longPath=LR"(C:\Users\Demo\Desktop\Reports\)"+std::wstring(220,L'界');
    Put(searchExample,L"label",longName);Put(searchExample,L"detail",longPath);
    Put(searchData,L"appsSearchName",longName);Put(searchData,L"appsSearchPath",longPath);
    menu.BuildRows();
    auto [titleBounds,pathBounds]=NativeAppsPanel::SearchResultTextBounds(row(L"search-result:qq").rect);
    NativePaint checkText(receiver.get(),app.graphics,false);
    auto checkTwoLines=[&](std::wstring const &text,D2D1_RECT_F box,float size){
        auto layout=NativeAppsPanel::SearchTextLines(checkText,text,box,size,400);
        DWRITE_LINE_METRICS first{},second{};UINT32 firstCount=0,secondCount=0;
        expect(layout[0]&&layout[1]&&SUCCEEDED(layout[0]->GetLineMetrics(&first,1,&firstCount))&&
            SUCCEEDED(layout[1]->GetLineMetrics(&second,1,&secondCount))&&firstCount==1&&secondCount==1&&
            !first.isTrimmed&&second.isTrimmed&&first.height+second.height<=box.bottom-box.top,
            "Long Search row does not reserve two full lines and end with an ellipsis");
    };
    checkTwoLines(longName,titleBounds,NativePanelType::Body);
    checkTwoLines(longPath,pathBounds,NativePanelType::Caption);
    picture(L"start-search-results-light",false);

    menu.width=320;menu.height=420;
    JsonObject notice;Put(notice,L"id",std::wstring(L"apps-search-status"));
    Put(notice,L"label",std::wstring(L"正在搜索本机文件…"));Put(notice,L"control",std::wstring(L"label"));
    searchPacket.GetNamedObject(L"data").GetNamedArray(L"rows").Append(notice);
    menu.BuildRows();
    checkFooter();
    checkWebSearch();
    expect(row(L"apps-search-status").rect.bottom<=row(L"search-result:qq").rect.top&&
        row(L"apps-shortcut:folder-open").rect.right<row(L"apps-search-open").rect.left&&
        row(L"apps-search-open").rect.right<row(L"apps-power").rect.left,
        "Narrow search footer overlaps its action or status");
    picture(L"start-search-narrow-dark",true,288.f);

    for(unsigned i=searchRows.Size();i>0;--i){
        auto id=Str(searchRows.GetAt(i-1).GetObject(),L"id");
        if(id.starts_with(L"search-result:")||id==L"apps-search-open")searchRows.RemoveAt(i-1);
    }
    Put(notice,L"label",std::wstring(L"没有匹配的结果"));
    menu.BuildRows();
    checkWebSearch();
    picture(L"start-search-web-empty-dark",true,192.f);

    menu.width=804;menu.height=NativeAppsPanel::Height;menu.scroll=0;
    auto categoryPacket=packet(0,6,6,L"all");
    auto allData=categoryPacket.GetNamedObject(L"data");
    auto allRows=allData.GetNamedArray(L"rows");
    auto addViewControl=[&](wchar_t const *id,wchar_t const *label){
        JsonObject setting;Put(setting,L"id",std::wstring(id));Put(setting,L"label",std::wstring(label));allRows.Append(setting);return setting;
    };
    addViewControl(L"apps-display",L"视图 · 类别");
    Put(allData,L"appsMode",std::wstring(L"category"));Put(allData,L"appsModePreference",std::wstring(L"follow"));
    wchar_t const *categories[]={L"影音",L"办公工具",L"开发工具",L"网络与通信",L"打包应用",L"其他应用"};
    size_t categoryIndex=0;
    for(auto const &value:allRows){
        auto tile=value.GetObject();
        if(!Str(tile,L"id").starts_with(L"app:"))continue;
        Put(tile,L"folderKind",std::wstring(L"category"));Put(tile,L"label",std::wstring(categories[categoryIndex++]));
        tile.Insert(L"folder",JsonValue::CreateBooleanValue(true));
        JsonArray previews;
        for(int member:{4,5,6,7,4,5,6}){
            JsonObject preview;Put(preview,L"id",L"apps-folder-icon:"+std::to_wstring(member));previews.Append(preview);
        }
        tile.Insert(L"folderIcons",previews);
    }
    menu.packet=categoryPacket;menu.BuildRows();
    expect(menu.appsRootGrid.columns==6&&menu.AppsDragSource(position(L"app:3"))==false&&
        !row(L"apps-display").offscreen&&menu.AppMenuRows(position(L"app:3")).Size()==0,
        "An All Apps category changed pinned folders or gained a file context menu");
    picture(L"start-all-category",false,144.f);

    NativePopup selector(app);selector.kind=L"@magic/context-menu";selector.materialPreview=true;
    wchar_t const *preferences[]={L"follow",L"category",L"grid",L"list"};
    wchar_t const *icons[]={L"app-window",L"blocks",L"layout-grid",L"layout-list"};
    for(int choice=0;choice<4;++choice){
        Put(allData,L"appsModePreference",std::wstring(preferences[choice]));
        auto values=menu.AppsSelectorRows(false);
        expect(values.Size()==4,"Start view menu lost a view choice");
        auto layout=NativeContextLayout::Measure(NativeContextStyle::Items(values),false,false,500,500,196);
        selector.width=layout.width;selector.height=layout.height;
        JsonObject content;content.Insert(L"rows",values);selector.packet=JsonObject{};selector.packet.Insert(L"data",content);
        selector.BuildContextRows();
        for(int i=0;i<4;++i){
            auto const &item=selector.rows[i];
            expect(item.id==std::to_wstring(i)&&NativeContextStyle::Icon(item.id,item.detail)==icons[i]&&item.active==(i==choice),
                "Start view choice lost its icon or selection when parsed by the real menu");
        }
        for(bool dark:{false,true})for(float dpi:{96.f,144.f,192.f}){
            selector.dark=dark;selector.dpi=dpi;
            auto path=output+L"/start-view-"+preferences[choice]+(dark?L"-dark-":L"-light-")+
                std::to_wstring(static_cast<int>(dpi))+L".png";
            AppearancePng(app.graphics,path,selector.width,selector.height,dpi,[&](auto dc){selector.PaintContext(dc);});
        }
    }

    menu.packet=packet(0,8,8,L"all");
    allData=menu.packet.GetNamedObject(L"data");allRows=allData.GetNamedArray(L"rows");
    Put(allData,L"appsMode",std::wstring(L"grid"));
    auto viewControl=addViewControl(L"apps-display",L"视图 · 网格");
    addViewControl(L"apps-index",L"字母索引");
    allData.Insert(L"appsAlphabet",JsonArray::Parse(LR"([{"label":"A","count":3},{"label":"B","count":5}])"));
    menu.BuildRows();
    expect(menu.appsLetterHeadings.size()==2&&menu.appsRootGrid.columns==6&&
        row(L"app:0").rect.top==row(L"app:1").rect.top&&row(L"app:3").rect.top>row(L"app:2").rect.bottom&&
        !row(L"apps-index").offscreen,
        "Alphabetical grid failed to keep its group headers and index");
    picture(L"start-all-grid",false,144.f);

    Put(allData,L"appsMode",std::wstring(L"list"));
    Put(viewControl,L"label",std::wstring(L"视图 · 列表"));
    menu.BuildRows();
    expect(menu.appsRootGrid.columns==1&&row(L"app:0").rect.left==row(L"app:1").rect.left&&
        row(L"app:1").rect.top>row(L"app:0").rect.bottom&&
        menu.Hit(row(L"app:7").rect.left+12,row(L"app:7").rect.top+12)==position(L"app:7"),
        "Alphabetical list did not keep full-row activation targets");
    picture(L"start-all-list",false,144.f);

    auto longList=packet(0,96,240,L"all");
    auto longData=longList.GetNamedObject(L"data");
    Put(longData,L"appsMode",std::wstring(L"list"));
    longData.Insert(L"appsAlphabet",JsonArray::Parse(LR"([{"label":"A","count":10},{"label":"B","count":110},{"label":"C","count":120}])"));
    menu.packet=longList;menu.BuildRows();
    menu.ScrollApps(150);
    expect(menu.appsPendingScroll==150&&menu.scroll==0,"Long All Apps list did not request its unloaded page");
    auto nextList=packet(130,96,240,L"all");
    Put(nextList.GetNamedObject(L"data"),L"appsMode",std::wstring(L"list"));
    nextList.GetNamedObject(L"data").Insert(L"appsAlphabet",longData.GetNamedArray(L"appsAlphabet"));
    menu.packet=nextList;menu.BuildRows();
    expect(menu.appsPendingScroll<0&&menu.scroll==150&&!row(L"app:147").offscreen&&row(L"app:146").offscreen,
        "Loaded All Apps window did not land at the requested letter-relative row");
    menu.scroll=0;

    auto normal=NativeAppsPanel::Size(1600,960,2,false),narrow=NativeAppsPanel::Size(670,440,2,false);
    expect(normal.width==989&&std::abs(normal.height-734.4f)<.01f&&narrow.width<=646&&narrow.height<=416&&
        normal.width*normal.height*16<=NativeAppsPanel::SurfaceBudget,"Expanded panel bounds failed at 200 percent");
    auto iconFile=std::filesystem::path(output)/L"cache-fixture.png";
    AppearancePng(app.graphics,iconFile.wstring(),256,256,96,[&](auto c){
        NativePaint p(c,app.graphics,false);p.Fill({1,1,255,255},D2D1::ColorF(0x2879ed),20);
    });
    std::ifstream input(iconFile,std::ios::binary);
    std::vector<BYTE> bytes((std::istreambuf_iterator<char>(input)),std::istreambuf_iterator<char>());
    DWORD encodedLength=0;
    constexpr DWORD base64=CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF;
    expect(!bytes.empty()&&CryptBinaryToStringW(bytes.data(),static_cast<DWORD>(bytes.size()),base64,nullptr,&encodedLength),
        "Start cache fixture PNG could not be encoded");
    std::wstring encoded(encodedLength,L'\0');
    expect(CryptBinaryToStringW(bytes.data(),static_cast<DWORD>(bytes.size()),base64,encoded.data(),&encodedLength)!=FALSE,
        "Start cache fixture PNG encoding failed");
    encoded.resize(encodedLength);
    auto startPacket=packet(0,samples,samples,L"favorites");
    auto startRows=startPacket.GetNamedObject(L"data").GetNamedArray(L"rows");
    auto imagePath=[](std::wstring const &id){return L"C:\\fixture\\"+id.substr(4)+L".png";};
    for(auto const &value:startRows){
        auto tile=value.GetObject();auto id=Str(tile,L"id");
        if(!id.starts_with(L"app:"))continue;
        Put(tile,L"image",imagePath(id));Put(tile,L"imageVersion",std::wstring(L"ready"));
        Put(tile,L"iconPng",encoded);
    }
    NativePopup reopened(app);reopened.kind=menu.kind;reopened.width=804;reopened.height=NativeAppsPanel::Height;reopened.dpi=144;
    {
        NativePopup original(app);original.kind=reopened.kind;original.width=reopened.width;original.height=reopened.height;original.dpi=reopened.dpi;
        original.packet=startPacket;original.BuildRows();
        expect(app.startIcons.values.size()==40&&app.startIcons.bytes<=40*53*53*4,
            "First pinned viewport did not retain 40 device-density icons");
    }
    reopened.packet=startPacket;reopened.BuildRows();
    size_t firstFrameIcons=reopened.appearanceIcons.values.size(),firstFrameBytes=app.startIcons.bytes;
    expect(firstFrameIcons==40&&reopened.appearanceIcons.values.at(L"app:0").bitmap.get()==app.startIcons.values.at(L"app:0").icon.bitmap.get(),
        "First draw after reopening must reuse the retained raster without requesting an icon");
    {
        NativePopup denser(app);denser.kind=reopened.kind;denser.width=reopened.width;denser.height=reopened.height;denser.dpi=192;
        denser.packet=startPacket;denser.BuildRows();
        expect(denser.appearanceIcons.values.empty(),"A lower density retained raster was reused on another monitor");
    }
    for(auto const &value:startRows)if(Str(value.GetObject(),L"id")==L"app:0")
        Put(value.GetObject(),L"imageVersion",std::wstring(L"changed"));
    app.startIcons.Invalidate(L"C:\\FIXTURE\\1.PNG");
    NativePopup refreshed(app);refreshed.kind=reopened.kind;refreshed.width=reopened.width;refreshed.height=reopened.height;refreshed.dpi=reopened.dpi;
    refreshed.packet=startPacket;refreshed.BuildRows();
    expect(refreshed.appearanceIcons.values.size()==38&&!refreshed.appearanceIcons.values.contains(L"app:0")&&
        !refreshed.appearanceIcons.values.contains(L"app:1"),"Changed sources must be requested again");
    auto retained=app.startIcons.values.at(L"app:2");
    for(size_t index=0;index<NativeStartIconCache::MaxEntries;++index)
        app.startIcons.Remember(std::to_wstring(index),retained);
    expect(app.startIcons.values.size()==NativeStartIconCache::MaxEntries&&app.startIcons.bytes<=NativeStartIconCache::MaxBytes,
        "Retained Start icons exceeded their entry or pixel budget");
    std::ofstream report{std::filesystem::path(output)/L"checks.json"};
    report<<"{\"allPass\":true,\"checks\":"<<passed<<",\"visibleTiles\":40,\"reopenedFirstFrameIcons\":"<<firstFrameIcons
        <<",\"retainedStartIconBytes\":"<<firstFrameBytes<<",\"formalDesktopLoaded\":false,\"powerActionsExecuted\":false}";
    return 0;
}
