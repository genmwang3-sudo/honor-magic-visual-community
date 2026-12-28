#pragma once
#include "native-r3-card-layout-checks.h"
// Production painters, synthetic data and offscreen D2D targets only. No real
// desktop, clipboard, media control, device action, network or application open.
inline int CheckCardRedesign(std::wstring const &output){
    std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.components=true;app.model.synthetic=true;app.model.preferences=JsonObject{};app.model.saverKnown=true;app.model.saverActive=false;
    int checks=0,images=0;auto check=[&](bool pass,char const *message){if(!pass){std::ofstream(std::filesystem::path(output)/L"failure.txt")<<checks<<" "<<message;throw std::runtime_error(message);}++checks;};
    app.model.cardData=JsonObject::Parse(LR"({"cpu":9,"gpu":47,"memory":{"total":34359738368,"free":13743895347},"disks":[{"total":1507533520896,"free":301506704179}]})");
    app.model.mediaData=JsonObject::Parse(LR"({"available":true,"hasSession":true,"id":"fixture-player","trackId":"fixture-track","appId":"QQMusic.exe","title":"月光的赞美诗 Moonlight's Serene Benediction","artist":"HOYO-MiX","status":4,"canPlay":true,"canPause":true,"canPrevious":true,"canNext":true,"canSeek":true,"seekMinMs":0,"seekMaxMs":247000,"positionMs":84000,"durationMs":247000})");
    Put(app.model.mediaData,L"observedTick",static_cast<double>(GetTickCount64()));
    app.model.todoData=JsonObject::Parse(LR"({"items":[{"id":"a","text":"晨跑 3 公里","order":1,"priority":"normal","done":false},{"id":"b","text":"准备晨会资料","order":2,"priority":"urgent","done":false},{"id":"c","text":"回复客户报价邮件","order":3,"priority":"urgent","done":false},{"id":"d","text":"整理本周会议纪要","order":4,"priority":"relaxed","done":false},{"id":"e","text":"阅读半小时","order":5,"priority":"normal","done":false},{"id":"f","text":"更新项目进度","order":6,"priority":"normal","done":false},{"id":"g","text":"晚上散步","order":7,"priority":"relaxed","done":false}]})");
    JsonArray hot;for(int i=0;i<12;++i){JsonObject row;Put(row,L"id",L"fixture-"+std::to_wstring(i));Put(row,L"rank",static_cast<double>(i+1));Put(row,L"word",i?L"示例热搜内容 · 检查长文本与标签布局":L"第一条示例热搜");Put(row,L"heat",static_cast<double>(500000-i*20000));Put(row,L"badge",i%3?L"热":L"新");hot.Append(row);}app.model.weiboData=JsonObject{};app.model.weiboData.Insert(L"entries",hot);Put(app.model.weiboData,L"updatedAt",std::wstring(L"12:30"));
    JsonObject entry;entry.Insert(L"data",Nov10Weather());app.model.weatherData=JsonObject{};app.model.weatherData.Insert(L"37.50914,122.11356",entry);
    JsonObject air;JsonArray quality;for(int i=0;i<5;i++){JsonObject row;Put(row,L"date",L"2026-11-"+std::to_wstring(10+i));Put(row,L"label",i%2?L"一般":L"良好");Put(row,L"value",static_cast<double>(i%2?62:35));quality.Append(row);}air.Insert(L"days",quality);entry.Insert(L"airQuality",air);
    app.model.honorSignedIn=true;app.model.honorData=JsonObject{};JsonArray services;for(int i=0;i<12;i++){JsonObject row;Put(row,L"id",L"fixture-service-"+std::to_wstring(i));Put(row,L"index",static_cast<double>(i));Put(row,L"name",std::vector<std::wstring>{L"电脑管家",L"YOYO Claw",L"YOYO 会议",L"全屏截图",L"触控板设置",L"猎人营地",L"显示器护眼",L"示例服务"}[i%8]);Put(row,L"group",L"本机服务");Put(row,L"status",L"可用");row.Insert(L"available",JsonValue::CreateBooleanValue(true));services.Append(row);}app.model.honorData.Insert(L"items",services);
    app.model.handoffData=JsonArray{};app.model.handoffData.Append(JsonObject::Parse(LR"({"id":"fixture","chars":46,"files":1,"images":0,"flow":[{"t":"text","v":"把这段文本和压缩包一起交给 Codex：先检查卡片圆角，再检查长标题省略。\n"},{"t":"file","ext":"ZIP","kind":"file"}]})"));
    app.model.bilibiliData=JsonObject::Parse(LR"({"available":true,"loggedIn":true,"accountName":"很长的账号名称用于检查标题是否完整省略","unread":1234,"updatedText":"2 小时前","dynamic":[{"author":"很长的动态发布者名称","tag":"video","tagLabel":"视频","text":"长标题测试：混排文字 English 与长内容应当在预留区域内完整排版","when":"59 分钟前"},{"author":"另一个发布者名称","tag":"article","tagLabel":"专栏文章","text":"第二条动态，检查右侧时间和正文边界","when":"1 小时前"},{"author":"动态发布者","tag":"live","tagLabel":"直播","text":"第三条动态文本","when":"昨天 18:00"},{"author":"最后一个发布者","tag":"video","tagLabel":"视频","text":"第四条动态文本","when":"2 天前"}]})");
    Board board;board.id=L"card-redesign-fixture";board.stepX=board.stepY=NativeCardGeometry::Cell;board.originX=board.originY=0;app.model.boards.push_back(board);Window window(app,board.id);window.width=1800;window.height=1200;
    app.model.desktopRuntime=true;window.pageLayer=app.graphics.compositor.CreateContainerVisual();
    struct Spec{wchar_t const *type;int columns,rows;};std::vector<Spec> specs{
        {L"system.clock",2,1},{L"system.clock",4,2},{L"system.calendar",2,2},{L"system.status",2,2},{L"system.storage",2,2},
        {L"system.clipboard-image",2,2},{L"system.clipboard-image",3,2},{L"system.clipboard-image",4,2},
        {L"system.todo",4,2},{L"system.week",4,2},{L"system.week",4,3},{L"system.handoff",4,2},{L"system.handoff",2,2},{L"system.handoff",2,1},
        {L"system.media",4,2},{L"system.media",2,2},{L"system.media",2,1},{L"system.honor-service",4,2},{L"system.honor-service",2,2},
        {L"system.encodeck",4,2},{L"system.weather",2,1},{L"system.weather",2,2},{L"system.weather",4,2},{L"system.weather",4,3},
        {L"system.weibo",4,2},{L"system.weibo",4,3},{L"system.bilibili",4,2}};
    for(bool dark:{false,true})for(auto spec:specs){
        Preview70Theme::systemDark=dark;Tile tile;tile.key=L"card:fixture";tile.card=JsonObject{};Put(tile.card,L"id",std::wstring(L"fixture"));Put(tile.card,L"type",std::wstring(spec.type));Put(tile.card,L"columns",static_cast<double>(spec.columns));Put(tile.card,L"rows",static_cast<double>(spec.rows));
        tile.card.Insert(L"settings",JsonObject::Parse(LR"({"city":"威海","latitude":37.50914,"longitude":122.11356,"fontSize":82})"));
        auto b=app.model.Find(board.id);b->tiles={tile};b->positions={{tile.key,{0,0,spec.columns,spec.rows}}};auto rect=window.CardBounds(tile.key);
        window.SyncCardBackdrops();check(window.cardBackdrops.empty()&&window.cardBackdropBytes==0,"Opaque/text card allocated a per-card backdrop");
        auto allocated=window.RootBounds(tile.key);check(allocated.left==0&&allocated.top==0&&std::abs(allocated.right-(spec.columns*board.stepX-8*board.stepX/96))<.001f,"Visual insets changed the drag/grid origin");
        float gw=spec.columns*NativeCardGeometry::Cell,gh=spec.rows*NativeCardGeometry::Cell;
        check(std::abs(rect.left-NativeCardGeometry::Cell*(1-NativeCardGeometry::WidthRatio))<.0001f,"Card does not use the shared outer inset");check(std::abs(rect.top-9*board.stepX/96)<.001f&&std::abs(gh-rect.bottom-26*board.stepX/96)<.001f,"Card body or reserved title leaves its occupied grid");
        float lane=(NativeCardGeometry::CaptionLine+NativeCardGeometry::CaptionGap)*board.stepX/96;
        check(std::abs(rect.left-(gw-rect.right))<.001f&&std::abs(rect.top+rect.bottom+lane-gh)<.001f&&rect.top>=0,"Card and its reserved caption lane are not centered in the occupied grid");
        check(b->positions.at(tile.key).w==spec.columns&&b->positions.at(tile.key).h==spec.rows,"Visual sizing changed grid occupancy");
        for(float dpi:{96.f,120.f,144.f,192.f,288.f}){window.dpi=dpi;auto size=NativeCardGeometry::RenderContent(tile,rect);for(auto point:{float2{0,0},float2{size.x/2,size.y/2},float2{size.x,size.y}}){
            float px=(rect.left+point.x/size.x*(rect.right-rect.left))*dpi/96,py=(rect.top+point.y/size.y*(rect.bottom-rect.top))*dpi/96;auto hit=NativeCardGeometry::Point(tile,rect,px*96/dpi,py*96/dpi);check(std::abs(hit.x-point.x)<.001f&&std::abs(hit.y-point.y)<.001f,"DPI / nonuniform card transform disagrees with input mapping");}}
        auto name=std::wstring(spec.type).substr(7)+L"-"+(dark?L"dark":L"light")+L"-"+std::to_wstring(spec.columns)+L"x"+std::to_wstring(spec.rows);
        if(std::wstring_view(spec.type)==L"system.storage"){
            auto originalData=app.model.cardData;float originalStep=b->stepX;
            app.model.cardData=JsonObject::Parse(LR"({"memory":{"total":33822867456,"free":11838003610},"disks":[{"total":1507533520896,"free":180904022508}]})");
            bool legacyOverflow=false;
            for(float step:{72.f,96.f,165.5f})for(float rasterDpi:{96.f,144.f,192.f,288.f}){
                b->stepX=b->stepY=step;window.dpi=rasterDpi;auto body=window.CardBounds(tile.key);
                auto image=output+L"/storage-gauge-"+(dark?L"dark-":L"light-")+std::to_wstring(static_cast<int>(step))+L"-dpi"+std::to_wstring(static_cast<int>(rasterDpi))+L".png";
                AppearancePng(app.graphics,image,2*step,2*step,rasterDpi,[&](auto c){
                    auto content=NativeCardGeometry::RenderContent(tile,body);float local=(body.right-body.left)/content.x;
                    c->SetTransform(D2D1::Matrix3x2F::Scale(local,local));NativePaint paint(c,app.graphics,dark);paint.theme.card=true;paint.textFloor=std::max(8.5f,12*window.RootUnit());
                    auto gauge=NativeStorageCard::GaugeFor(paint);auto box=gauge.TextBounds(49.75f);
                    check(gauge.radius>=20&&gauge.center+gauge.radius+gauge.Stroke/2<=170.01f&&gauge.TextRight()>15,"Storage gauge does not fit its card or reserve a separate value column");
                    for(auto value:{L"0%",L"65%",L"88%",L"100%",L"—"}){
                        auto text=paint.CardTextLayout(value,box,gauge.TextSize,600,DWRITE_TEXT_ALIGNMENT_CENTER,1,false,0,false,true);
                        DWRITE_TEXT_METRICS metrics{};check_hresult(text->GetMetrics(&metrics));
                        DWRITE_LINE_METRICS line{};UINT32 lines=0;check_hresult(text->GetLineMetrics(&line,1,&lines));
                        float corner=std::hypot(metrics.widthIncludingTrailingWhitespace/2,metrics.height/2);
                        check(lines==1&&!line.isTrimmed,"Storage percentage was truncated instead of retaining every digit");
                        check(corner+gauge.Stroke/2+1.75f<=gauge.radius,"Storage percentage crosses the inner ring at the actual desktop text floor");
                        if(std::wstring_view(value)==L"100%")legacyOverflow|=corner>14.5f-gauge.Stroke/2;
                    }
                    c->SetTransform(D2D1::Matrix3x2F::Identity());window.PaintCard(c,tile,body);
                });++images;
            }
            check(legacyOverflow,"Storage regression did not exercise the legacy undersized ring");
            b->stepX=b->stepY=originalStep;app.model.cardData=originalData;window.dpi=96;
        }
        AppearancePng(app.graphics,output+L"/"+name+L".png",gw,gh,96,[&](auto c){NativePaint background(c,app.graphics,dark);background.Fill({0,0,gw,gh},D2D1::ColorF(dark?0x1b2a3a:0xdce8f3),0);window.PaintCard(c,tile,rect);});++images;
        for(float rasterDpi:{144.f,192.f,288.f}){window.dpi=rasterDpi;AppearancePng(app.graphics,output+L"/"+name+L"-dpi"+std::to_wstring(static_cast<int>(rasterDpi))+L".png",gw,gh,rasterDpi,[&](auto c){NativePaint background(c,app.graphics,dark);background.Fill({0,0,gw,gh},D2D1::ColorF(dark?0x1b2a3a:0xdce8f3),0);window.PaintCard(c,tile,rect);});++images;}
        if(std::wstring_view(spec.type)==L"system.clock"){
            auto body=D2D1::RectF(0,0,rect.right-rect.left,rect.bottom-rect.top);
            AppearancePng(app.graphics,output+L"/"+name+L"-picker.png",body.right,body.bottom,192,[&](auto c){
                NativePaint background(c,app.graphics,dark);background.Fill(body,D2D1::ColorF(0x363636));
                window.PaintCard(c,tile,body,NativeCardRenderPurpose::Preview);
            });++images;
        }
        if(std::wstring(spec.type)==L"system.weather"){
            auto settings=tile.card.GetNamedObject(L"settings");Put(settings,L"forecastView",L"hourly");
            AppearancePng(app.graphics,output+L"/"+name+L"-hourly.png",gw,gh,96,[&](auto c){NativePaint background(c,app.graphics,dark);background.Fill({0,0,gw,gh},D2D1::ColorF(dark?0x1b2a3a:0xdce8f3),0);window.PaintCard(c,tile,rect);});++images;
        }
        if(std::wstring(spec.type)==L"system.weibo"){float w=spec.columns*96.f-8,h=spec.rows*96.f-8,f=NativeWeiboCard::ReferenceWidth(w)/w;check(NativeWeiboCard::Hit(w-22,20/f,w,h)==-2,"Hot-search refresh hit mismatch");check(NativeWeiboCard::Hit(50/f,h-10/f,w,h)==-3,"Hot-search more link hit mismatch");check(NativeWeiboCard::Hit(80/f,65/f,w,h)==0,"Hot-search first row hit mismatch");}
    }
    // Owned generated PNG exercises the real optional artwork decoder. It is
    // never used by runtime or persisted into a user card or catalog preview.
    auto cover=output+L"/fixture-cover.png";AppearancePng(app.graphics,cover,192,192,96,[&](auto c){NativePaint p(c,app.graphics,false);p.Fill({0,0,192,192},D2D1::ColorF(0x729dc4),0);p.Fill({90,30,192,120},D2D1::ColorF(0xd4b7b8),0);});
    std::ifstream file(std::filesystem::path(cover),std::ios::binary);std::vector<BYTE> bytes((std::istreambuf_iterator<char>(file)),std::istreambuf_iterator<char>());DWORD length=0;check(CryptBinaryToStringW(bytes.data(),static_cast<DWORD>(bytes.size()),CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,nullptr,&length),"Owned cover base64 sizing");std::wstring encoded(length,L'\0');check(CryptBinaryToStringW(bytes.data(),static_cast<DWORD>(bytes.size()),CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,encoded.data(),&length),"Owned cover base64 encoding");encoded.resize(length);
    Put(app.model.mediaData,L"artworkPng",encoded);Put(app.model.mediaData,L"artworkIdentity",L"fixture-cover");LoadNativeMediaArtwork(app,app.model.mediaData);check(app.mediaArtwork&&app.mediaArtworkBytes<=1024*1024,"Actual provider artwork decoding is bounded");auto original=app.mediaArtwork.get();LoadNativeMediaArtwork(app,app.model.mediaData);check(app.mediaArtwork.get()==original,"Unchanged artwork was decoded again");
    Tile media;media.key=L"card:fixture";media.card=JsonObject::Parse(LR"({"id":"fixture","type":"system.media","columns":4,"rows":2,"settings":{}})");
    for(bool dark:{false,true}){Preview70Theme::systemDark=dark;AppearancePng(app.graphics,output+(dark?L"/media-dark-artwork.png":L"/media-light-artwork.png"),662,331,96,[&](auto c){window.PaintCard(c,media,NativeCardGeometry::FromGrid({0,0,662,331},NativeCardGeometry::Cell/96));});++images;}
    NativePopup dockCover(app);dockCover.kind=L"@magic/dock-preview";dockCover.width=NativePreviewMotion::MediaWidth;dockCover.height=NativePreviewMotion::MediaHeight;
    dockCover.packet=JsonObject::Parse(LR"({"data":{"dockMedia":{"trackId":"fixture","playing":true,"title":"专辑封面与播放控制","artist":"测试曲目","canPrevious":true,"canPause":true,"canNext":true},"windows":[]}})");
    dockCover.dockMediaCover=DecodeNativeMediaArtwork(app.graphics,encoded,dockCover.dockMediaCoverBytes,384);
    dockCover.BuildRows();
    check(dockCover.dockMediaCover&&dockCover.dockMediaCoverBytes<=384*384*4,"Dock artwork decode escaped its budget");
    AppearancePng(app.graphics,output+L"/dock-media-hover.png",dockCover.width,dockCover.height,192,[&](auto c){dockCover.PaintDockPreview(c);});
    ++images;
    Put(app.model.mediaData,L"artworkPng",L"invalid-base64");Put(app.model.mediaData,L"artworkIdentity",L"new-track");LoadNativeMediaArtwork(app,app.model.mediaData);check(!app.mediaArtwork&&app.mediaArtworkBytes==0,"Invalid cover kept prior track artwork");Put(app.model.mediaData,L"artworkPng",std::wstring(349529,L'A'));LoadNativeMediaArtwork(app,app.model.mediaData);check(!app.mediaArtwork,"Oversized artwork was accepted");Put(app.model.mediaData,L"artworkPng",L"");LoadNativeMediaArtwork(app,app.model.mediaData);check(!app.mediaArtwork&&app.mediaArtworkEncoded.empty(),"Missing cover did not use a solid fallback");
    JsonObject clock;Put(clock,L"type",L"system.clock");Tile textOnly;textOnly.card=clock;check(NativeCardGeometry::Transparent(textOnly),"Clock acquired a card surface");
    Tile custom;custom.key=L"card:custom";custom.name=L"自定义入口";custom.card=JsonObject::Parse(LR"({"id":"custom","type":"user.fixture","columns":2,"rows":2,"custom":{"tone":"dark","kind":"shortcut","content":{"items":[{"label":"示例入口一"},{"label":"长标题示例入口用于检查布局"}]}}})");
    for(bool dark:{false,true}){Put(custom.card.GetNamedObject(L"custom"),L"tone",dark?L"light":L"dark");AppearancePng(app.graphics,output+(dark?L"/custom-dark-2x2.png":L"/custom-light-2x2.png"),331,331,96,[&](auto c){window.PaintCard(c,custom,NativeCardGeometry::FromGrid({0,0,331,331},NativeCardGeometry::Cell/96));});++images;}
    for(auto kind:{L"text",L"clock",L"countdown",L"shortcut"})for(bool dark:{false,true})for(int columns:{2,4}){
        auto details=custom.card.GetNamedObject(L"custom");Put(details,L"kind",kind);Put(details,L"tone",dark?L"light":L"dark");Put(custom.card,L"columns",columns);Put(custom.card,L"rows",2);
        JsonObject content;Put(content,L"title",L"长标题排版测试用于验证省略和布局边界");Put(content,L"body",std::wstring(160,L'文')+L" English 12345");Put(content,L"bodySize",L"l");Put(content,L"label",L"距离下一次测试验收还有很长的标题");Put(content,L"target",L"2099-12-31");Put(content,L"format",L"hms");Put(content,L"doneText",L"已经完成");content.Insert(L"showSeconds",JsonValue::CreateBooleanValue(true));
        JsonArray shortcuts;for(int i=0;i<6;i++){JsonObject row;Put(row,L"label",L"自定义快捷入口的长名称 "+std::to_wstring(i+1));shortcuts.Append(row);}content.Insert(L"items",shortcuts);details.Insert(L"content",content);
        float width=columns*NativeCardGeometry::Cell;auto name=L"/custom-"+std::wstring(kind)+(dark?L"-dark-":L"-light-")+std::to_wstring(columns)+L"x2-dpi144.png";
        AppearancePng(app.graphics,output+name,width,331,144,[&](auto c){window.PaintCard(c,custom,NativeCardGeometry::FromGrid({0,0,width,331},NativeCardGeometry::Cell/96));});++images;
    }
    // Decode and draw every vector in the reviewed batch and its supplement.
    for(bool dark:{false,true}){AppearancePng(app.graphics,output+(dark?L"/icons-dark.png":L"/icons-light.png"),600,500,192,[&](auto dc){NativePaint p(dc,app.graphics,dark);p.Fill({0,0,600,500},NativeCardSurface::Background(dark),0);int i=0;for(auto const &[name,_]:NativeLucideAssets::Svg){float x=10+(i%20)*29.f,y=10+(i/20)*58.f;check(NativeLucide::Draw(app.graphics,dc,name,{x,y,x+20,y+20},p.theme.Ink()),"Reviewed SVG could not be rendered");++i;}});++images;}
    check(app.graphics.lucide.size()<=160,"SVG cache exceeded its bound");
    auto layout=NativeR3CardLayoutChecks::Run(app,window,output+L"/r3-layout");check(layout.failures==0,"R3 card text lanes or fixed titles failed");checks+=layout.checks;images+=layout.images;
    // Portrait page with the same occupied cells as the r5 feedback. Exercise
    // real layout, plate selection and painting. Never show or sample a window.
    if(!app.graphics.warp&&NativeGlassAvailable()){
        struct HiddenHost { HWND hwnd; ~HiddenHost(){if(hwnd)DestroyWindow(hwnd);} } host{
            CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP,L"STATIC",L"Card material fixture",WS_POPUP,
                            0,0,1600,2560,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr)};
        check(host.hwnd&&!IsWindowVisible(host.hwnd),"Expected a hidden card test host");
        Board sample;sample.id=L"portrait";sample.originX=sample.originY=0;sample.stepX=sample.stepY=94;
        auto add=[&](wchar_t const *type,Place place){
            Tile t;t.key=std::wstring(type)+std::to_wstring(sample.tiles.size());t.card=JsonObject{};
            Put(t.card,L"type",std::wstring(type));Put(t.card,L"id",t.key);
            Put(t.card,L"columns",double(place.w));Put(t.card,L"rows",double(place.h));
            t.card.Insert(L"settings",JsonObject::Parse(LR"({"city":"威海","latitude":37.50914,"longitude":122.11356})"));
            sample.positions[t.key]=place;sample.tiles.push_back(t);
        };
        add(L"system.handoff",{0,0,4,2});add(L"system.bilibili",{0,2,4,2});add(L"system.week",{0,4,4,2});
        add(L"system.encodeck",{0,6,4,2});add(L"system.status",{2,8,2,2});
        add(L"system.weibo",{4,0,4,3});add(L"system.weather",{4,3,4,3});add(L"system.week",{4,6,4,3});
        add(L"system.storage",{0,8,2,2});add(L"system.media",{4,9,4,2});
        app.model.boards.push_back(sample);auto &g=app.graphics;auto before=g.liquid;
        Window portrait(app,sample.id);portrait.hwnd=host.hwnd;portrait.dpi=192;portrait.width=800;portrait.height=1280;
        portrait.rootPixelWidth=1600;portrait.rootPixelHeight=2560;portrait.estimatedSurfaceBytes=1600*2560*4;
        portrait.pageLayer=g.compositor.CreateContainerVisual();portrait.desktop=g.compositor.CreateSpriteVisual();
        portrait.pageLayer.Children().InsertAtTop(portrait.desktop);
        auto levelBefore=g.translucency;
        for(auto level:{NativeTranslucency::Medium,NativeTranslucency::High}){
            g.translucency=level;g.liquid=NativeLiquidOptions{true};g.ClearLiquidResources();
            portrait.desktopStamp.valid=true;
            check(portrait.SyncCardBackdrops()&&!portrait.desktopStamp.valid,"Enabling glass did not invalidate opaque foreground");
            check(portrait.cardBackdrops.size()==10&&portrait.cardBackdropBytes>(8u<<20)&&
                  portrait.AdditionalSurfaceBytes()+portrait.estimatedSurfaceBytes<=SurfaceLimit,"Ten cards must fit together");
            auto builds=g.liquidFieldBuilds;
            check(!portrait.SyncCardBackdrops()&&builds==g.liquidFieldBuilds,"Stable page rebuilt glass");
            for(auto const &tile:sample.tiles){
                check(NativeCardSurface::Glass(portrait,tile,NativeCardRenderPurpose::Desktop)&&
                      !NativeCardSurface::Glass(portrait,tile,NativeCardRenderPurpose::Preview),"Preview leaked desktop material");
                auto r=portrait.CardBounds(tile.key);float width=r.right-r.left,height=r.bottom-r.top;
                auto file=output+L"/plate-"+std::to_wstring(int(level))+L"-"+tile.key+L".png";
                AppearancePng(g,file,width,height,96,[&](auto c){portrait.PaintCard(c,tile,{0,0,width,height});});++images;
                auto pixels=HighGlassCheck::Read(g,file);size_t partial=0;
                for(size_t i=3;i<pixels.rgba.size();i+=4)if(pixels.rgba[i]>20&&pixels.rgba[i]<245)++partial;
                check(partial>size_t(pixels.w)*pixels.h/3,"Card content overpainted its glass");
            }
            g.liquid.enabled=false;g.ClearLiquidResources();
            check(portrait.SyncCardBackdrops()&&portrait.cardBackdrops.empty()&&portrait.cardBackdropBytes==0&&
                  portrait.pageLayer.Children().Count()==1,"Disabled glass retained a backdrop");
        }
        g.liquid=before;g.translucency=levelBefore;g.ClearLiquidResources();
    }
    JsonObject report;report.Insert(L"allPass",JsonValue::CreateBooleanValue(true));Put(report,L"checks",static_cast<double>(checks));Put(report,L"images",static_cast<double>(images));Put(report,L"svgCount",static_cast<double>(NativeLucideAssets::Svg.size()));report.Insert(L"formalDesktopLoaded",JsonValue::CreateBooleanValue(false));report.Insert(L"networkUsed",JsonValue::CreateBooleanValue(false));
    std::ofstream(std::filesystem::path(output)/L"report.json")<<winrt::to_string(report.Stringify());return 0;
}
