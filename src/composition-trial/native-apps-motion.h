#pragma once

namespace NativeAppsPanel {
inline bool SameRect(D2D1_RECT_F a,D2D1_RECT_F b)
{
    return a.left==b.left&&a.top==b.top&&a.right==b.right&&a.bottom==b.bottom;
}

template<class Painter>
void DrawSurface(CompositionDrawingSurface const &texture,float dpi,D2D1_POINT_2F origin,Painter &&paint)
{
    auto interop=texture.as<abiComposition::ICompositionDrawingSurfaceInterop>();
    com_ptr<ID2D1DeviceContext> canvas;POINT offset{};
    check_hresult(interop->BeginDraw(nullptr,__uuidof(ID2D1DeviceContext),canvas.put_void(),&offset));
    try{
        canvas->SetDpi(dpi,dpi);
        canvas->SetTransform(D2D1::Matrix3x2F::Translation(offset.x*96/dpi-origin.x,offset.y*96/dpi-origin.y));
        canvas->Clear(D2D1::ColorF(0,0));
        paint(canvas.get());
    }catch(...){interop->EndDraw();throw;}
    check_hresult(interop->EndDraw());
}

inline CompositionDrawingSurface Surface(Graphics &graphics,float2 dimensions)
{
    return graphics.composition.CreateDrawingSurface({dimensions.x,dimensions.y},
        Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,
        Windows::Graphics::DirectX::DirectXAlphaMode::Premultiplied);
}
}

inline void NativePopup::ReleaseAppsShifts()
{
    auto release=[](NativeAppsPanel::DragGrid &motion){
        if(motion.layer&&motion.layer.Parent())motion.layer.Parent().Children().Remove(motion.layer);
        motion={};
    };
    release(appsRootShift);release(appsChildShift);appsShiftBytes=0;
}

inline void NativePopup::SyncAppsShifts()
{
    using namespace NativeAppsPanel;
    if(!appsGroupDragging||!popupRoot||!NativeMotion(app.model))return;
    auto &graphics=app.graphics;
    float scale=dpi/96;
    auto sync=[&](DragGrid &motion,Grid const &grid,bool child){
        if(motion.destinations.empty()&&motion.sprites.empty())return;
        if(!motion.layer){
            auto layer=graphics.compositor.CreateContainerVisual();
            layer.Size({width*scale,height*scale});
            auto clip=graphics.compositor.CreateInsetClip();
            clip.LeftInset(grid.viewport.left*scale);clip.TopInset(grid.viewport.top*scale);
            clip.RightInset((width-grid.viewport.right)*scale);clip.BottomInset((height-grid.viewport.bottom)*scale);
            layer.Clip(clip);
            if(!child&&appsFolderVisual)popupRoot.Children().InsertBelow(layer,appsFolderVisual);
            else if(appsDragImage)popupRoot.Children().InsertBelow(layer,appsDragImage);
            else popupRoot.Children().InsertAtTop(layer);
            motion.layer=layer;
        }
        for(int index=0;index<static_cast<int>(rows.size());++index){
            auto const &row=rows[index];
            if(!IsTile(row)||row.offscreen||IsChild(row)!=child||index==pressedTray)continue;
            auto moved=motion.destinations.find(index);
            auto bounds=moved==motion.destinations.end()?row.rect:moved->second;
            auto found=motion.sprites.find(index);
            if(found==motion.sprites.end()){
                if(SameRect(row.rect,bounds))continue;
                float2 pixels{std::ceil((row.rect.right-row.rect.left)*scale),std::ceil((row.rect.bottom-row.rect.top)*scale)};
                size_t cost=static_cast<size_t>(pixels.x)*static_cast<size_t>(pixels.y)*4;
                if(appsShiftBytes+cost>MotionBudget)continue;

                auto tileTexture=Surface(graphics,pixels);
                DrawSurface(tileTexture,dpi,{},[&](auto canvas){
                    NativePaint paint(canvas,graphics,dark);
                    PaintAppsTile(paint,index,{0,0,row.rect.right-row.rect.left,row.rect.bottom-row.rect.top},false);
                });
                ShiftSprite sprite;
                sprite.visual=graphics.compositor.CreateSpriteVisual();
                sprite.visual.Size(pixels);
                sprite.visual.Brush(graphics.compositor.CreateSurfaceBrush(tileTexture));
                sprite.visual.Offset({row.rect.left*scale,row.rect.top*scale,0});
                motion.layer.Children().InsertAtTop(sprite.visual);
                found=motion.sprites.emplace(index,std::move(sprite)).first;
                appsShiftBytes+=cost;
            }
            auto &sprite=found->second;
            if(!sprite.positioned||!SameRect(sprite.destination,bounds)){
                NativeTrayOrder::AnimateSlot(graphics.compositor,sprite.visual,{bounds.left*scale,bounds.top*scale,0});
                sprite.destination=bounds;
                sprite.positioned=true;
            }
        }
    };
    try{sync(appsRootShift,appsRootGrid,false);sync(appsChildShift,appsChildGrid,true);}
    catch(hresult_error const &){
        auto root=std::move(appsRootShift.destinations),child=std::move(appsChildShift.destinations);
        auto rootGap=appsRootShift.gap,childGap=appsChildShift.gap;
        ReleaseAppsShifts();
        appsRootShift.destinations=std::move(root);appsChildShift.destinations=std::move(child);
        appsRootShift.gap=rootGap;appsChildShift.gap=childGap;
    }
}

