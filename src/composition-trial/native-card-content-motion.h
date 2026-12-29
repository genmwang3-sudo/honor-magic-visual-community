#pragma once
// Bounded foreground-only transition, shared by built-in card views.
inline bool Window::KeepCardContentMotion(){
    auto &scene=cardContentMotion;
    if(!scene.root||scene.kind!=L"system.media"||scene.root.Parent()!=pageLayer||GridEditing()||sessionPaused||app.stageDesktopHidden||!NativeMotion(app.model)||NativeLowPower(app.model))return false;
    auto tile=Find(scene.key);if(!tile||!tile->card||NativeMusicPreset(*tile)!=scene.variant||app.mediaArtworkIdentity!=scene.artIdentity)return false;
    auto bounds=CardBounds(scene.key);float unit=dpi/96;
    return std::abs(bounds.left-scene.bounds.left)<.1f&&std::abs(bounds.top-scene.bounds.top)<.1f&&
        std::abs((bounds.right-bounds.left)*unit-scene.root.Size().x)<1&&std::abs((bounds.bottom-bounds.top)*unit-scene.root.Size().y)<1;
}
inline void RestoreNativeCardMotion(Window &window,NativeCardContentMotion const &scene){
    if(!scene.root||!scene.sourceTile.card||!window.desktopSurface||!window.desktopStamp.valid||NativeRenderScope::busy)return;
    NativeRenderScope rendering(window.app.relay);if(!rendering)return;
    auto r=scene.bounds;float scale=window.dpi/96;
    RECT update=window.RootDirtyPixels(r);
    if(update.right<=update.left||update.bottom<=update.top)return;
    try{
        auto interop=window.desktopSurface.as<abiComposition::ICompositionDrawingSurfaceInterop>();com_ptr<ID2D1DeviceContext> c;POINT offset{};
        auto region=window.ToRootRaster(update);
        check_hresult(interop->BeginDraw(&region,__uuidof(ID2D1DeviceContext),c.put_void(),&offset));bool ended=false,clipped=false;
        try{
            c->SetDpi(window.dpi,window.dpi);c->SetTransform(D2D1::Matrix3x2F::Translation((offset.x-update.left)/scale,(offset.y-update.top)/scale));
            c->PushAxisAlignedClip({update.left/scale,update.top/scale,update.right/scale,update.bottom/scale},D2D1_ANTIALIAS_MODE_ALIASED);clipped=true;c->Clear(D2D1::ColorF(0,0));
            auto tile=window.Find(scene.key);bool current=tile&&tile->card;auto bounds=current?window.CardBounds(scene.key):D2D1_RECT_F{};
            current=current&&std::abs(bounds.left-r.left)<.1f&&std::abs(bounds.top-r.top)<.1f&&std::abs(bounds.right-r.right)<.1f&&std::abs(bounds.bottom-r.bottom)<.1f;
            window.PaintCard(c.get(),scene.sourceTile,r,current?NativeCardRenderPurpose::Desktop:NativeCardRenderPurpose::Detached);
            if(current)window.PaintSurfaceSelection(c.get(),scene.sourceTile,NativeRegion(r,{0,0,window.width,window.height},NativeCardGeometry::Radius(r.right-r.left,static_cast<float>(Num(scene.sourceTile.card,L"columns",4)))));
            c->PopAxisAlignedClip();clipped=false;auto hr=interop->EndDraw();ended=true;check_hresult(hr);
        }catch(...){if(clipped)c->PopAxisAlignedClip();if(!ended)interop->EndDraw();throw;}
    }catch(hresult_error const &){window.desktopStamp.valid=false;}
}
inline void Window::ResetCardContentMotion(bool repaint) {
    if(hwnd)KillTimer(hwnd,NativeCardContentMotion::Timer);
    auto previous=std::exchange(cardContentMotion,NativeCardContentMotion{});
    RestoreNativeCardMotion(*this,previous);
    if(previous.root&&repaint)DrawCards(true,previous.kind);
    if(previous.root)if(auto parent=previous.root.Parent().try_as<ContainerVisual>())parent.Children().Remove(previous.root);
    SyncEncoSliders();
}
inline void Window::ChangeCardContent(Tile const &tile,std::function<void()> change) {
    ResetCardContentMotion(true);
    auto kind=Str(tile.card,L"type");
    auto rect=CardBounds(tile.key);auto size=NativeCardGeometry::RenderContent(tile,rect);
    float unit=dpi/96,scale=(rect.right-rect.left)/size.x;
    int pixelWidth=static_cast<int>(std::ceil((rect.right-rect.left)*unit));
    int pixelHeight=static_cast<int>(std::ceil((rect.bottom-rect.top)*unit));
    size_t bytes=static_cast<size_t>(std::max(0,pixelWidth))*std::max(0,pixelHeight)*8;
    bool changed=false;
    if(!hwnd||!pageLayer||!desktopStamp.valid||!IsWindowVisible(hwnd)||sessionPaused||app.stageDesktopHidden||!NativeMotion(app.model)||NativeLowPower(app.model)||!bytes||bytes>8*1024*1024||AdditionalSurfaceBytes()+estimatedSurfaceBytes+bytes>SurfaceLimit||!IsOnscreen(tile.key)||DragSourceHidden(tile.key)) {
        change();DrawCards(true,kind);return;
    }
    try {
        NativeCardContentMotion scene;scene.key=tile.key;scene.kind=kind;scene.bytes=bytes;
        auto compositor=app.graphics.compositor;scene.root=compositor.CreateContainerVisual();
        scene.root.Offset({rect.left*unit,rect.top*unit,0});
        scene.root.Size({static_cast<float>(pixelWidth),static_cast<float>(pixelHeight)});
        auto geometry=NativeCornerGeometry::Shape{compositor};geometry.Size(scene.root.Size());
        float radius=NativeCardGeometry::Radius(rect.right-rect.left,static_cast<float>(Num(tile.card,L"columns",4)))*unit;
        geometry.CornerRadius({radius,radius});scene.root.Clip(compositor.CreateGeometricClip(geometry));
        if(kind==L"system.media"){
            float edge=std::max(unit*.65f,radius/12);geometry.Offset({edge,edge});geometry.Size({std::max(0.f,pixelWidth-2*edge),std::max(0.f,pixelHeight-2*edge)});geometry.CornerRadius({std::max(0.f,radius-edge),std::max(0.f,radius-edge)});
        }
        NativeMusicTransitionText musicText;
        for(int i=0;i<2;i++) {
            if(i==1){
                change();changed=true;
                if(kind==L"system.media"&&app.mediaArtwork)PrepareNativeMusicVariant(app,NativeMusicPreset(tile));
            }
            auto surface=app.graphics.composition.CreateDrawingSurface({static_cast<float>(pixelWidth),static_cast<float>(pixelHeight)},
                Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,Windows::Graphics::DirectX::DirectXAlphaMode::Premultiplied);
            auto interop=surface.as<abiComposition::ICompositionDrawingSurfaceInterop>();
            com_ptr<ID2D1DeviceContext> context;POINT offset{};
            check_hresult(interop->BeginDraw(nullptr,__uuidof(ID2D1DeviceContext),context.put_void(),&offset));
            try {
                context->SetDpi(dpi,dpi);context->Clear(D2D1::ColorF(0,0));
                context->SetTransform(D2D1::Matrix3x2F::Scale(scale,scale)*D2D1::Matrix3x2F::Translation(offset.x/unit,offset.y/unit));
                NativePaint paint(context.get(),app.graphics,Preview70Theme::systemDark);paint.theme.card=true;
                paint.theme.cardInk=NativeCardSurface::Ink(kind,paint.theme.dark);
                paint.theme.liquidCard=NativeCardSurface::Glass(*this,tile,NativeCardRenderPurpose::Desktop);
                paint.textFloor=NativeCardType::ReadabilityFloor(RootUnit());
                if(kind==L"system.bilibili")PaintNativeBilibili(*this,paint,tile,size.x,size.y);else if(kind==L"system.media"){if(!NativeCardSurface::Glass(*this,tile,NativeCardRenderPurpose::Desktop))NativeCardSurface::Fill(paint,{0,0,size.x,size.y});PaintNativeMedia(*this,paint,tile,size.x,size.y,true,&musicText);}else PaintNativeEnco(*this,paint,tile,size.x,size.y,false);
            }catch(...){interop->EndDraw();throw;}
            check_hresult(interop->EndDraw());scene.surfaces[i]=surface;
            auto sprite=compositor.CreateSpriteVisual();sprite.Size(scene.root.Size());sprite.Brush(compositor.CreateSurfaceBrush(surface));
            scene.root.Children().InsertAtTop(sprite);
            auto opacity=compositor.CreateScalarKeyFrameAnimation();opacity.InsertKeyFrame(0,i?0.f:1.f);
            opacity.InsertKeyFrame(1,i?1.f:kind==L"system.media"?1.f:0.f,NativeInteractionMotion::Ease(compositor));
            opacity.Duration(std::chrono::milliseconds(180));sprite.StartAnimation(L"Opacity",opacity);
        }
        scene.bounds=rect;scene.sourceTile=tile;scene.artIdentity=app.mediaArtworkIdentity;scene.variant=kind==L"system.media"?NativeMusicPreset(tile):0;
        cardContentMotion=std::move(scene);pageLayer.Children().InsertAtTop(cardContentMotion.root);
        if(kind==L"system.media"){
            if(auto title=mediaTitles.find(tile.key);title!=mediaTitles.end()&&title->second.clip){pageLayer.Children().Remove(title->second.clip);pageLayer.Children().InsertAtTop(title->second.clip);}
            if(auto slider=mediaSliders.find(tile.key);slider!=mediaSliders.end()&&slider->second.root){pageLayer.Children().Remove(slider->second.root);pageLayer.Children().InsertAtTop(slider->second.root);}
        }
        DrawCards(true,kind);
        if(!SetTimer(hwnd,NativeCardContentMotion::Timer,196,nullptr))ResetCardContentMotion(true);
    }catch(...){if(!changed)change();ResetCardContentMotion();DrawCards(true,kind);}
}
