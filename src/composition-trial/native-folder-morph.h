#pragma once
// One finite compositor timeline for shape + individual icon positions/scales.
struct NativeFolderMorph {
    // AOSP Launcher3 uses 200 ms for folder open/close. Keep one timeline for
    // frame, icons and scrim so the shorter interaction never splits into layers.
    static constexpr int Duration=200;
    struct IconMotion {SpriteVisual visual{nullptr};CompositionDrawingSurface pixels{nullptr};float3 closed{},opened{},compactScale{1,1,1},expandedScale{1,1,1};bool mapped=false;std::wstring key;float side=0;};
    NativeMorphFrame frame;std::vector<IconMotion> icons;size_t bytes=0;D2D1_RECT_F cover{},opened{};
    bool glass=false;float closedRadius=10;
    void Release(Window &w){for(auto &item:icons)if(item.visual&&item.visual.Parent())item.visual.Parent().Children().Remove(item.visual);icons.clear();bytes=0;
        if(w.panel&&frame.content&&w.panel.Parent()==frame.content){frame.content.Children().Remove(w.panel);if(w.folderMotion)w.folderMotion.Children().InsertAtTop(w.panel);}
        if(w.fileSelection){auto layer=w.fileSelection->layer;if(layer&&layer.Parent()==frame.content){frame.content.Children().Remove(layer);w.folderMotion.Children().InsertBelow(layer,w.panel);}if(w.fileSelection->folderFrame.root)w.fileSelection->folderFrame.root.IsVisible(!w.closing);}frame.Release();
        // A drag can begin before the open batch completes. PaintFolder has
        // already handed member pixels to this layer; the reattached panel
        // must not cover those pixels when the morph releases its content.
        if(w.folderMotion&&w.folderAvoidance&&w.folderAvoidance->layer&&w.panel&&w.panel.Parent()==w.folderMotion&&w.folderAvoidance->layer.Parent()==w.folderMotion){
            auto layer=w.folderAvoidance->layer;w.folderMotion.Children().Remove(layer);w.folderMotion.Children().InsertAbove(layer,w.panel);
        }
        if(w.folderMotion)w.folderMotion.Clip(nullptr);if(w.panel){w.panel.StopAnimation(L"Opacity");w.panel.Opacity(1);}if(w.folderBackdrop)w.folderBackdrop.IsVisible(true);}
    static void Paint(Window &w,IconMotion &item,Tile const &tile){auto interop=item.pixels.as<abiComposition::ICompositionDrawingSurfaceInterop>();com_ptr<ID2D1DeviceContext> dc;POINT offset{};check_hresult(interop->BeginDraw(nullptr,__uuidof(ID2D1DeviceContext),dc.put_void(),&offset));bool ended=false;float scale=w.dpi/96;
        try{dc->SetDpi(w.dpi,w.dpi);dc->SetTransform(D2D1::Matrix3x2F::Translation(offset.x/scale,offset.y/scale));dc->Clear(D2D1::ColorF(0,0));NativePaint paint(dc.get(),w.app.graphics,Preview70Theme::systemDark);w.PaintFolderMember(paint,tile,{0,0,item.side,item.side},HonorScheme(w.app.model.preferences));auto hr=interop->EndDraw();ended=true;check_hresult(hr);}catch(...){if(!ended)interop->EndDraw();throw;}}
    void RefreshIcon(Window &w,std::wstring const &key){auto const &tiles=w.Tiles();for(auto &item:icons)if(item.key==key){auto tile=std::find_if(tiles.begin(),tiles.end(),[&](auto const &v){return v.key==key;});if(tile!=tiles.end())Paint(w,item,*tile);return;}}
    bool Prepare(Window &w,bool close){
        auto board=w.app.model.Find(w.boardId);if(!board)return false;auto folder=std::find_if(board->tiles.begin(),board->tiles.end(),[&](auto const &t){return t.folder==w.folderId;});if(folder==board->tiles.end())return false;
        auto layout=w.CoverLayout(*folder,w.RootBounds(folder->key));cover=layout.bounds;closedRadius=layout.radius;
        opened=w.panelRect;if(cover.right<=cover.left||cover.bottom<=cover.top)return false;
        auto const &tiles=w.Tiles();float scale=w.dpi/96;auto &g=w.app.graphics;
        auto visible=w.FolderMemberVisibleRange(static_cast<int>(tiles.size()));
        try{
            for(int i=0;i<static_cast<int>(tiles.size());i++){
                if(w.DragSourceHidden(tiles[i].key))continue;
                bool mapped=layout.Visible(i,static_cast<int>(folder->items.size()));if(!mapped&&(i<visible.first||i>=visible.second))continue;
                auto cell=w.FolderMemberBounds(i);float cx=(cell.left+cell.right)/2;
                D2D1_RECT_F target{cx-22,cell.top+12,cx+22,cell.top+56},source=target;
                if(mapped)source=layout.Item(i,static_cast<int>(folder->items.size()));
                float side=std::max(source.right-source.left,44.f);int pixels=static_cast<int>(std::ceil(side*scale));size_t cost=static_cast<size_t>(pixels)*pixels*4;
                if(icons.size()>=128||bytes+cost>8*1024*1024||w.estimatedSurfaceBytes+bytes+cost>SurfaceLimit){Release(w);return false;}
                IconMotion item;item.mapped=mapped;item.pixels=g.composition.CreateDrawingSurface({static_cast<float>(pixels),static_cast<float>(pixels)},Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,Windows::Graphics::DirectX::DirectXAlphaMode::Premultiplied);
                item.key=tiles[i].key;item.side=side;Paint(w,item,tiles[i]);
                item.visual=g.compositor.CreateSpriteVisual();item.visual.Size({static_cast<float>(pixels),static_cast<float>(pixels)});item.visual.Brush(g.compositor.CreateSurfaceBrush(item.pixels));
                item.closed=mapped?float3{(source.left-cover.left)*scale,(source.top-cover.top)*scale,0}:float3{(target.left-opened.left)*scale,(target.top-opened.top)*scale,0};
                item.opened={(target.left-opened.left)*scale,(target.top-opened.top)*scale,0};float compactScale=(source.right-source.left)*scale/pixels,expandedScale=44*scale/pixels;item.compactScale={compactScale,compactScale,1};item.expandedScale={expandedScale,expandedScale,1};
                item.visual.Offset(close?item.opened:item.closed);item.visual.Scale(close?item.expandedScale:item.compactScale);item.visual.Opacity(close||mapped?1.f:0.f);icons.push_back(std::move(item));bytes+=cost;
            }
            auto size=[&](D2D1_RECT_F rect){return float2{(rect.right-rect.left)*scale,(rect.bottom-rect.top)*scale};};Preview70Theme theme{.dark=Preview70Theme::systemDark,.translucency=w.app.graphics.translucency};glass=static_cast<bool>(w.folderBackdrop);
            auto startSize=size(close?opened:cover);
            auto material=close?theme.Material(NativeMaterial::Panel,glass):NativeFolderAppearance::Tint(theme,glass);
            frame.Create(g,w.folderMotion,{std::max(size(cover).x,size(opened).x),std::max(size(cover).y,size(opened).y)},
                startSize,(close?w.FolderOpenRadius():closedRadius)*scale,material,theme.dark,
                w.folderBackdrop?w.folderBackdrop.Brush():CompositionBrush{nullptr},scale,true,
                NativeFolderAppearance::BorderWidth(false)*scale,NativeFolderAppearance::Border(theme.dark,false));
            if(!NativeLowPower(w.app.model)){
                size_t available=std::min<size_t>(8*1024*1024-bytes,SurfaceLimit-std::min(SurfaceLimit,w.estimatedSurfaceBytes+bytes));
                if(frame.shadow.Create(g,frame.root,startSize,std::min(closedRadius,w.FolderOpenRadius()),scale,theme.dark,
                    available,NativePanelShadow::Style::Folder)){
                    bytes+=frame.shadow.bytes;frame.shadow.visual.Opacity(close?0.f:1.f);
                }
            }
            w.folderMotion.Children().Remove(w.panel);frame.content.Children().InsertAtTop(w.panel);
            if(w.fileSelection){if(w.fileSelection->folderFrame.root)w.fileSelection->folderFrame.root.IsVisible(false);auto layer=w.fileSelection->layer;if(layer&&layer.Parent()==w.folderMotion){w.folderMotion.Children().Remove(layer);frame.content.Children().InsertBelow(layer,w.panel);}}
            for(auto &item:icons)frame.content.Children().InsertAtTop(item.visual);
            w.folderMotion.Clip(nullptr);if(w.folderBackdrop)w.folderBackdrop.IsVisible(false);
            auto start=close?opened:cover;w.folderMotion.StopAnimation(L"Scale");w.folderMotion.StopAnimation(L"Offset");w.folderMotion.StopAnimation(L"Opacity");w.folderMotion.Scale({1,1,1});w.folderMotion.CenterPoint({0,0,0});w.folderMotion.Offset({start.left*scale,start.top*scale,0});w.folderMotion.Opacity(1);w.panel.Opacity(close?1.f:0.f);return true;
        }catch(...){Release(w);return false;}
    }
    void Animate(Window &w,bool close){auto &c=w.app.graphics.compositor;float scale=w.dpi/96;auto target=close?cover:opened;Preview70Theme theme{.dark=Preview70Theme::systemDark,.translucency=w.app.graphics.translucency};
        auto tint=close?NativeFolderAppearance::Tint(theme,glass):theme.Material(NativeMaterial::Panel,glass);
        frame.Animate(c,{(target.right-target.left)*scale,(target.bottom-target.top)*scale},(close?closedRadius:w.FolderOpenRadius())*scale,tint,Duration);
        if(frame.shadow.visual)NativeInteractionMotion::Opacity(c,frame.shadow.visual,close?1.f:0.f,Duration);
        NativeInteractionMotion::Vector(c,w.folderMotion,L"Offset",{target.left*scale,target.top*scale,0},Duration);
        NativeInteractionMotion::Opacity(c,w.panel,close?0.f:1.f,Duration);
        for(auto &item:icons){NativeInteractionMotion::Vector(c,item.visual,L"Offset",close?item.closed:item.opened,Duration);NativeInteractionMotion::Vector(c,item.visual,L"Scale",close?item.compactScale:item.expandedScale,Duration);if(!item.mapped)NativeInteractionMotion::Opacity(c,item.visual,close?0.f:1.f,Duration);}
    }
};
inline void Window::ResetFolderMorph(){if(!folderMorph)return;folderMorph->Release(*this);folderMorph.reset();++animationGeneration;if(batch){batch.Completed(batchToken);batch=nullptr;}closing=false;folderMotion.StopAnimation(L"Offset");folderMotion.StopAnimation(L"Scale");folderMotion.Opacity(1);folderMotion.Scale({1,1,1});folderMotion.Offset({panelRect.left*dpi/96,panelRect.top*dpi/96,0});panelStamp.valid=false;}