inline void NativePopup::ReleaseAppsFolderVisual()
{
    if(hwnd)KillTimer(hwnd,NativeAppsPanel::FolderTimer);
    if(appsFolderVisual&&appsFolderVisual.Parent())appsFolderVisual.Parent().Children().Remove(appsFolderVisual);
    appsFolderVisual=nullptr;appsFolderSurface=nullptr;appsFolderVisualId.clear();appsFolderClosing=false;
}

inline void NativePopup::SyncAppsFolderVisual()
{
    using namespace NativeAppsPanel;
    if(!popupRoot||!NativeMotion(app.model)){
        ReleaseAppsFolderVisual();
        return;
    }
    auto &graphics=app.graphics;
    auto &compositor=graphics.compositor;
    float scale=dpi/96;
    if(!AppsFolderOpen()){
        if(!appsFolderVisual||appsFolderClosing)return;
        appsFolderClosing=true;
        NativeInteractionMotion::Vector(compositor,appsFolderVisual,L"Scale",{.95f,.95f,1},FolderCloseMs);
        NativeInteractionMotion::Opacity(compositor,appsFolderVisual,0,FolderCloseMs);
        if(!hwnd||!SetTimer(hwnd,FolderTimer,FolderCloseMs+16,nullptr))ReleaseAppsFolderVisual();
        return;
    }
    constexpr float halo=9;
    auto b=appsFolderBounds;D2D1_POINT_2F origin{b.left-halo,b.top-halo};
    float2 pixels{std::ceil((b.right-b.left+2*halo)*scale),std::ceil((b.bottom-b.top+2*halo)*scale)};
    if(pixels.x*pixels.y*4>4*1024*1024){ReleaseAppsFolderVisual();return;}
    try{
        auto id=Str(Data(),L"appsFolderId");
        bool enter=!appsFolderVisual||appsFolderVisualId!=id||appsFolderClosing;
        if(enter)ReleaseAppsFolderVisual();
        if(!appsFolderVisual){
            appsFolderVisual=compositor.CreateSpriteVisual();
            appsFolderVisualId=std::move(id);
            if(appsChildShift.layer)popupRoot.Children().InsertBelow(appsFolderVisual,appsChildShift.layer);
            else if(appsDragImage)popupRoot.Children().InsertBelow(appsFolderVisual,appsDragImage);
            else popupRoot.Children().InsertAtTop(appsFolderVisual);
        }
        if(!appsFolderSurface||appsFolderVisual.Size()!=pixels){
            appsFolderSurface=Surface(graphics,pixels);
            appsFolderVisual.Brush(compositor.CreateSurfaceBrush(appsFolderSurface));
            appsFolderVisual.Size(pixels);
            appsFolderVisual.CenterPoint({pixels.x/2,pixels.y/2,0});
        }
        DrawSurface(appsFolderSurface,dpi,origin,[&](auto canvas){PaintAppsFolder(canvas);});
        float3 position{origin.x*scale,origin.y*scale,0};
        if(enter){
            appsFolderVisual.Offset({position.x,position.y+8*scale,0});
            appsFolderVisual.Scale({.95f,.95f,1});
            appsFolderVisual.Opacity(0);
            NativeInteractionMotion::Vector(compositor,appsFolderVisual,L"Scale",{1,1,1},FolderOpenMs);
            NativeInteractionMotion::Vector(compositor,appsFolderVisual,L"Offset",position,FolderOpenMs);
            NativeInteractionMotion::Opacity(compositor,appsFolderVisual,1,FolderOpenMs);
        }else appsFolderVisual.Offset(position);
    }catch(hresult_error const &){ReleaseAppsFolderVisual();}
}

