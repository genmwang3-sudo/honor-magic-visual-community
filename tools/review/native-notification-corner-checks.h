#pragma once
namespace NativeNoticeCornerCheck{
struct Pixels{UINT w=0,h=0;std::vector<BYTE> bytes;BYTE At(int x,int y,int channel=3)const{return bytes[(size_t(y)*w+x)*4+channel];}};
inline Pixels Read(Graphics &g,std::wstring const &path){
    Pixels p;com_ptr<IWICBitmapDecoder> decoder;check_hresult(g.wic->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnLoad,decoder.put()));com_ptr<IWICBitmapFrameDecode> frame;check_hresult(decoder->GetFrame(0,frame.put()));check_hresult(frame->GetSize(&p.w,&p.h));com_ptr<IWICFormatConverter> converter;check_hresult(g.wic->CreateFormatConverter(converter.put()));check_hresult(converter->Initialize(frame.get(),GUID_WICPixelFormat32bppBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom));p.bytes.resize(size_t(p.w)*p.h*4);check_hresult(converter->CopyPixels(nullptr,p.w*4,UINT(p.bytes.size()),p.bytes.data()));return p;
}
inline float Distance(D2D1_RECT_F r,float radius,float x,float y){
    float qx=std::abs(x-(r.left+r.right)/2)-(r.right-r.left)/2+radius,qy=std::abs(y-(r.top+r.bottom)/2)-(r.bottom-r.top)/2+radius;
    return std::hypot(std::max(0.f,qx),std::max(0.f,qy))+std::min(std::max(qx,qy),0.f)-radius;
}
}
inline int CheckNotificationCorners(std::wstring const &output){
    using namespace NativeNoticeCornerCheck;std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.synthetic=true;app.model.saverKnown=true;app.model.saverActive=false;app.model.preferences=JsonObject{};app.model.cardData=JsonObject{};
    int checks=0,pixelChecks=0,images=0,cases=0,cornerSamples=0,legacyLeaks=0;auto expect=[&](bool ok,char const *why){if(!ok){std::ofstream(std::filesystem::path(output)/L"failure.txt")<<checks<<" "<<why;throw std::runtime_error(why);}++checks;};auto pixel=[&](bool ok,char const *why){++pixelChecks;expect(ok,why);};
    int flatContentCases=0,roundedContentCases=0;
    std::ofstream geometry(std::filesystem::path(output)/L"input-geometry.csv");
    geometry<<"center,dark,dpi,kind,target,radius,rounded,left,top,right,bottom,viewportLeft,viewportTop,viewportRight,viewportBottom,hit\n";
    com_ptr<ID2D1DeviceContext> resource;check_hresult(app.graphics.d2d->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,resource.put()));
    auto texture=[&](UINT w,UINT h){std::vector<BYTE> bytes(size_t(w)*h*4);for(size_t at=0;at<bytes.size();at+=4){bytes[at]=200;bytes[at+1]=40;bytes[at+2]=245;bytes[at+3]=255;}Icon icon;auto props=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED),96,96);check_hresult(resource->CreateBitmap({w,h},bytes.data(),w*4,&props,icon.bitmap.put()));icon.bytes=bytes.size();return icon;};
    auto wide=texture(96,64),tall=texture(48,96);
    auto raster=[&](NativePopup &p,std::wstring const &file,auto const &paint){auto path=output+L"/"+file;AppearancePng(app.graphics,path,p.width,p.height,p.dpi,[&](auto dc){dc->Clear(D2D1::ColorF(0,0));paint(dc);});++images;return Read(app.graphics,path);};
    for(float dpi:{96.f,192.f})for(int i=0;i<7;++i){
        bool disk=i==0||i==2,power=i==1||i==3,device=disk||power,metric=i<2;
        NativePopup p(app);p.kind=L"@magic/flyouts";p.width=380;p.dpi=dpi;p.dark=(i%2)!=0;
        JsonObject data;p.packet=JsonObject{};p.packet.Insert(L"data",data);
        Put(data,L"sourceWidget",std::wstring(device?L"@magic/notifications":L"@magic/keyboard-selector"));
        Put(data,L"title",std::wstring(disk?L"外置盘已接入":power?(metric?L"正在充电":L"已接通电源"):i==6?L"大写锁定":L"输入法"));
        Put(data,L"text",std::wstring(disk?L"USB 高速链路（具体速率未读取）":power?L"使用外部电源供电":i==4?L"微软拼音 · 中文":i==5?L"微软拼音 · 英文":L"已开启 · ABC"));
        data.Insert(L"canOpen",JsonValue::CreateBooleanValue(true));
        if(device)Put(data,L"peripheral",std::wstring(disk?L"disk":L"power"));
        if(metric){Put(data,L"reading",std::wstring(disk?L"480":L"38"));Put(data,L"unit",std::wstring(disk?L"Mb/s":L"W"));}
        p.BuildFlyout();
        expect(p.rows.size()==(device?1u:2u)&&p.rows.front().id==L"flyout-close","Keep close and keyboard action only");
        expect(p.flyoutBody.left==(device?94.f:26.f)&&p.flyoutFullHeight==(metric?28.f:device?20.f:24.f),"Notice columns and line height");
        if(device)expect(p.height==(metric?122.f:114.f),"Peripheral card height");
        auto pic=raster(p,L"notice-"+std::to_wstring(i)+L"-"+std::to_wstring(int(dpi))+L".png",[&](auto dc){p.PaintFlyout(dc);});
        auto ink=[&](int l,int t,int r,int b){
            int n=0,k=int(dpi/96),base=pic.At(80*k,38*k,1);
            for(int y=t*k;y<b*k;++y)for(int x=l*k;x<r*k;++x)
                if(std::abs(int(pic.At(x,y,1))-base)>35)++n;
            return n;
        };
        if(device)pixel(ink(40,34,68,62)>20&&ink(70,34,92,62)==0,"Real peripheral icon and clear gutter");
        pixel(ink(device?94:26,60,300,78)>25,"Visible notice body");
        if(metric)pixel(ink(disk?139:124,58,200,86)>5,"Unit ink after number");
    }
    for(float radius:{14.f,28.f})for(float inset:{0.f,2.f,4.f,8.f,16.f,40.f}){auto parent=D2D1::RectF(10,10,300,200);auto child=NativeContour::Inset(parent,radius,inset);expect(std::abs(NativeContour::NestedRadius(parent,radius,child.rect)-std::max(0.f,radius-inset))<.001f,"Equal nested insets do not decrement radius");if(inset<radius)expect(std::abs(child.rect.left+child.radiusX-parent.left-radius)<.001f&&std::abs(child.rect.top+child.radiusY-parent.top-radius)<.001f,"Equal nested arcs do not retain their centres");}
    for(bool center:{false,true})for(bool dark:{false,true})for(float dpi:{72.f,96.f,120.f,144.f,192.f,288.f,384.f})for(int kind=0;kind<5;++kind){
        // ordinary / screenshot / screenshot without thumbnail / recording /
        // recording without thumbnail. Two aspect ratios exercise letterboxing.
        bool capture=kind>0,thumbnail=kind==1||kind==3,video=kind>=3;++cases;
        NativePopup p(app);p.kind=center?L"@magic/notifications":L"@magic/flyouts";p.width=center?360.f:380.f;p.height=300;p.dark=dark;p.dpi=dpi;p.materialPreview=true;
        JsonObject data,packet,meta;Put(data,L"title",std::wstring(L"截图工具 · 圆角验证"));Put(data,L"text",std::wstring(L"屏幕截图已复制到剪贴板\n中英混排 English 内容"));data.Insert(L"openSource",JsonValue::CreateBooleanValue(true));Put(data,L"notificationId",std::wstring(L"owned"));
        if(capture){Put(meta,L"path",std::wstring(L"C:\\owned-capture.png"));meta.Insert(L"video",JsonValue::CreateBooleanValue(video));if(thumbnail)p.captureImages.Store(L"capture:owned",video?tall:wide);}
        if(center){auto rows=JsonArray::Parse(LR"([{"id":"focus","label":"免打扰"},{"id":"clear","label":"清除全部"},{"id":"notification:owned","label":"截图工具","detail":"屏幕截图已复制到剪贴板\n中英混排 English 内容"},{"id":"dismiss:owned","label":"清除此通知"},{"id":"notification-settings","label":"通知设置"}])");if(capture)rows.GetObjectAt(2).Insert(L"capture",meta);data.Insert(L"rows",rows);}
        else if(capture)data.Insert(L"capture",meta);
        packet.Insert(L"data",data);p.packet=packet;p.BuildRows();
        int target=-1,preview=-1;for(int i=0;i<int(p.rows.size());++i){if(p.rows[i].control==L"capture-preview")preview=i;if(p.rows[i].control==L"notification-body"||p.rows[i].id==L"notification:owned")target=i;}
        if(preview>=0)target=preview;expect(target>=0,"Notice has no independently hittable content");
        auto region=p.InteractionRegion(target);auto b=region.bounds;
        auto centreHit=p.Hit((b.left+b.right)/2,(b.top+b.bottom)/2);
        geometry<<center<<','<<dark<<','<<dpi<<','<<kind<<','<<target<<','<<region.radius<<','<<region.rounded<<','<<b.left<<','<<b.top<<','<<b.right<<','<<b.bottom<<','<<region.viewport.left<<','<<region.viewport.top<<','<<region.viewport.right<<','<<region.viewport.bottom<<','<<centreHit<<'\n';geometry.flush();
        // A reference panel's 14-DIP inset can exhaust its 14-DIP outer
        // radius. Zero then describes a rectangular inner region; the parent
        // rounded mask and viewport must still constrain every input/paint.
        expect(region.constrained&&region.rounded==(region.radius>0)&&centreHit==target,"Input mask lost its content centre or disagrees with its radius");
        if(region.radius>0)++roundedContentCases;else{
            ++flatContentCases;expect(region.Contains(b.left+.05f,b.top+.05f),"A zero-radius inner region incorrectly rejects its visible corner");
        }
        if(region.radius>1)expect(!region.Contains(b.left+.05f,b.top+.05f),"Rounded content corner still accepts input");
        expect(p.Hit(10.1f,10.1f)<0,"Parent's transparent corner still accepts input");
        p.popupRoot=app.graphics.compositor.CreateContainerVisual();p.popupRoot.Size({p.width*dpi/96,p.height*dpi/96});p.interactionPoint={(b.left+b.right)/2,(b.top+b.bottom)/2};p.SyncInteraction(target);
        auto &hover=p.interactionVisual;expect(hover.maskRoot&&hover.viewportRoot&&hover.parentGeometry&&hover.viewportClip&&hover.root.Parent()==hover.viewportRoot&&hover.maskRoot.Parent()==p.popupRoot,"Hover/press is not nested under parent and viewport composition clips");
        expect(std::abs(hover.parentGeometry.CornerRadius().x-p.MaterialRadius()*dpi/96)<.001f&&std::abs(hover.geometry.CornerRadius().x-region.radius*dpi/96)<.001f,"Composition corner radius differs from input mask");
        auto parent=p.MaterialBounds();expect(hover.parentGeometry.Offset().x==parent.left*dpi/96&&hover.parentGeometry.Offset().y==parent.top*dpi/96,"Composition parent mask is not at the material origin");
        auto stem=std::wstring(center?L"center-":L"toast-")+(dark?L"dark-":L"light-")+std::to_wstring(int(dpi))+L"-"+std::to_wstring(kind);
        auto paint=[&](auto dc){if(center)p.PaintCenterPanel(dc);else p.PaintFlyout(dc);};
        auto idle=raster(p,stem+L"-idle.png",paint);p.hover=p.focus=target;p.capturePressed=capture?p.rows[target].id:L"";p.SyncInteraction(target);auto held=raster(p,stem+L"-pressed.png",paint);
        // Changes due to hover/focus/content must remain inside the material;
        // its existing exterior outline/shadow is identical in both renders.
        for(UINT y=0;y<idle.h;++y)for(UINT x=0;x<idle.w;++x)if(Distance(parent,p.MaterialRadius(),(x+.5f)*96/dpi,(y+.5f)*96/dpi)>1.5f*96/dpi){for(int c=0;c<4;++c)pixel(idle.At(x,y,c)==held.At(x,y,c),"Content/pressed highlight escaped its outer material");}
        if(preview>=0){
            auto row=p.rows[preview];float radius=p.CapturePreviewRadius(row.rect);auto image=p.CapturePreviewImageBounds(row);float inner=NativeContour::NestedRadius(row.rect,radius,image);
            float expected=std::min({std::max(0.f,radius-4),(image.right-image.left)/2,(image.bottom-image.top)/2});
            expect(radius>=8&&inner<=radius&&std::abs(inner-expected)<.01f,"Preview radius was not reduced by its image inset and clamped to its fitted size");
            auto body=raster(p,stem+L"-preview.png",[&](auto dc){NativePaint paint(dc,app.graphics,dark);p.PaintCapturePreview(paint,row);});
            for(UINT y=0;y<body.h;++y)for(UINT x=0;x<body.w;++x)if(body.At(x,y)>0)pixel(Distance(row.rect,radius,(x+.5f)*96/dpi,(y+.5f)*96/dpi)<=1.5f*96/dpi,"Preview bitmap or marker escaped its rounded container");
            if(thumbnail){
                auto base=raster(p,stem+L"-base.png",[&](auto dc){NativePaint paint(dc,app.graphics,dark);NativeContour::RoundedLayer layer(app.graphics,dc,row.rect,radius);paint.Fill(row.rect,paint.theme.SectionFilm(),radius);});
                int x=std::clamp(int(std::round(image.left*dpi/96)),0,int(body.w)-1),y=std::clamp(int(std::round(image.top*dpi/96)),0,int(body.h)-1);++cornerSamples;
                int inside=0;for(int py=0;py<64;++py)for(int px=0;px<64;++px)inside+=Distance(image,inner,(x+(px+.5f)/64)*96/dpi,(y+(py+.5f)/64)*96/dpi)<=0;
                float allowance=inside*255.f/(64*64)+5;for(int c=0;c<4;++c){float actual=c==3?body.At(x,y):body.At(x,y,c)*body.At(x,y)/255.f,reference=c==3?base.At(x,y):base.At(x,y,c)*base.At(x,y)/255.f;pixel(std::abs(actual-reference)<=allowance,"Letterboxed image still paints a square corner over its frame");}
                auto old=raster(p,stem+L"-legacy.png",[&](auto dc){NativePaint paint(dc,app.graphics,dark);paint.Fill(row.rect,paint.theme.SectionFilm(),8);auto r=NativeContour::Inset(row.rect,8,4).rect;p.captureImages.Draw(dc,row.id,r,nullptr,true);});
                bool leak=false;for(int c=0;c<4;++c)leak|=std::abs(int(old.At(x,y,c))-int(base.At(x,y,c)))>20;if(leak)++legacyLeaks;
            }
        }
        if(!center&&kind==1&&dpi==144){
            auto source=std::find_if(p.rows.begin(),p.rows.end(),[](auto const &row){return row.control==L"notification-body";});int index=int(source-p.rows.begin());auto current=p.InteractionRegion(index);
            // A labelled geometry comparison uses the common native fallback
            // painter and the same regions as Composition, not a GPU capture.
            // Freeze the pre-spacing source geometry as well as its missing
            // clips. The new 12 DIP gutter itself prevents this old overflow;
            // reusing the current row would no longer be a historical control.
            auto overlay=[&](bool legacy){return raster(p,stem+(legacy?L"-geometry-before.png":L"-geometry-after.png"),[&](auto dc){p.PaintFlyout(dc);NativePaint paint(dc,app.graphics,dark);auto selected=current;if(legacy){selected.bounds={20,18,20+(p.width-34)*2/3+4-8,p.height-12};selected.constrained=selected.rounded=false;selected.radius=NativeMetrics::ControlRadius;}paint.Interaction(selected,true,true);});};
            auto before=overlay(true),after=overlay(false);bool leaked=false;
            for(UINT y=0;y<after.h;++y)for(UINT x=0;x<after.w;++x)if(Distance(parent,p.MaterialRadius(),(x+.5f)*96/dpi,(y+.5f)*96/dpi)>.8f*96/dpi){for(int c=0;c<4;++c){pixel(after.At(x,y,c)==idle.At(x,y,c),"Fallback highlighter escaped its outer material");leaked|=before.At(x,y,c)!=idle.At(x,y,c);}}
            expect(leaked,"Legacy left body highlight did not reproduce the photographed overflow");
        }
        // Retargeting uses the existing transition while the parent clip stays
        // fixed; releasing a surface must also release the optional containers.
        int other=target==0?1:0;if(other<int(p.rows.size())){p.SyncInteraction(other);expect(hover.maskRoot&&hover.parentGeometry&&hover.viewportClip,"Retarget discarded the outer clipping hierarchy");}
        if(!center){p.flyoutResize=std::make_shared<NativeFlyoutResize>();p.SyncInteraction(target);expect(!hover.root&&!hover.maskRoot,"A fixed hover clip escaped the animated flyout frame");p.flyoutResize.reset();}
        hover.Release(p.popupRoot);expect(!hover.root&&!hover.maskRoot&&!hover.viewportRoot&&!hover.parentGeometry&&p.popupRoot.Children().Count()==0,"Hidden hover retained its constrained visuals");
        expect(app.graphics.cornerMaskBytes<=NativeContour::CoverageBudget&&app.graphics.cornerMasks.size()<=NativeContour::CoverageEntries,"Rounded coverage cache exceeded its existing budget");
    }
    expect(flatContentCases>0&&roundedContentCases>0,"Both zero-radius reference rows and rounded content must be covered");
    expect(cornerSamples>0&&legacyLeaks==cornerSamples,"Legacy square thumbnail negative control did not reproduce");
    // A partially scrolled row retains its own arc; the fixed viewport crops it
    // rather than moving its top round corner to the viewport edge.
    NativePopup scrolled(app);scrolled.kind=L"@magic/notifications";scrolled.width=360;scrolled.height=260;scrolled.packet=JsonObject::Parse(LR"({"data":{"rows":[{"id":"notification:one","label":"One","detail":"First\nBody"},{"id":"notification:two","label":"Two","detail":"Second\nBody"},{"id":"notification:three","label":"Three","detail":"Third\nBody"}]}})");scrolled.BuildRows();scrolled.scroll=1;scrolled.BuildRows();auto region=scrolled.InteractionRegion(0);scrolled.popupRoot=app.graphics.compositor.CreateContainerVisual();scrolled.SyncInteraction(0);
    expect(region.bounds.top<region.viewport.top&&scrolled.interactionVisual.geometry.Size().y==region.bounds.bottom-region.bounds.top&&scrolled.interactionVisual.viewportClip.TopInset()==region.viewport.top,"Partial row changed its outline instead of clipping the viewport");
    expect(!region.Contains(region.bounds.left+2,region.viewport.top-1),"Scrolled header remains hit-testable");scrolled.interactionVisual.Release(scrolled.popupRoot);
    app.model.saverActive=true;scrolled.SyncInteraction(0);expect(scrolled.interactionVisual.maskRoot&&!scrolled.interactionVisual.root.TryGetAnimationController(L"Opacity"),"Saver discarded clipping or retained hover animation");scrolled.interactionVisual.Release(scrolled.popupRoot);
    app.model.saverActive=false;
    // Exercise the production retained fold graph independently of the legacy
    // folder storyboard fixture. All HWNDs stay hidden and nonactivating.
    for(float dpi:{96.f,192.f}){
        auto c=app.graphics.compositor;NativePopup fold(app);fold.kind=L"@magic/flyouts";fold.width=380;fold.dpi=dpi;fold.packet=JsonObject::Parse(LR"({"data":{"title":"通知","text":"第一行\n第二行\n第三行\n第四行\n第五行\n第六行\n第七行\n第八行","openSource":true}})");fold.BuildFlyout();float compact=fold.height;fold.flyoutExpanded=true;fold.BuildFlyout();float expanded=fold.height;
        fold.hwnd=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW|WS_EX_NOREDIRECTIONBITMAP,L"STATIC",L"Owned notification contour",WS_POPUP,-30000,-30000,800,700,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);expect(fold.hwnd&&!IsWindowVisible(fold.hwnd),"Fold graph check created a visible window");
        fold.popupRoot=c.CreateContainerVisual();fold.popupScene=fold.popupRoot;fold.visual=c.CreateSpriteVisual();fold.popupRoot.Children().InsertAtTop(fold.visual);
        auto make=[&](float h){return app.graphics.composition.CreateDrawingSurface({fold.width*dpi/96,h*dpi/96},Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,Windows::Graphics::DirectX::DirectXAlphaMode::Premultiplied);};
        for(bool closing:{false,true}){
            float from=closing?expanded:compact,to=closing?compact:expanded;fold.height=to;fold.surface=make(to);fold.surfaceBytes=size_t(std::ceil(fold.width*dpi/96))*size_t(std::ceil(to*dpi/96))*4;auto old=make(from);auto bytes=size_t(std::ceil(fold.width*dpi/96))*size_t(std::ceil(from*dpi/96))*4;
            fold.SyncInteraction(0);expect(bool(fold.interactionVisual.maskRoot),"Fold has no initial constrained feedback");
            auto motion=std::make_shared<NativeFlyoutResize>();motion->Start(fold,{-30000,-30000,-30000+LONG(380*dpi/96),-30000+LONG(from*dpi/96)},{-30000,-30000,-30000+LONG(380*dpi/96),-30000+LONG(to*dpi/96)},old,bytes,from);fold.flyoutResize=motion;
            expect(!fold.interactionVisual.root&&motion->frame.content.Clip()&&bool(motion->frame.clip.TryGetAnimationController(L"Size"))&&bool(motion->next.TryGetAnimationController(L"Opacity")),"Actual fold start lost its crop/motion or retained stale feedback");
            fold.SyncInteraction(0);expect(!fold.interactionVisual.root,"Pointer feedback was recreated outside an active morph");
            fold.FinishFlyoutResize(false);expect(!fold.flyoutResize&&fold.popupRoot.Children().Count()==1&&fold.FlyoutResizeBytes()==0&&!IsWindowVisible(fold.hwnd),"Fold settle leaked resources or showed its check window");
        }
        fold.Release();DestroyWindow(fold.hwnd);fold.hwnd=nullptr;
    }
    std::ofstream(std::filesystem::path(output)/L"checks.json")<<"{\"allPass\":true,\"checks\":"<<checks<<",\"geometryAssertions\":"<<checks-pixelChecks<<",\"pixelAssertions\":"<<pixelChecks<<",\"cases\":"<<cases<<",\"images\":"<<images<<",\"thumbnailCornerSamples\":"<<cornerSamples<<",\"legacyCornerLeaks\":"<<legacyLeaks<<",\"dpi\":[72,96,120,144,192,288,384],\"visibleWindowsCreated\":false,\"realNotificationsRead\":false,\"clipboardChanged\":false,\"compositionAssertions\":\"retained clip hierarchy and geometry; no live GPU frame capture\"}";return 0;
}
