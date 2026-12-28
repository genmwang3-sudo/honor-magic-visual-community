#pragma once
inline std::wstring V071OwnedCover(Graphics &g,bool bright,UINT side=384){
    std::vector<BYTE> pixels(side*side*4);
    for(UINT y=0;y<side;y++)for(UINT x=0;x<side;x++){
        size_t at=(y*side+x)*4;bool stripe=(x/32+y/48)%3==0;
        pixels[at]=bright?(stripe?215:245):(stripe?84:36);pixels[at+1]=bright?(stripe?227:241):(stripe?59:23);pixels[at+2]=bright?(stripe?252:228):(stripe?30:13);pixels[at+3]=255;
    }
    com_ptr<IStream> stream;check_hresult(CreateStreamOnHGlobal(nullptr,TRUE,stream.put()));com_ptr<IWICBitmapEncoder> encoder;check_hresult(g.wic->CreateEncoder(GUID_ContainerFormatPng,nullptr,encoder.put()));check_hresult(encoder->Initialize(stream.get(),WICBitmapEncoderNoCache));
    com_ptr<IWICBitmapFrameEncode> frame;check_hresult(encoder->CreateNewFrame(frame.put(),nullptr));check_hresult(frame->Initialize(nullptr));check_hresult(frame->SetSize(side,side));check_hresult(frame->SetResolution(288,288));auto format=GUID_WICPixelFormat32bppBGRA;check_hresult(frame->SetPixelFormat(&format));check_hresult(frame->WritePixels(side,side*4,static_cast<UINT>(pixels.size()),pixels.data()));check_hresult(frame->Commit());check_hresult(encoder->Commit());
    HGLOBAL memory{};check_hresult(GetHGlobalFromStream(stream.get(),&memory));STATSTG stat{};check_hresult(stream->Stat(&stat,STATFLAG_NONAME));auto data=static_cast<BYTE const*>(GlobalLock(memory));DWORD size=0;CryptBinaryToStringW(data,stat.cbSize.LowPart,CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,nullptr,&size);std::wstring encoded(size,L'\0');CryptBinaryToStringW(data,stat.cbSize.LowPart,CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,encoded.data(),&size);GlobalUnlock(memory);encoded.resize(size);return encoded;
}
inline uint64_t V071BitmapHash(Graphics &g,ID2D1Bitmap1 *image){
    com_ptr<ID2D1DeviceContext> c;check_hresult(g.d2d->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,c.put()));auto size=image->GetPixelSize();auto properties=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_CPU_READ|D2D1_BITMAP_OPTIONS_CANNOT_DRAW,D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED),96,96);com_ptr<ID2D1Bitmap1> read;check_hresult(c->CreateBitmap(size,nullptr,0,&properties,read.put()));check_hresult(read->CopyFromBitmap(nullptr,image,nullptr));D2D1_MAPPED_RECT map{};check_hresult(read->Map(D2D1_MAP_OPTIONS_READ,&map));uint64_t hash=1469598103934665603ull;for(UINT y=0;y<size.height;y++)for(UINT x=0;x<size.width*4;x++){hash^=map.bits[y*map.pitch+x];hash*=1099511628211ull;}read->Unmap();return hash;
}
// Same work on both revisions. The elapsed interval includes first use, not just loading.
// Readback happens outside it to compare actual card pixels and drain the GPU before the next sample.
inline void MeasureOwnedCardImages(App &app,Window &window,Tile const &media,std::wstring const &output){
    auto &g=app.graphics;
    com_ptr<ID2D1DeviceContext> c;check_hresult(g.d2d->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,c.put()));
    auto props=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET,D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED),96,96);
    com_ptr<ID2D1Bitmap1> surface;check_hresult(c->CreateBitmap({376,184},nullptr,0,&props,surface.put()));
    c->SetTarget(surface.get());c->SetDpi(96,96);
    Tile clip=media;clip.card=JsonObject::Parse(LR"({"id":"test-clip","type":"system.clipboard-image","columns":4,"rows":2,"settings":{}})");
    auto draw=[&](Tile const &t){
        c->BeginDraw();c->Clear(D2D1::ColorF(0,0));
        window.PaintCard(c.get(),t,{0,0,376,184},NativeCardRenderPurpose::Detached);
        check_hresult(c->EndDraw());
    };
    auto data=app.model.mediaData;
    auto sample=JsonObject{};sample.Insert(L"available",JsonValue::CreateBooleanValue(true));
    std::wstring covers[]{V071OwnedCover(g,false,512),V071OwnedCover(g,true,512)};
    std::wstring clips[]{V071OwnedCover(g,false,352),V071OwnedCover(g,true,352)};
    std::ofstream log(std::filesystem::path(output)/L"image-cost.csv");
    log<<"iteration,source,changed,loadMs,loadAndPaintMs,withReadbackMs,hash,bitmapBytes\n";
    window.dpi=96;
    for(int i=0;i<108;i++){
        for(bool music:{true,false}){
            if(music){Put(data,L"artworkPng",covers[i%2]);Put(data,L"artworkIdentity",std::to_wstring(i));}
            else Put(sample,L"png",clips[i%2]);
            for(bool changed:{true,false}){
                auto start=Clock();
                if(music)LoadNativeMediaArtwork(app,data);else LoadClipboardTexture(app,sample);
                auto loaded=Clock();
                if(music?!app.mediaArtwork:!app.clipboardBitmap)throw std::runtime_error("Owned image failed to decode");
                draw(music?media:clip);
                auto painted=Clock();
                auto hash=V071BitmapHash(g,surface.get());
                auto end=Clock();
                log<<i<<','<<(music?"media":"clip")<<','<<changed<<','<<Millis(start,loaded)<<','<<Millis(start,painted)<<','<<Millis(start,end)<<','<<hash<<','
                   <<(music?app.mediaArtworkBytes+app.mediaOpticsBytes:352u*352u*4u)<<'\n';
            }
        }
    }
    c->SetTarget(nullptr);
    LoadClipboardTexture(app,JsonObject{});
    LoadNativeMediaArtwork(app,JsonObject{});
    if(!log||app.clipboardBitmap||app.clipboardImageBytes.capacity()!=0||app.mediaArtwork||app.mediaOpticsBytes)
        throw std::runtime_error("Image load/clear roundtrip failed");
}
inline void MeasureOwnedSnapshotComparison(std::wstring const &output){
    std::ofstream csv(std::filesystem::path(output)/L"snapshot-cost.csv");
    csv<<"iteration,windows,case,oldMs,newMs\n";
    JsonArray before;JsonObject item;Put(item,L"id",L"owned");
    Put(item,L"text",std::wstring(16384,L'文'));before.Append(item);
    auto same=JsonArray::Parse(before.Stringify()),different=JsonArray::Parse(before.Stringify());
    Put(different.GetAt(0).GetObject(),L"id",L"edited");
    JsonObject absent{nullptr},empty;
    if(NativeSnapshotChanged(absent,absent)||!NativeSnapshotChanged(absent,empty)||!NativeSnapshotChanged(empty,absent))
        throw std::runtime_error("Null payload transition");
    for(int i=0;i<108;++i)for(int count:{1,3})for(int state=0;state<3;++state){
        auto after=state==0?before:state==1?same:different;
        int oldChanges=0,newChanges=0;
        auto oldWay=[&]{
            auto previous=std::wstring(before.Stringify());
            for(int n=0;n<count;n++)if(previous!=std::wstring(after.Stringify()))++oldChanges;
        };
        auto newWay=[&]{
            bool changed=NativeSnapshotChanged(before,after);
            for(int n=0;n<count;n++)if(changed)++newChanges;
        };
        auto time=[](auto &f){auto t=Clock();f();return Millis(t);};
        double prior,next;
        if(i%2){prior=time(oldWay);next=time(newWay);}else{next=time(newWay);prior=time(oldWay);}
        if(oldChanges!=newChanges||newChanges!=(state==2?count:0))throw std::runtime_error("Snapshot change mismatch");
        csv<<i<<','<<count<<','<<state<<','<<prior<<','<<next<<'\n';
    }
    if(!csv)throw std::runtime_error("Snapshot timing output failed");
}
inline void CheckNativeMusicTransitionText(App &app,Window &window,Tile const &tile){
    auto &g=app.graphics;
    com_ptr<ID2D1DeviceContext> c;check_hresult(g.d2d->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,c.put()));
    auto props=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET,D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED),96,96);
    com_ptr<ID2D1Bitmap1> target;check_hresult(c->CreateBitmap({376,184},nullptr,0,&props,target.put()));
    c->SetTarget(target.get());c->SetDpi(96,96);
    NativeMusicTransitionText pair;
    auto draw=[&](NativeMusicTransitionText *reuse){
        c->BeginDraw();c->Clear(D2D1::ColorF(0,0));
        NativePaint p(c.get(),g,true);p.theme.card=true;
        PaintNativeMedia(window,p,tile,376,184,false,reuse);
        check_hresult(c->EndDraw());return V071BitmapHash(g,target.get());
    };
    draw(&pair);
    auto title=pair.title.layout,time=pair.time.layout;
    if(!title||!time||draw(&pair)!=draw(nullptr)||title!=pair.title.layout||time!=pair.time.layout)
        throw std::runtime_error("Transition text reuse changed pixels or rebuilt an unchanged line");
    Put(app.model.mediaData,L"positionMs",111000.);
    if(draw(&pair)!=draw(nullptr)||time==pair.time.layout||title!=pair.title.layout)
        throw std::runtime_error("Transition retained a stale position");
    Put(app.model.mediaData,L"positionMs",8000.);
}
#include "native-resource-packet-checks.h"
inline int CheckV071Media(std::wstring const &output){
    std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.saverKnown=true;app.model.saverActive=false;app.model.synthetic=true;app.model.components=true;app.model.preferences=JsonObject{};
    CheckResourcePackets(app,output);
    Board board;board.id=L"media-owned";board.stepX=board.stepY=96;Tile tile;tile.key=L"card:media";tile.card=JsonObject::Parse(LR"({"id":"media","type":"system.media","columns":4,"rows":2,"settings":{}})");board.tiles={tile};board.positions[tile.key]={0,0,4,2};app.model.boards={board};
    app.model.mediaData=JsonObject::Parse(LR"({"available":true,"hasSession":true,"id":"owned-player","trackId":"track","appId":"QQMusic","title":"野马尘埃 Floating Mist","artist":"阿兰 / HOYO-MiX","status":4,"positionMs":8000,"durationMs":173000,"canPrevious":true,"canNext":true,"canPause":true,"canSeek":true,"seekMinMs":0,"seekMaxMs":173000})");
    com_ptr<ID2D1DeviceContext> measure;check_hresult(app.graphics.d2d->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,measure.put()));
    Window window(app,board.id);window.width=640;window.height=480;int checks=0,images=0;double processing=0,cached=0;JsonArray timings;auto expect=[&](bool v,char const *message){if(!v)throw std::runtime_error(message);++checks;};
    MeasureOwnedCardImages(app,window,tile,output);
    MeasureOwnedSnapshotComparison(output);
    for(bool bright:{false,true}){
        auto encoded=V071OwnedCover(app.graphics,bright);Put(app.model.mediaData,L"artworkPng",encoded);Put(app.model.mediaData,L"artworkIdentity",bright?L"bright":L"dark");auto start=Clock();LoadNativeMediaArtwork(app,app.model.mediaData);auto elapsed=Millis(start);processing=std::max(processing,elapsed);JsonObject timing;Put(timing,L"bright",bright);Put(timing,L"milliseconds",elapsed);timings.Append(timing);
        expect(app.mediaArtwork&&app.mediaArtworkBytes<=1024*1024,"Artwork escaped its base budget");expect(app.mediaOpticsBytes<=3*app.mediaArtworkBytes,"Processed artwork escaped its shared cache budget");
        float dx=0,dy=0;app.mediaArtwork->GetDpi(&dx,&dy);expect(dx==96&&dy==96,"Cover metadata changed its logical pixel dimensions");expect((app.mediaArtworkLuma>=142)==bright,"Artwork tone classification inverted");
        expect(app.mediaOpticsBytes==app.mediaArtworkBytes&&app.mediaOptics[0]&&!app.mediaOptics[1]&&!app.mediaOptics[2],"Single-screen load must prepare only the configured preset before painting");
        auto first=app.mediaOptics[0].get();auto cacheStart=Clock();LoadNativeMediaArtwork(app,app.model.mediaData);cached=std::max(cached,Millis(cacheStart));expect(app.mediaOptics[0].get()==first,"Unchanged artwork rebuilt its material cache");
        for(bool dark:{false,true})for(float dpi:{96.f,144.f,192.f,288.f})for(unsigned preset=0;preset<3;preset++){
            Preview70Theme::systemDark=dark;window.dpi=dpi;auto settings=JsonObject{};Put(settings,L"coverAppearance",preset==0?L"clear":preset==1?L"ultra":L"mist");tile.card.Insert(L"settings",settings);
            expect(NativeMusicPreset(tile)==preset,"Preset setting did not reach native rendering");
            AppearancePng(app.graphics,output+L"/media-"+(bright?L"bright-":L"darkcover-")+(dark?L"dark-":L"light-")+std::to_wstring(static_cast<int>(dpi))+L"-"+std::to_wstring(preset)+L".png",376,184,dpi,[&](auto dc){window.PaintCard(dc,tile,{0,0,376,184},NativeCardRenderPurpose::Detached);});++images;
            NativePaint ink(measure.get(),app.graphics,dark);NativeMusicInk(app,ink);expect(ink.theme.cardInk==NativeCardSurface::Ink(L"system.media",!bright),"Title and body ink did not use the same artwork tone");
        }
        std::set<uint64_t> variants;for(auto const &cover:app.mediaOptics){expect(static_cast<bool>(cover),"A material preset did not produce cached pixels");variants.insert(V071BitmapHash(app.graphics,cover.get()));}expect(variants.size()==3,"Material presets rendered identical pixels");
        expect(app.mediaOptics[0].get()==first&&app.mediaOpticsBytes==3*app.mediaArtworkBytes,"DPI or multiple paints evicted a requested preset");
        CheckNativeMusicTransitionText(app,window,tile);
        auto original=app.mediaArtwork;
        Put(app.model.mediaData,L"artworkIdentity",L"same-pixels-next-track");
        LoadNativeMediaArtwork(app,app.model.mediaData);
        expect(app.mediaArtwork.get()==original.get()&&app.mediaArtworkIdentity==L"same-pixels-next-track","Same cover changed its bitmap or lost track identity");
        app.model.saverActive=true;ResetNativeMusicOptics(app);PrepareNativeMusicOptics(app);
        expect(!app.mediaOpticsBytes&&!app.mediaOpticsPrepared&&app.mediaArtwork,"Saver kept effects or lost base");
        app.model.saverActive=false;
        Board second=board;second.id=L"second";
        auto other=tile;other.card=JsonObject::Parse(tile.card.Stringify());
        auto settings=JsonObject{};Put(settings,L"coverAppearance",L"ultra");other.card.Insert(L"settings",settings);
        second.tiles={tile,other};app.model.boards.push_back(second);
        PrepareNativeMusicOptics(app);
        expect(app.mediaOptics[1]&&app.mediaOptics[2]&&!app.mediaOptics[0]&&app.mediaOpticsBytes==2*app.mediaArtworkBytes,"Mirrored presets not shared across boards");
        app.model.boards.pop_back();
        if(!bright)tile.card.Insert(L"settings",JsonObject{});
    }
    app.model.boards.front().tiles={tile};window.dpi=96;auto c=app.graphics.compositor;
    window.hwnd=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,L"STATIC",L"Owned music",WS_POPUP,-30000,-30000,640,480,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    window.panel=c.CreateSpriteVisual();window.folderMotion=c.CreateContainerVisual();window.root=c.CreateContainerVisual();window.root.Size({640,480});window.pageLayer=c.CreateContainerVisual();window.pageLayer.Size({640,480});window.root.Children().InsertAtTop(window.pageLayer);window.desktop=c.CreateSpriteVisual();window.desktop.Size({640,480});window.pageLayer.Children().InsertAtBottom(window.desktop);window.rootPixelWidth=640;window.rootPixelHeight=480;window.desktopStamp.valid=true;
    window.desktopSurface=app.graphics.composition.CreateDrawingSurface({640,480},Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,Windows::Graphics::DirectX::DirectXAlphaMode::Premultiplied);window.desktop.Brush(c.CreateSurfaceBrush(window.desktopSurface));{auto surface=window.desktopSurface.as<abiComposition::ICompositionDrawingSurfaceInterop>();com_ptr<ID2D1DeviceContext> dc;POINT p{};check_hresult(surface->BeginDraw(nullptr,__uuidof(ID2D1DeviceContext),dc.put_void(),&p));dc->Clear(D2D1::ColorF(0,0));check_hresult(surface->EndDraw());}
    SetWindowPos(window.hwnd,nullptr,-30000,-30000,640,480,SWP_NOACTIVATE|SWP_NOZORDER|SWP_SHOWWINDOW);
    Put(app.model.mediaData,L"title",std::wstring(60,L'A'));window.SyncMediaTitles();expect(window.mediaTitles.contains(tile.key),"Long title did not acquire its retained native layer");auto titleLayer=window.mediaTitles.at(tile.key).clip;
    auto active=window.Find(tile.key);
    expect(NativeMusicPreset(*active)==2&&!app.mediaOptics[0],"Unrequested destination allocated");
    app.menus=std::make_unique<NativeMenus>(app);
    app.menus->levels.emplace_back();app.menus->style=L"desktop";
    app.menus->levels.front().values=JsonArray::Parse(LR"([{"id":"media-cover"}])");
    QueueMusicChoices(app);
    expect(!app.pendingMusicChoices,"Closed picker requested cover variants");
    app.menus->visibleLevels=1;
    QueueMusicChoices(app);++app.menus->outsideGeneration;PrepareQueuedMusicChoices(app);
    bool staleRejected=!app.mediaOptics[0]&&!app.pendingMusicChoices;
    QueueMusicChoices(app);app.model.saverActive=true;PrepareQueuedMusicChoices(app);
    bool saverRejected=!app.mediaOptics[0]&&!app.pendingMusicChoices;
    app.model.saverActive=false;QueueMusicChoices(app);
    bool deferred=app.pendingMusicChoices.has_value()&&!app.mediaOptics[0];
    PrepareQueuedMusicChoices(app);
    auto prepared=app.mediaOptics[0].get();
    QueueMusicChoices(app);
    app.menus->visibleLevels=0;app.menus->levels.clear();app.menus.reset();
    expect(staleRejected&&saverRejected&&deferred&&prepared&&!app.pendingMusicChoices,"Cover choice queue did not respect lifetime");
    auto switchStart=Clock();window.ChangeCardContent(*active,[&]{auto settings=JsonObject{};Put(settings,L"coverAppearance",L"clear");active->card.Insert(L"settings",settings);});expect(window.cardContentMotion.root&&window.KeepCardContentMotion(),"Preset change did not start a stable native transition");
    double switchMs=Millis(switchStart);
    expect(app.mediaOptics[0].get()==prepared&&app.mediaOpticsBytes==3*app.mediaArtworkBytes,"Target preset not prepared before motion");
    expect(titleLayer.Parent()==window.pageLayer&&titleLayer.IsVisible(),"Preset transition detached the running title");window.Draw();expect(static_cast<bool>(window.cardContentMotion.root),"A settings acknowledgement interrupted the preset transition");
    window.ResetCardContentMotion(true);expect(!window.cardContentMotion.root&&!window.cardContentMotion.bytes,"Preset completion retained its snapshots");
    window.ChangeCardContent(*active,[&]{auto settings=JsonObject{};Put(settings,L"coverAppearance",L"mist");active->card.Insert(L"settings",settings);});app.model.boards.front().tiles.clear();window.ResetCardContentMotion();expect(!window.cardContentMotion.root,"Leaving the card retained a material transition");
    window.ClearMediaTitles();window.ClearMediaSliders();window.desktop.Brush(nullptr);window.desktopSurface=nullptr;window.desktop=nullptr;window.pageLayer.Children().RemoveAll();window.root.Children().RemoveAll();window.pageLayer=nullptr;window.root=nullptr;DestroyWindow(window.hwnd);window.hwnd=nullptr;
    Put(app.model.mediaData,L"artworkPng",L"invalid");Put(app.model.mediaData,L"artworkIdentity",L"missing");LoadNativeMediaArtwork(app,app.model.mediaData);expect(!app.mediaArtwork&&!app.mediaOpticsBytes&&std::all_of(app.mediaOptics.begin(),app.mediaOptics.end(),[](auto const &p){return !p;}),"Missing cover retained old artwork or material pixels");
    JsonObject report;Put(report,L"firstTransitionSetupMs",switchMs);report.Insert(L"allPass",JsonValue::CreateBooleanValue(true));Put(report,L"checks",checks);Put(report,L"images",images);Put(report,L"largestColdArtworkMs",static_cast<double>(processing));Put(report,L"largestCachedArtworkMs",cached);report.Insert(L"artworkLoads",timings);std::ofstream(std::filesystem::path(output)/L"report.json")<<to_string(report.Stringify());return 0;
}