inline void NativePopup::MoveAppsDrag(float x,float y)
{
    using namespace NativeAppsPanel;
    if(appsDropPending||!AppsDragSource(pressedTray))return;
    x-=contentX;y-=contentY;
    appsDragPoint={x,y};
    bool first=!appsGroupDragging;
    appsGroupDragging=true;
    auto spot=AppsDropAt(x,y);
    if(first){
        hover=-1;interactionVisual.Release(popupRoot);
        if(tooltip)SendMessageW(tooltip,TTM_POP,0,0);
        float scale=dpi/96,pixels=std::ceil(DragSize*scale);
        if(popupRoot&&NativeMotion(app.model)&&pixels*pixels*4<=64*1024){
            NativeRenderScope render(app.relay);
            if(render)try{
                auto &graphics=app.graphics;
                auto texture=Surface(graphics,{pixels,pixels});
                DrawSurface(texture,dpi,{},[&](auto canvas){
                    NativeFileSelection::Paint(canvas,{1,1,DragSize-1,DragSize-1},NativeFileSelection::Radius,true,false,false);
                    NativePaint paint(canvas,graphics,dark);
                    auto value=Data().GetNamedArray(L"rows").GetAt(pressedTray).GetObject();
                    PaintAppsIcon(paint,rows[pressedTray],{4,4,4+IconSize,4+IconSize},Bool(value,L"folder"),paint.theme.Ink(),value);
                });
                auto ghost=graphics.compositor.CreateSpriteVisual();
                ghost.Size({DragSize*scale,DragSize*scale});ghost.Opacity(.92f);
                ghost.Brush(graphics.compositor.CreateSurfaceBrush(texture));
                popupRoot.Children().InsertAtTop(ghost);
                appsDragImage=ghost;
            }catch(hresult_error const &){}
        }
    }
    if(appsDragImage)appsDragImage.Offset({(x+8)*dpi/96,(y+8)*dpi/96,0});
    if(hwnd)SetCursor(LoadCursorW(nullptr,spot.action?IDC_SIZEALL:IDC_NO));
    if(first||spot!=appsDrop){BuildAppsPreview(spot);Draw();}
}

inline bool NativePopup::ResetAppsDrag()
{
    bool wasDragging=appsGroupDragging;
    bool hadFeedback=wasDragging||AppsTilePressed();
    appsGroupDragging=false;appsDropPending=false;appsDrop={};appsDropHover=-1;appsDeferredDrop=nullptr;
    if(hwnd)KillTimer(hwnd,NativeAppsPanel::SettleTimer);
    if(appsDragImage&&appsDragImage.Parent())appsDragImage.Parent().Children().Remove(appsDragImage);
    appsDragImage=nullptr;
    ReleaseAppsShifts();
    pressedTray=-1;trayDragging=false;
    if(wasDragging&&hwnd)SetCursor(LoadCursorW(nullptr,IDC_ARROW));
    return hadFeedback;
}

inline void NativePopup::FinishAppsDrop()
{
    using namespace NativeAppsPanel;
    if(!appsDropPending)return;
    auto now=GetTickCount64();
    auto next=appsDeferredDrop?appsDropReady:appsDropDeadline;
    if(now<next&&hwnd&&SetTimer(hwnd,SettleTimer,static_cast<UINT>(next-now),nullptr))return;
    auto update=appsDeferredDrop;
    ResetAppsDrag();
    if(update)Update(update);
    else Draw();
}

inline bool NativePopup::ReleaseAppsPress(int hit,float x,float y)
{
    using namespace NativeAppsPanel;
    if(appsDropPending)return true;
    int source=pressedTray;
    bool dragged=trayDragging;
    auto spot=dragged?AppsDropAt(x-contentX,y-contentY):DropSpot{};
    if(spot.action){
        BuildAppsPreview(spot);
        appsDropPending=true;trayDragging=false;
        if(hwnd&&GetCapture()==hwnd)ReleaseCapture();
        auto now=GetTickCount64();
        appsDropReady=now+(NativeMotion(app.model)?NativeTrayOrder::SlotMotionMs+16:1);
        appsDropDeadline=now+900;
        auto gap=IsChild(rows[source])&&!IsExtract(spot.action)?appsChildShift.gap:appsRootShift.gap;
        if(appsDragImage&&gap.right>gap.left){
            float scale=dpi/96;
            NativeTrayOrder::AnimateSlot(app.graphics.compositor,appsDragImage,
                {(gap.left+(gap.right-gap.left-DragSize)/2)*scale,(gap.top+1)*scale,0});
        }
        Command(rows[source],Num(Data(),L"appsRevision"),spot.action,spot.row<0?L"":rows[spot.row].id);
        Draw();
        if(!hwnd||!SetTimer(hwnd,SettleTimer,static_cast<UINT>(appsDropDeadline-now),nullptr))FinishAppsDrop();
        return true;
    }

    bool feedback=ResetAppsDrag();
    if(hwnd&&GetCapture()==hwnd)ReleaseCapture();
    if(feedback){
        if(!dragged)SyncInteraction(hit);
        Draw();
    }
    return dragged||source<0||source!=hit;
}
