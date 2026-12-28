#pragma once
#include "native-resize-grid.h"

inline JsonObject Window::ResponsiveDefinition(Tile const &tile) const{
    if(tile.card)for(auto const &item:app.model.cardDefinitions){
        auto d=item.GetObject();
        if(Str(d,L"type")!=Str(tile.card,L"type"))continue;
        if(auto range=d.TryLookup(L"responsive");range&&range.ValueType()==JsonValueType::Object)return d;
        // Custom packages keep their authored discrete set, never its bounding rectangle.
        if(Str(d,L"type").starts_with(L"custom.")&&d.GetNamedArray(L"sizes",JsonArray{}).Size()>1)return d;
        break;
    }
    return nullptr;
}
namespace NativeFolderResize {
inline std::vector<Place> CardSizes(Board const &board,std::wstring const &key,Place fixed,JsonObject const &definition){
    auto sizes=Sizes(board,key,fixed,false,8);
    std::vector<Place> allowed;
    for(auto const &item:definition.GetNamedArray(L"sizes")){
        auto size=item.GetObject();
        allowed.push_back({0,0,static_cast<int>(Num(size,L"columns")),static_cast<int>(Num(size,L"rows"))});
    }
    Restrict(sizes,allowed);
    return sizes;
}
inline D2D1_RECT_F Grip(D2D1_RECT_F bounds,float radius){
    float side=std::clamp(radius+4.f,18.f,28.f);
    return {bounds.right-side,bounds.bottom-side,bounds.right+3,bounds.bottom+3};
}
}

// A folder resize keeps one drawable per visible file. A snap retargets these
// visuals from their current compositor values, including when the user reverses.
inline void PaintResizeCorner(NativePaint &,D2D1_RECT_F,float,float opacity=1.f);
struct NativeFolderResizeScene {
    using Cover=NativeFolderCover::Layout<D2D1_RECT_F>;
    static constexpr int Duration=175;
    struct Raster {
        SpriteVisual visual{nullptr};
        CompositionDrawingSurface surface{nullptr};
        int width=0,height=0;
        float2 size{};
        float3 offset{};
        float opacity=0;

        template<class Draw> void Paint(Window &w,ContainerVisual const &parent,D2D1_RECT_F rect,
            float scale,size_t &bytes,size_t budget,Draw draw){
            int px=std::max(1,static_cast<int>(std::ceil((rect.right-rect.left)*scale)));
            int py=std::max(1,static_cast<int>(std::ceil((rect.bottom-rect.top)*scale)));
            auto &g=w.app.graphics;
            if(!visual){
                visual=g.compositor.CreateSpriteVisual();visual.Opacity(0);
                parent.Children().InsertAtTop(visual);
            }
            if(width!=px||height!=py){
                size_t next=static_cast<size_t>(px)*py*4,old=static_cast<size_t>(width)*height*4;
                if(bytes-old+next>budget)throw std::runtime_error("Folder resize surface budget");
                auto pixels=g.composition.CreateDrawingSurface({static_cast<float>(px),static_cast<float>(py)},
                    Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,
                    Windows::Graphics::DirectX::DirectXAlphaMode::Premultiplied);
                visual.Brush(g.compositor.CreateSurfaceBrush(pixels));
                surface=std::move(pixels);bytes=bytes-old+next;width=px;height=py;
            }
            auto interop=surface.as<abiComposition::ICompositionDrawingSurfaceInterop>();
            com_ptr<ID2D1DeviceContext> dc;POINT origin{};
            check_hresult(interop->BeginDraw(nullptr,__uuidof(ID2D1DeviceContext),dc.put_void(),&origin));
            bool ended=false;
            try{
                dc->SetDpi(scale*96,scale*96);
                dc->SetTransform(D2D1::Matrix3x2F::Translation(origin.x/scale-rect.left,origin.y/scale-rect.top));
                dc->Clear(D2D1::ColorF(0,0));
                NativePaint paint(dc.get(),g,Preview70Theme::systemDark);
                draw(paint);
                auto hr=interop->EndDraw();ended=true;check_hresult(hr);
            }catch(...){if(!ended)interop->EndDraw();throw;}
        }
        void Pose(Compositor const &c,D2D1_RECT_F rect,float scale,float alpha,bool animate,bool resize=true){
            if(!visual)return;
            float2 nextSize{(rect.right-rect.left)*scale,(rect.bottom-rect.top)*scale};
            float3 nextOffset{rect.left*scale,rect.top*scale,0};
            if(animate&&nextSize!=size&&resize)NativeMorphFrame::Vector2(c,visual,L"Size",nextSize,Duration);
            else if(!animate||!resize){visual.StopAnimation(L"Size");visual.Size(nextSize);}
            if(animate){
                if(nextOffset!=offset)NativeInteractionMotion::Vector(c,visual,L"Offset",nextOffset,Duration);
                if(alpha!=opacity)NativeInteractionMotion::Opacity(c,visual,alpha,Duration);
            }else{
                visual.StopAnimation(L"Offset");visual.Offset(nextOffset);
                visual.StopAnimation(L"Opacity");visual.Opacity(alpha);
            }
            size=nextSize;offset=nextOffset;opacity=alpha;
        }
        void Hide(Compositor const &c,bool animate){
            if(!visual||opacity==0)return;
            if(animate)NativeInteractionMotion::Opacity(c,visual,0,Duration);
            else{visual.StopAnimation(L"Opacity");visual.Opacity(0);}
            opacity=0;
        }
    };
    struct Piece {
        Raster icon,label;
        int index=0;
        std::wstring name;
        float labelFont=0;
    };
    NativeMorphFrame frame;
    ContainerVisual layer{nullptr};
    Raster caption,opener,drawerChrome;
    std::map<std::wstring,Piece> pieces;
    std::optional<Cover> layout;
    std::wstring scheme;
    size_t bytes=0,budget=0;
    float scale=1;
    bool glass=false;

    static D2D1_RECT_F Local(D2D1_RECT_F rect,D2D1_RECT_F body){
        return {rect.left-body.left,rect.top-body.top,rect.right-body.left,rect.bottom-body.top};
    }
    static D2D1_RECT_F Hidden(Cover const &cover,int index){
        auto rect=cover.drawer?cover.Cell(index):cover.Corner();
        if(cover.drawer){
            auto clip=cover.Viewport(cover.Lane(index));
            float dy=std::clamp(rect.top,clip.top,clip.bottom)-rect.top;
            rect.top+=dy;rect.bottom+=dy;
        }
        float pad=(rect.right-rect.left)*.23f;
        return Local({rect.left+pad,rect.top+pad,rect.right-pad,rect.bottom-pad},cover.bounds);
    }
    void PaintIcon(Window &w,Piece &piece,Tile const &tile){
        constexpr float side=76;
        auto rect=D2D1::RectF(0,0,side,side);
        piece.icon.Paint(w,frame.content,rect,std::min(scale,2.f),bytes,budget,
            [&](NativePaint &paint){w.PaintFolderMember(paint,tile,rect,scheme);});
    }
    // Repaint only on a snapped change. Keep glyph pixels at their final size;
    // the compositor retargets the rounded crop and the separate corner handle.
    Raster card,prior,handle;
    NativeCornerGeometry::Shape crop{nullptr};
    void UpdateCard(Window &w,Tile const &source,D2D1_RECT_F allocated,Place span,bool animate){
        auto &g=w.app.graphics;auto c=g.compositor;scale=w.dpi/96;
        Tile tile;tile.key=source.key;tile.card=JsonObject{};
        for(auto const &field:source.card)tile.card.Insert(field.Key(),field.Value());
        Put(tile.card,L"columns",double(span.w));Put(tile.card,L"rows",double(span.h));
        auto rect=NativeCardGeometry::FromAllocated(tile,allocated);
        float width=rect.right-rect.left,height=rect.bottom-rect.top;
        float2 size{width*scale,height*scale};
        float radius=NativeCardGeometry::Radius(width,float(span.w))*scale;
        if(!layer){
            budget=std::min<size_t>(8*1024*1024,SurfaceLimit-std::min(SurfaceLimit,w.estimatedSurfaceBytes+w.cardBackdropBytes));
            layer=c.CreateContainerVisual();layer.Size({w.width*1.f,w.height*1.f});
            crop=NativeCornerGeometry::Shape{c};layer.Clip(c.CreateGeometricClip(crop));
            w.pageLayer.Children().InsertAtTop(layer);
        }
        layer.Offset({rect.left*scale,rect.top*scale,0});
        if(animate)crop.Animate(size,radius,Duration,NativeInteractionMotion::Ease(c));
        else {crop.Stop();crop.Set(size,radius);}
        if(prior.visual){
            layer.Children().Remove(prior.visual);bytes-=size_t(prior.width)*prior.height*4;prior=Raster{};
        }
        if(card.visual&&animate&&(size.x<card.size.x||size.y<card.size.y)){
            prior=std::move(card);card=Raster{};prior.Hide(c,true);
        }
        D2D1_RECT_F local{0,0,width,height};
        card.Paint(w,layer,local,scale,bytes,budget,[&](NativePaint &paint){
            w.PaintCard(paint.c,tile,local,NativeCardRenderPurpose::Detached);
        });
        card.Pose(c,local,scale,1,false);
        if(!handle.visual){
            D2D1_RECT_F square{0,0,24,24};
            handle.Paint(w,layer,square,scale,bytes,budget,[&](NativePaint &paint){PaintResizeCorner(paint,square,18);});
        }else{
            layer.Children().Remove(handle.visual);layer.Children().InsertAtTop(handle.visual);
        }
        handle.Pose(c,{width-24,height-24,width,height},scale,1,animate,false);
    }
    void RefreshIcon(Window &w,Tile const &folder,std::wstring const &key){
        auto found=pieces.find(key);
        if(found==pieces.end())return;
        auto &piece=found->second;
        if(piece.index<static_cast<int>(folder.items.size())&&folder.items[piece.index].key==key)
            PaintIcon(w,piece,folder.items[piece.index]);
    }
    void Update(Window &w,Tile const &folder,D2D1_RECT_F allocated,Cover const &next,bool animate){
        auto &g=w.app.graphics;auto c=g.compositor;
        Preview70Theme theme{.dark=Preview70Theme::systemDark,.translucency=g.translucency};
        auto pixelSize=[&](D2D1_RECT_F rect){return float2{(rect.right-rect.left)*scale,(rect.bottom-rect.top)*scale};};
        scale=w.dpi/96;
        auto size=pixelSize(next.bounds);
        float radius=next.radius*scale;
        float3 origin{next.bounds.left*scale,next.bounds.top*scale,0};
        if(!layer){
            budget=std::min<size_t>(8*1024*1024,SurfaceLimit-std::min(SurfaceLimit,w.estimatedSurfaceBytes+w.cardBackdropBytes));
            scheme=HonorScheme(w.app.model.preferences);
            layer=c.CreateContainerVisual();layer.Size(w.root.Size());layer.IsVisible(false);
            w.pageLayer.Children().InsertAtTop(layer);
            auto backdrop=w.cardBackdrops.find(folder.key);
            glass=!NativeLowPower(w.app.model)&&(backdrop!=w.cardBackdrops.end()||w.materialPreview);
            frame.Create(g,layer,w.root.Size(),size,radius,NativeFolderAppearance::Tint(theme,glass),theme.dark,
                backdrop==w.cardBackdrops.end()?CompositionBrush{nullptr}:backdrop->second.Brush(),scale,true,
                NativeFolderAppearance::BorderWidth(true)*scale,NativeFolderAppearance::Border(theme.dark,true));
            if(!NativeLowPower(w.app.model)){
                // The smaller strip corner leaves the mask hollow at both widths.
                float strip=NativeCardGeometry::Corner*w.RootUnit()*96/NativeCardGeometry::Cell*.88f;
                float shadowRadius=std::min(next.radius,strip);
                if(!frame.shadow.Create(g,frame.root,size,shadowRadius,scale,theme.dark,budget,NativePanelShadow::Style::Folder))
                    throw std::runtime_error("Folder resize shadow unavailable");
                bytes+=frame.shadow.bytes;
            }
        }
        if(animate){
            frame.Animate(c,size,radius,NativeFolderAppearance::Tint(theme,glass),Duration);
            NativeInteractionMotion::Vector(c,frame.root,L"Offset",origin,Duration);
        }else{
            frame.SetSize(size,radius);
            frame.root.StopAnimation(L"Offset");frame.root.Offset(origin);
        }
        int count=static_cast<int>(folder.items.size());
        w.app.honor.Scheme(scheme);
        for(int lane=0;lane<next.lanes;++lane){
            auto [first,last]=next.VisibleRange(count,lane);
            for(int index=first;index<last;++index){
                auto const &tile=folder.items[index];
                auto [entry,fresh]=pieces.try_emplace(tile.key);
                auto &piece=entry->second;piece.index=index;
                if(fresh){
                    PaintIcon(w,piece,tile);
                    if(layout)piece.icon.Pose(c,Hidden(*layout,index),scale,0,false);
                }
                auto rect=Local(next.Item(index,count),next.bounds);
                piece.icon.Pose(c,rect,scale,1,animate);
                if(!next.names||(!next.drawer&&index>=next.MainCount(count))){piece.label.Hide(c,animate);continue;}
                auto label=Local(next.Name(index),next.bounds);
                float font=next.drawer?next.DrawerFont():11*next.scale;
                if(!piece.label.visual||piece.labelFont!=font||piece.name!=tile.name||(layout&&layout->drawer!=next.drawer)||
                    piece.label.size!=pixelSize(label)){
                    piece.label.Paint(w,frame.content,label,scale,bytes,budget,[&](NativePaint &p){
                        if(next.drawer)NativeFolderAppearance::DrawerLabel(p,tile.name,label,font);
                        else p.FileLabel(tile.name,label,font);
                    });
                    piece.labelFont=font;piece.name=tile.name;
                    if(piece.label.opacity==0)piece.label.Pose(c,label,scale,0,false,false);
                }
                piece.label.Pose(c,label,scale,1,animate,false);
            }
        }
        for(auto &[key,piece]:pieces)if(!next.Visible(piece.index,count)||
            folder.items[piece.index].key!=key){
            piece.icon.Pose(c,Hidden(next,piece.index),scale,0,animate);
            piece.label.Hide(c,animate);
        }

        if(next.drawer){
            auto body=Local(next.bounds,next.bounds);
            // Only the track and divider use this bitmap. At most 1x DPI is
            // needed for those thin lines; file art and text have their own DPI.
            drawerChrome.Paint(w,frame.content,body,1,bytes,budget,[&](NativePaint &p){
                auto local=next;local.bounds=body;
                NativeFolderAppearance::DrawerTracks(p,local);
            });
            drawerChrome.Pose(c,body,scale,1,false);
        }else drawerChrome.Hide(c,animate);
        if(next.drawer||count<next.Capacity()){
            auto box=next.drawer?next.OpenButton():next.Corner();
            auto local=Local(box,next.bounds),image=Local(box,box);
            if(!opener.visual||(layout&&layout->drawer!=next.drawer)){
                opener.Paint(w,frame.content,image,scale,bytes,budget,
                    [&](NativePaint &p){NativeFolderAppearance::OpenButton(p,image,next.drawer);});
                if(opener.opacity==0)opener.Pose(c,local,scale,0,false);
            }
            opener.Pose(c,local,scale,1,animate);
        }else opener.Hide(c,animate);
        if(folder.HasFolderCaption()){
            auto rect=next.Caption();
            caption.Paint(w,layer,rect,scale,bytes,budget,
                [&](NativePaint &p){w.PaintDesktopName(p.c,folder,allocated,w.RootUnit(),rect);});
            caption.Pose(c,rect,scale,1,animate,false);
        }else caption.Hide(c,animate);
        layout=next;
    }
    void Release(){
        frame.Release();
        if(layer&&layer.Parent())layer.Parent().Children().Remove(layer);
    }
};

inline void Window::ShowFolderResizeGrip(std::wstring const &key){
    if(folderResizeGrip==key)return;
    folderResizeGrip=key;desktopStamp.valid=false;Draw();
}
inline void PaintResizeCorner(NativePaint &paint,D2D1_RECT_F r,float corner,float opacity){
    constexpr float inset=5;
    float radius=std::clamp(corner-inset,5.f,22.f);
    com_ptr<ID2D1Factory> factory;paint.c->GetFactory(factory.put());
    com_ptr<ID2D1PathGeometry> arc;com_ptr<ID2D1GeometrySink> sink;
    check_hresult(factory->CreatePathGeometry(arc.put()));
    check_hresult(arc->Open(sink.put()));
    sink->BeginFigure({r.right-inset,r.bottom-inset-radius},D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddArc(D2D1::ArcSegment({r.right-inset-radius,r.bottom-inset},{radius,radius},0,
        D2D1_SWEEP_DIRECTION_CLOCKWISE,D2D1_ARC_SIZE_SMALL));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    check_hresult(sink->Close());
    auto caps=D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND,D2D1_CAP_STYLE_ROUND);
    com_ptr<ID2D1StrokeStyle> stroke;check_hresult(factory->CreateStrokeStyle(caps,nullptr,0,stroke.put()));
    auto accent=paint.theme.Accent();accent.a*=opacity;
    paint.c->DrawGeometry(arc.get(),paint.Color(accent),3,stroke.get());
}
inline void Window::PaintFolderResizeGrip(NativePaint &paint,NativeFolderCover::Layout<D2D1_RECT_F> const &cover){
    PaintResizeCorner(paint,cover.bounds,cover.radius);
}
inline D2D1_RECT_F Window::FolderResizeAllocated() const{
    auto const &drag=*folderResize;
    auto size=drag.target;
    auto board=app.model.Find(boardId);
    float x=board->originX+size.x*drag.stepX,y=board->originY+size.y*drag.stepY;
    return {x,y,x+(size.w-8.f/96)*drag.stepX,y+(size.h-8.f/96)*drag.stepY};
}
inline bool Window::FolderResizeOwns(std::wstring const &key) const{
    return (folderResize&&folderResize->sceneVisible&&folderResize->key==key)||
        (folderStyleScene&&folderStyleKey==key);
}
inline void Window::EndFolderStyleMotion(){
    if(!folderStyleScene)return;
    folderStyleScene->Release();
    folderStyleScene.reset();
    folderStyleKey.clear();
    if(hwnd)KillTimer(hwnd,FolderStyleTimer);
    desktopStamp.valid=false;
}
inline void Window::RequestFolderStyle(JsonObject const &request,Tile const &tile){
    EndFolderStyleMotion();
    auto board=app.model.Find(boardId);
    auto requested=Str(request,L"coverLayout");
    if(!hwnd||!root||!pageLayer||!board||!folderId.empty()||GridEditing()||folderResize||
        requested==tile.coverLayout||(requested.empty()&&tile.coverLayout==L"row-3")||
        !NativeMotion(app.model)||!NativeMotion(app.model,true)){
        app.Request(request);return;
    }
    auto scene=std::make_shared<NativeFolderResizeScene>();
    try{
        NativeRenderScope rendering(app.relay);
        if(rendering){
            auto allocated=RootBounds(tile.key);
            scene->Update(*this,tile,allocated,CoverLayout(tile,allocated),false);
            if(SetTimer(hwnd,FolderStyleTimer,1250,nullptr)){
                scene->layer.IsVisible(true);folderStyleKey=tile.key;folderStyleScene=scene;
            }
        }
    }catch(...){}
    if(!folderStyleScene){KillTimer(hwnd,FolderStyleTimer);scene->Release();app.Request(request);return;}
    desktopStamp.valid=false;Draw(false);
    auto state=providerState;
    std::weak_ptr<NativeFolderResizeScene> pending=scene;
    auto page=board->pageId,oldStyle=tile.coverLayout;
    app.Request(request,[state,pending,page,oldStyle](JsonObject const &reply){
        auto w=Live(state);auto scene=pending.lock();
        if(!w||!scene||scene!=w->folderStyleScene)return;
        auto board=w->app.model.Find(w->boardId);
        auto tile=w->Find(w->folderStyleKey);
        if(Bool(reply,L"ok")&&board&&board->pageId==page&&tile&&!tile->folder.empty()&&tile->coverLayout!=oldStyle&&
           NativeMotion(w->app.model)&&NativeMotion(w->app.model,true)){
            try{
                NativeRenderScope rendering(w->app.relay);
                if(rendering){
                    auto allocated=w->RootBounds(tile->key);
                    scene->Update(*w,*tile,allocated,w->CoverLayout(*tile,allocated),true);
                    if(SetTimer(w->hwnd,FolderStyleTimer,NativeFolderResizeScene::Duration+16,nullptr))return;
                }
            }catch(...){}
        }
        w->EndFolderStyleMotion();
        w->Draw();
    });
}
inline NativeFolderCover::Layout<D2D1_RECT_F> Window::PreviewFolderCover(Tile const &tile,D2D1_RECT_F rect){
    return folderResize&&folderResize->key==tile.key?
        CoverLayout(tile,FolderResizeAllocated(),folderResize->target.w,folderResize->target.h):CoverLayout(tile,rect);
}
inline void Window::PaintFolderResizePreview(bool animate){
    auto &drag=*folderResize;
    auto tile=Find(drag.key);
    if(!tile)return;
    if(!drag.cardType.empty()&&!NativeMotion(app.model)){
        if(drag.scene)drag.scene->Release();
        drag.scene.reset();drag.sceneVisible=false;drag.settleUntil=0;
        desktopStamp.valid=false;Draw();return;
    }
    bool hadScene=drag.sceneVisible;
    {
        NativeRenderScope rendering(app.relay);
        if(rendering){
            try{
                if(!drag.scene)drag.scene=std::make_shared<NativeFolderResizeScene>();
                bool transition=hadScene&&animate&&NativeMotion(app.model)&&(!drag.cardType.empty()||NativeMotion(app.model,true));
                auto rect=FolderResizeAllocated();
                if(drag.cardType.empty())drag.scene->Update(*this,*tile,rect,PreviewFolderCover(*tile,rect),transition);
                else drag.scene->UpdateCard(*this,*tile,rect,drag.target,transition);
                drag.scene->layer.IsVisible(true);drag.sceneVisible=true;
                drag.settleUntil=transition?GetTickCount64()+NativeFolderResizeScene::Duration:0;
            }catch(...){
                if(drag.scene)drag.scene->Release();
                drag.scene.reset();drag.sceneVisible=false;drag.settleUntil=0;
            }
        }
    }
    if(!drag.sceneVisible||!hadScene){desktopStamp.valid=false;Draw();}
    else if(drag.cardType.empty())RequestIcons();
}
inline void Window::SnapFolderResize(float x,float y){
    ValidateFolderResize();
    if(!folderResize||folderResize->saving)return;
    auto &drag=*folderResize;
    auto next=NativeFolderResize::Closest(drag.sizes,drag.original,drag.target,
        (drag.axes&1)?x-drag.pointer.x:0.f,(drag.axes&2)?y-drag.pointer.y:0.f,drag.stepX,drag.stepY);
    if(NativeFolderResize::SameSize(next,drag.target))return;
    drag.target=next;PaintFolderResizePreview(true);
}
inline void Window::ValidateFolderResize(){
    if(!folderResize)return;
    auto &drag=*folderResize;
    auto board=app.model.Find(boardId);
    auto tile=Find(drag.key);
    if(!board||!tile||(drag.cardType.empty()?tile->folder.empty():
        !tile->card||Str(tile->card,L"type")!=drag.cardType||!ResponsiveDefinition(*tile))||board->pageId!=drag.page||drag.stepX!=board->stepX||
        drag.stepY!=board->stepY||GridEditing()||!folderId.empty()){
        EndFolderResize(false);return;
    }
    auto position=board->positions.find(drag.key);
    if(position==board->positions.end()||position->second.x!=drag.original.x||position->second.y!=drag.original.y){
        EndFolderResize(false);return;
    }
    if(drag.saving&&NativeFolderResize::SameSize(position->second,drag.target)){
        if(drag.confirmed)return;
        drag.confirmed=true;
        auto now=GetTickCount64();
        if(drag.settleUntil<=now||!SetTimer(hwnd,FolderResizeTimer,
            static_cast<UINT>(drag.settleUntil-now)+16,nullptr))EndFolderResize(false);
        return;
    }
    if(!NativeFolderResize::SameSize(position->second,drag.original)||tile->coverLayout!=drag.layout){
        EndFolderResize(false);return;
    }
    if(drag.saving||drag.revision==app.model.revision)return;
    // Never resize a card against a changed layout or a different catalog.
    if(!drag.cardType.empty()){EndFolderResize(false);return;}
    drag.sizes=NativeFolderResize::Sizes(*board,drag.key,drag.original,drag.layout==L"app-drawer");
    drag.revision=app.model.revision;
    if(std::none_of(drag.sizes.begin(),drag.sizes.end(),[&](Place size){return NativeFolderResize::SameSize(size,drag.target);})){
        drag.target=drag.original;
    }
    PaintFolderResizePreview(true);
}
inline void Window::EndFolderResize(bool save){
    if(!folderResize)return;
    auto &drag=*folderResize;
    auto tile=save&&!drag.saving?Find(drag.key):nullptr;
    if(tile&&!NativeFolderResize::SameSize(drag.original,drag.target)){
        drag.saving=true;
        if(GetCapture()==hwnd)ReleaseCapture();
        JsonObject request;
        Put(request,L"op",std::wstring(drag.cardType.empty()?L"folder-action":L"card-action"));Put(request,L"kind",std::wstring(L"resize"));
        Put(request,L"board",boardId);
        if(drag.cardType.empty())Put(request,L"folderId",tile->folder);
        else Put(request,L"cardId",Str(tile->card,L"id"));
        Put(request,L"menuRevision",static_cast<double>(drag.revision));
        Put(request,L"columns",static_cast<double>(drag.target.w));Put(request,L"rows",static_cast<double>(drag.target.h));
        if(!drag.layout.empty()&&drag.layout!=L"row-3")Put(request,L"coverLayout",drag.layout);
        // Keep the reflow visible until the layout snapshot is ready and the
        // last compositor transition has reached the matching size.
        auto life=providerState;auto id=drag.requestId=app.nextId+1;
        SetTimer(hwnd,FolderResizeTimer,1250,nullptr);
        app.Request(request,[this,life,id](JsonObject const &reply){
            if(!life->alive||!folderResize||!folderResize->saving||folderResize->requestId!=id||Bool(reply,L"ok"))return;
            EndFolderResize(false);Draw();
        });
        return;
    }
    if(drag.scene)drag.scene->Release();
    bool captured=!drag.saving&&GetCapture()==hwnd;
    folderResize.reset();desktopStamp.valid=false;
    if(hwnd){KillTimer(hwnd,FolderResizeTimer);InvalidateRect(hwnd,nullptr,FALSE);}
    if(captured)ReleaseCapture();
}
inline bool Window::FolderResizeInput(UINT message,WPARAM w,LPARAM l){
    if(message==WM_TIMER&&w==FolderStyleTimer){
        EndFolderStyleMotion();Draw();return true;
    }
    if(message==WM_TIMER&&w==FolderResizeTimer){
        EndFolderResize(false);Draw();return true;
    }
    if(message==WM_SIZE||message==WM_DISPLAYCHANGE||message==WM_DPICHANGED||message==WM_WTSSESSION_CHANGE){
        if(folderResize||!folderResizeGrip.empty()){
            EndFolderResize(false);folderResizeGrip.clear();desktopStamp.valid=false;
        }
        return false;
    }
    float x=GET_X_LPARAM(l)*96/dpi,y=GET_Y_LPARAM(l)*96/dpi;
    if(folderResize&&!folderResize->saving){
        if(message==WM_KILLFOCUS&&!folderResize->cardType.empty()&&NativeActivity::Handles(folderResize->cardType)){
            EndFolderResize(false);return false;
        }
        if(message==WM_MOUSEMOVE){SnapFolderResize(x,y);return true;}
        if(message==WM_LBUTTONUP){SnapFolderResize(x,y);EndFolderResize(true);if(!folderResize)Draw();return true;}
        if(message==WM_CANCELMODE||message==WM_CAPTURECHANGED||(message==WM_KEYDOWN&&w==VK_ESCAPE)){
            EndFolderResize(false);Draw();return true;
        }
        if(message==WM_MOUSEWHEEL||message==WM_RBUTTONDOWN||message==WM_RBUTTONUP)return true;
        if(message==WM_SETCURSOR){SetCursor(LoadCursorW(nullptr,NativeActivityData::Cursor(folderResize->axes)));return true;}
    }
    bool press=message==WM_LBUTTONDOWN||message==WM_LBUTTONDBLCLK;
    bool cursor=message==WM_SETCURSOR&&LOWORD(l)==HTCLIENT;
    if(!press&&!cursor)return false;
    if(folderResizeGrip.empty()&&(!app.model.components||(cursor&&activityHover.empty())))return false;
    if(folderResizeGrip.empty()&&press){
        auto page=app.model.Find(boardId);
        if(!page||!page->activityCards)return false;
    }
    if(cursor){
        POINT point{};GetCursorPos(&point);ScreenToClient(hwnd,&point);
        x=point.x*96/dpi;y=point.y*96/dpi;
    }
    if(!folderId.empty()||GridEditing()||renaming)return false;
    // Fresh pointer hit for presses, cached hover for cursor changes. Buttons
    // take precedence over a card edge, especially on a narrow recorder.
    auto tile=folderResizeGrip.empty()?Find(cursor?activityHover:Hit(x,y)):
        focusKey==folderResizeGrip?Find(folderResizeGrip):nullptr;
    unsigned axes=3;
    if(folderResizeGrip.empty()){
        if(!tile||!tile->card||!NativeActivity::Handles(Str(tile->card,L"type"))||pressed||dragging||marquee)return false;
        axes=ActivityResizeAxes(app.model,*tile,CardBounds(tile->key),x,y);
        if(!axes)return false;
    }
    if(tile){
        auto definition=ResponsiveDefinition(*tile);
        bool hit=false;
        if(definition)hit=folderResizeGrip.empty()||Inside(NativeFolderResize::Grip(CardBounds(tile->key),18.f),x,y);
        else if(!tile->folder.empty()){
            auto cover=CoverLayout(*tile,RootBounds(tile->key));
            hit=Inside(NativeFolderResize::Grip(cover.bounds,cover.radius),x,y)&&
                (!cover.drawer||!Inside(cover.OpenButton(),x,y));
        }
        if(hit){
            if(cursor){SetCursor(LoadCursorW(nullptr,NativeActivityData::Cursor(axes)));return true;}
            if(folderResize)return true;
            EndFolderStyleMotion();
            auto board=app.model.Find(boardId);if(!board||!pageLayer)return false;
            auto position=board->positions.find(tile->key);if(position==board->positions.end())return false;
            auto shape=position->second;
            folderResize.emplace();auto &drag=*folderResize;
            drag.key=tile->key;drag.page=board->pageId;drag.layout=tile->coverLayout;drag.original=drag.target=shape;
            drag.pointer={x,y};drag.stepX=board->stepX;drag.stepY=board->stepY;drag.revision=app.model.revision;
            if(definition){
                drag.cardType=Str(tile->card,L"type");
                drag.sizes=NativeFolderResize::CardSizes(*board,drag.key,shape,definition);
                drag.axes=axes;
                if(axes!=3)std::erase_if(drag.sizes,[&](auto const &s){
                    return axes==1?s.h!=shape.h:s.w!=shape.w;
                });
            }else drag.sizes=NativeFolderResize::Sizes(*board,drag.key,shape,drag.layout==L"app-drawer");
            if(app.menus)app.menus->Close(true,true);
            HideFileHover();SetFocus(hwnd);SetCapture(hwnd);
            if(definition&&GetCapture()!=hwnd){EndFolderResize(false);return true;}
            PaintFolderResizePreview(false);return true;
        }
    }
    if(press)ShowFolderResizeGrip(L"");
    return false;
}
