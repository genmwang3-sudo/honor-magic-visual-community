#pragma once

namespace NativeDropAnimation {
inline void ShowGuide(Compositor const &compositor,ShapeVisual const &guide,bool visible){
    namespace P=NativeDesktopPlacement;
    NativeInteractionMotion::Opacity(compositor,guide,visible?1.f:0.f,P::FadeMs);
    auto scale=compositor.CreateVector2KeyFrameAnimation();
    scale.InsertExpressionKeyFrame(0,L"this.StartingValue");
    float size=visible?1.f:P::HiddenGuideScale;
    scale.InsertKeyFrame(1,{size,size},compositor.CreateCubicBezierEasingFunction({.22f,1},{.36f,1}));
    scale.Duration(std::chrono::milliseconds(P::GuideScaleMs));
    for(auto const &shape:guide.Shapes())shape.StartAnimation(L"Scale",scale);
}

inline void Slide(Compositor const &compositor,CompositionSpriteShape const &geometry,float2 target){
    auto animation=compositor.CreateVector2KeyFrameAnimation();
    animation.SetVector2Parameter(L"destination",target);
    animation.InsertExpressionKeyFrame(0,L"this.StartingValue");
    const auto linear=compositor.CreateLinearEasingFunction();
    const NativeDesktopPlacement::Spring spring(380,36);
    constexpr int samples=16;
    for(int i=1;i<samples;++i){
        float progress=static_cast<float>(i)/samples;
        auto weight=std::to_wstring(spring.Position(1,0,progress*NativeDesktopPlacement::TravelMs/1000));
        animation.InsertExpressionKeyFrame(progress,L"destination + (this.StartingValue - destination) * "+weight,linear);
    }
    animation.InsertKeyFrame(1,target,linear);
    animation.Duration(std::chrono::milliseconds(NativeDesktopPlacement::TravelMs));
    geometry.StartAnimation(L"Offset",animation);
}

inline void Settle(Compositor const &compositor,Visual const &tile,float2 from,float2 to,float2 speed){
    auto animation=compositor.CreateVector3KeyFrameAnimation();
    const auto linear=compositor.CreateLinearEasingFunction();
    const NativeDesktopPlacement::Spring spring(440,39);
    constexpr int samples=17;
    for(int i=0;i<samples;++i){
        float progress=static_cast<float>(i)/samples,time=progress*NativeDesktopPlacement::SettleMs/1000;
        animation.InsertKeyFrame(progress,{to.x+spring.Position(from.x-to.x,speed.x,time),
            to.y+spring.Position(from.y-to.y,speed.y,time),0},linear);
    }
    animation.InsertKeyFrame(1,{to.x,to.y,0},linear);
    animation.Duration(std::chrono::milliseconds(NativeDesktopPlacement::SettleMs));
    tile.Offset({from.x,from.y,0});
    tile.StartAnimation(L"Offset",animation);
}
}

inline Window::DropFootprint Window::DropShape(Tile const *tile,Board const &board,Place const &slot)
{
    auto allocated=NativeDesktopPlacement::Cell(board,slot);
    if(tile&&tile->card){
        auto r=NativeCardGeometry::FromAllocated(*tile,allocated);
        return {r,NativeCardGeometry::Radius(r.right-r.left,static_cast<float>(slot.w))};
    }
    if(tile&&!tile->folder.empty()){
        auto cover=CoverLayout(*tile,allocated,slot.w,slot.h);
        return {cover.bounds,cover.radius};
    }
    return {allocated,NativeFileSelection::Radius*board.stepX/96};
}

inline void Window::TrackDropPointer(float x,float y)
{
    if(auto board=app.model.Find(boardId))dropPointer.Track(x,y,GetTickCount64(),board->pageId);
}

inline void Window::HideDropGuide(bool immediate)
{
    namespace P=NativeDesktopPlacement;
    if(hwnd)KillTimer(hwnd,P::GuideIdleTimer);
    dropGuideDrag=nullptr;
    if(!dropVisual){dropGuidePlacement=false;return;}
    if(!immediate){
        if(!dropGuideVisible)return;
        dropGuideVisible=false;
        if(hwnd&&NativeMotion(app.model)&&SetTimer(hwnd,P::GuideHideTimer,P::GuideScaleMs+16,nullptr)){
            NativeDropAnimation::ShowGuide(app.graphics.compositor,dropVisual,false);
            return;
        }
    }
    if(hwnd)KillTimer(hwnd,P::GuideHideTimer);
    if(auto parent=dropVisual.Parent())parent.Children().Remove(dropVisual);
    dropVisual=nullptr;
    dropGuidePlacement=false;
    dropGuideVisible=false;
    dropStamp.clear();
}

inline void Window::RecheckDropGuide()
{
    namespace P=NativeDesktopPlacement;
    KillTimer(hwnd,P::GuideIdleTimer);
    if(!dropGuideDrag||!dropGuideVisible)return;
    auto board=app.model.Find(boardId);
    if(!board||board->pageId!=dropPointer.page||!AcceptDrag(dropGuideDrag)){
        HideDropGuide();
        return;
    }
    auto quiet=GetTickCount64()-dropPointer.moved;
    constexpr UINT delay=90;
    if(quiet<delay&&SetTimer(hwnd,P::GuideIdleTimer,static_cast<UINT>(delay-quiet),nullptr))return;
    auto drag=std::exchange(dropGuideDrag,{nullptr});
    dropPointer.velocity={};
    DropPreview(&drag,dropPointer.point.x,dropPointer.point.y,CanDrop(drag,dropPointer.point.x,dropPointer.point.y));
}

inline void Window::DropPreview(JsonObject const *drag,float x,float y,bool valid,bool forecast)
{
    namespace P=NativeDesktopPlacement;
    if(!drag){
        if(!folderPreviewCommitted)ResetFolderAvoidance();
        HideDropGuide();
        dropPointer={};
        return;
    }
    auto board=app.model.Find(boardId);
    if(!board){HideDropGuide(true);return;}
    bool sameFolder=FolderDropOpen()&&Str(*drag,L"board")==boardId&&Str(*drag,L"folder")==folderId;
    if(sameFolder&&Inside(contentRect,x,y)){
        HideDropGuide();
        if(valid)PreviewFolderDrag(*drag,x,y);
        else if(folderPreviewActive){ResetFolderAvoidance();Draw(false);}
        return;
    }
    if(folderPreviewActive){ResetFolderAvoidance();Draw(false);}
    if(sameFolder||!valid||!root){HideDropGuide();return;}

    std::vector<DropFootprint> footprints;
    bool inside=DropScope(FolderDropOpen(),panelRect,x,y)==FolderDropScope::Folder;
    Tile const *fusionTarget=inside?nullptr:DropCardFusionTarget(*drag,x,y);
    auto hit=inside?DropTarget(x,y):(fusionTarget?fusionTarget:DropContainerTarget(*drag,x,y));
    if(fusionTarget){
        if(hwnd)KillTimer(hwnd,P::GuideIdleTimer);
        dropGuideDrag=nullptr;
        dropPointer.target.reset();
        auto location=board->positions.find(fusionTarget->key);
        if(location!=board->positions.end()){
            auto inner=DropShape(fusionTarget,*board,location->second);
            DropFootprint outer{{inner.bounds.left-5.f,inner.bounds.top-5.f,inner.bounds.right+5.f,inner.bounds.bottom+5.f},inner.radius+5.f};
            footprints.push_back(inner);
            footprints.push_back(outer);
        }
    }else if(inside||hit){
        if(hwnd)KillTimer(hwnd,P::GuideIdleTimer);
        dropGuideDrag=nullptr;
        dropPointer.target.reset();
        if(hit&&inside)footprints.push_back({Bounds(hit->key),NativeFileSelection::Radius});
        else if(hit){
            auto location=board->positions.find(hit->key);
            if(location!=board->positions.end())footprints.push_back(DropShape(hit,*board,location->second));
        }
    }else{
        auto placements=DropPlaces(*drag,x,y,forecast);
        auto anchor=Str(*drag,L"anchor");
        auto members=drag->GetNamedArray(L"keys");
        auto source=app.model.Find(Str(*drag,L"board"));
        auto image=app.dragImage?app.dragImage->get():nullptr;
        for(UINT i=0;i<members.Size()&&i<placements.size();++i){
            auto key=std::wstring(members.GetAt(i).GetString());
            auto captured=image?image->Captured(key):nullptr;
            auto object=captured?&captured->first:nullptr;
            if(!object&&source){
                auto folder=Str(*drag,L"folder");
                auto const *tiles=&source->tiles;
                if(!folder.empty()){
                    auto parent=std::find_if(tiles->begin(),tiles->end(),[&](auto const &tile){return tile.folder==folder;});
                    if(parent!=tiles->end())tiles=&parent->items;
                }
                auto found=std::find_if(tiles->begin(),tiles->end(),[&](auto const &tile){return tile.key==key;});
                if(found!=tiles->end())object=&*found;
            }
            auto slot=placements[i];
            footprints.push_back(DropShape(object,*board,slot));
            if(key==anchor&&dropPointer.moved)dropPointer.target=POINT{slot.x,slot.y};
        }
        auto speed=dropPointer.Velocity(GetTickCount64());
        if(forecast&&hwnd&&!dropGuideDrag&&std::hypot(speed.x,speed.y)>12&&SetTimer(hwnd,P::GuideIdleTimer,90,nullptr))
            dropGuideDrag=*drag;
    }
    if(footprints.empty()){HideDropGuide();return;}

    bool saver=NativeLowPower(app.model);
    std::wstring stamp=std::to_wstring(dpi)+L":"+std::to_wstring(saver)+(fusionTarget?L":fusion":L"");
    for(auto const &[box,radius]:footprints)
        stamp+=L":"+std::to_wstring(box.left)+L":"+std::to_wstring(box.top)+L":"+std::to_wstring(box.right)+
            L":"+std::to_wstring(box.bottom)+L":"+std::to_wstring(radius);
    // Placement is behind both the current and outgoing page. The moving
    // image has its own HWND, but its landing replacement lives in pageLayer;
    // a root-top guide would cover it during handoff, fade and source restore.
    // Container/inside-folder highlighting keeps its foreground semantics.
    bool placement=!inside&&!hit;
    bool reorder=dropGuidePlacement!=placement||(dropVisual&&dropVisual.Parent()!=root);
    if(dropGuideVisible&&dropVisual&&stamp==dropStamp&&!reorder)return;
    dropStamp=std::move(stamp);
    auto &c=app.graphics.compositor;
    bool motion=NativeMotion(app.model);
    bool fresh=!dropVisual;
    if(fresh){
        dropVisual=c.CreateShapeVisual();
        dropVisual.Opacity(motion?0.f:1.f);
    }
    if(fresh||reorder){
        if(auto parent=dropVisual.Parent())parent.Children().Remove(dropVisual);
        if(!placement)root.Children().InsertAtTop(dropVisual);
        else root.Children().InsertAtBottom(dropVisual);
        dropGuidePlacement=placement;
    }
    dropVisual.Size({width,height});
    dropVisual.Scale({dpi/96,dpi/96,1});
    auto shapes=dropVisual.Shapes();
    while(shapes.Size()>footprints.size())shapes.RemoveAtEnd();
    for(uint32_t i=0;i<footprints.size();++i){
        auto const &[box,radius]=footprints[i];
        constexpr float inset=P::GuideStroke/2;
        float2 origin{box.left+inset,box.top+inset};
        float2 size{std::max(1.f,box.right-box.left-2*inset),std::max(1.f,box.bottom-box.top-2*inset)};
        float curve=std::max(0.f,radius-inset);
        float2 center{size.x/2,size.y/2};
        if(i>=shapes.Size()){
            NativeCornerGeometry::Shape geometry{c};geometry.Set(size,curve);
            auto shape=c.CreateSpriteShape(geometry);
            shape.Offset(origin);
            shape.CenterPoint(center);
            if(motion&&!dropGuideVisible)shape.Scale({P::HiddenGuideScale,P::HiddenGuideScale});
            D2D1_COLOR_F strokeColor=fusionTarget?(i==0?D2D1::ColorF(0x3b82f6,0.97f):D2D1::ColorF(0x60a5fa,0.53f)):D2D1::ColorF(0,0);
            D2D1_COLOR_F fillColor=fusionTarget?(i==0?D2D1::ColorF(0x3b82f6,0.18f):D2D1::ColorF(0x3b82f6,0.09f)):D2D1::ColorF(0,0);
            auto toWinColor=[](D2D1_COLOR_F col){return winrt::Windows::UI::Color{static_cast<uint8_t>(col.a*255),static_cast<uint8_t>(col.r*255),static_cast<uint8_t>(col.g*255),static_cast<uint8_t>(col.b*255)};};
            shape.StrokeBrush(c.CreateColorBrush(fusionTarget?toWinColor(strokeColor):P::GuideBorder(saver)));
            shape.FillBrush(c.CreateColorBrush(fusionTarget?toWinColor(fillColor):winrt::Windows::UI::Color{56,255,255,255}));
            shape.StrokeThickness(fusionTarget?(i==0?3.f:4.f):(2*inset));
            shapes.Append(shape);
        }else{
            auto shape=shapes.GetAt(i).as<CompositionSpriteShape>();
            shape.CenterPoint(center);
            if(!motion){shape.StopAnimation(L"Scale");shape.Scale({1,1});}
            D2D1_COLOR_F strokeColor=fusionTarget?(i==0?D2D1::ColorF(0x3b82f6,0.97f):D2D1::ColorF(0x60a5fa,0.53f)):D2D1::ColorF(0,0);
            D2D1_COLOR_F fillColor=fusionTarget?(i==0?D2D1::ColorF(0x3b82f6,0.18f):D2D1::ColorF(0x3b82f6,0.09f)):D2D1::ColorF(0,0);
            auto toWinColor=[](D2D1_COLOR_F col){return winrt::Windows::UI::Color{static_cast<uint8_t>(col.a*255),static_cast<uint8_t>(col.r*255),static_cast<uint8_t>(col.g*255),static_cast<uint8_t>(col.b*255)};};
            shape.StrokeBrush().as<CompositionColorBrush>().Color(fusionTarget?toWinColor(strokeColor):P::GuideBorder(saver));
            shape.FillBrush().as<CompositionColorBrush>().Color(fusionTarget?toWinColor(fillColor):winrt::Windows::UI::Color{56,255,255,255});
            shape.StrokeThickness(fusionTarget?(i==0?3.f:4.f):(2*inset));
            if(motion)NativeDropAnimation::Slide(c,shape,origin);
            else{shape.StopAnimation(L"Offset");shape.Offset(origin);}
            auto geometry=NativeCornerGeometry::Shape::From(shape.Geometry());geometry.Set(size,curve);
        }
    }
    if(!dropGuideVisible){
        if(hwnd)KillTimer(hwnd,P::GuideHideTimer);
        if(motion)NativeDropAnimation::ShowGuide(c,dropVisual,true);
        else{dropVisual.StopAnimation(L"Opacity");dropVisual.Opacity(1);}
        dropGuideVisible=true;
    }
}

inline bool Window::DropMotionOwns(std::wstring const &key) const
{
    if(!dropSettle||!dropSettleKeys.contains(key))return false;
    auto board=app.model.Find(boardId);
    return board&&board->pageId==dropSettlePage;
}

inline bool Window::ClearDropMotion(bool restore)
{
    if(hwnd)KillTimer(hwnd,NativeDesktopPlacement::SettleTimer);
    if(!dropSettle)return false;
    auto previous=std::exchange(dropSettle,nullptr);
    dropSettleKeys.clear();
    dropSettlePage.clear();
    desktopStamp.valid=false;
    if(restore)NativeDropFeedbackPaint(*this,L"drop-settle-restore");
    if(auto parent=previous.Parent())parent.Children().Remove(previous);
    return true;
}

inline bool Window::ReturnsToDropOrigin(JsonObject const &drag,std::span<const Place> slots) const
{
    auto board=app.model.Find(boardId);
    if(!board||Str(drag,L"board")!=boardId||!Str(drag,L"folder").empty()||slots.empty())return false;
    auto page=Str(drag,L"page");
    if(!page.empty()&&page!=board->pageId)return false;
    auto members=drag.GetNamedArray(L"keys",JsonArray{});
    if(members.Size()!=slots.size())return false;
    for(size_t i=0;i<slots.size();++i){
        auto found=board->positions.find(std::wstring(members.GetStringAt(static_cast<UINT>(i))));
        if(found==board->positions.end())return false;
        auto origin=found->second,next=slots[i];
        if(origin.x!=next.x||origin.y!=next.y||origin.w!=next.w||origin.h!=next.h)return false;
    }
    return true;
}

inline uint64_t Window::StartDropMotion(JsonObject const &drag,std::vector<Place> const &slots,float x,float y)
{
    namespace P=NativeDesktopPlacement;
    auto image=app.dragImage?app.dragImage->get():nullptr;
    if(!image||!image->Surface()||!pageLayer||!hwnd||!NativeMotion(app.model)||slots.empty()||slots.size()>32)return 0;
    auto board=app.model.Find(boardId);
    if(!board)return 0;
    auto members=drag.GetNamedArray(L"keys");
    if(members.Size()!=slots.size())return 0;
    struct Piece{std::wstring key;D2D1_RECT_F source,target;};
    std::vector<Piece> pieces;
    for(UINT i=0;i<members.Size();++i){
        auto key=std::wstring(members.GetAt(i).GetString());
        auto captured=image->Captured(key);
        if(!captured)return 0;
        pieces.push_back({std::move(key),captured->second,P::Cell(*board,slots[i])});
    }
    const auto scale=dpi/96;
    const bool handoff=image->AwaitingLanding();
    const float density=handoff?image->Density():scale;
    const float lift=handoff?image->LiftScale():1.f;
    const auto grab=image->Grab();
    const auto atlasOrigin=handoff?image->ClientOrigin(hwnd):(float2{x,y}-grab)*scale;
    const float atlasPad=image->Padding();
    const auto atlasSize=image->RasterSize();
    auto speed=dropPointer.Velocity(GetTickCount64());
    speed={std::clamp(speed.x*.18f,-900.f,900.f)*scale,std::clamp(speed.y*.18f,-900.f,900.f)*scale};
    auto &compositor=app.graphics.compositor;
    auto layer=compositor.CreateContainerVisual();
    layer.Size({width*scale,height*scale});
    auto brush=compositor.CreateSurfaceBrush(image->Surface());
    brush.Stretch(CompositionStretch::Fill);
    std::set<std::wstring> animated;
    for(auto const &[key,source,destination]:pieces){
        auto from=atlasOrigin+(grab+(float2{source.left,source.top}-grab)*lift)*density;
        auto to=float2{destination.left,destination.top}*scale;
        auto size=float2{source.right-source.left,source.bottom-source.top};
        auto targetSize=float2{destination.right-destination.left,destination.bottom-destination.top};
        if(size.x<=0||size.y<=0)continue;
        auto delta=to-from;
        if(!handoff&&std::hypot(delta.x,delta.y)<.75f&&size==targetSize)continue;
        auto crop=compositor.CreateContainerVisual();
        crop.Size(size*scale);
        // The single-item atlas includes the entire halo. Multi-file atlases
        // use the individual cells so a tile cannot carry a neighbor's icon.
        float bleed=(pieces.size()==1?atlasPad:0)*scale;
        crop.Clip(compositor.CreateInsetClip(-bleed,-bleed,-bleed,-bleed));
        auto tile=compositor.CreateSpriteVisual();
        tile.Size(atlasSize*scale);
        tile.Offset({-(source.left+atlasPad)*scale,-(source.top+atlasPad)*scale,0});
        tile.Brush(brush);
        crop.Children().InsertAtTop(tile);
        image->AddLandingGlass(crop,source,scale);
        image->AddLandingShadows(crop,source,scale,P::SettleMs);
        layer.Children().InsertAtTop(crop);
        NativeDropAnimation::Settle(compositor,crop,from,to,speed);
        float factor=lift*density/scale;
        crop.Scale({factor,factor,1});
        if(factor!=1||size!=targetSize)NativeInteractionMotion::Vector(compositor,crop,L"Scale",
            {targetSize.x/size.x,targetSize.y/size.y,1},P::SettleMs);
        animated.insert(key);
    }
    if(animated.empty())return 0;
    ClearDropMotion();
    dropSettle=std::move(layer);
    pageLayer.Children().InsertAtTop(dropSettle);
    dropSettleKeys=std::move(animated);
    dropSettlePage=board->pageId;
    dropSettleEnd=GetTickCount64()+P::SettleMs;
    dropSettleResolved=false;
    desktopStamp.valid=false;
    if(!SetTimer(hwnd,P::SettleTimer,P::SettleMs+16,nullptr)){ClearDropMotion();return 0;}
    if(handoff)image->RetireAfterHandoff();
    return ++dropSettleSerial;
}

inline void Window::FinishDropMotion(uint64_t serial,bool accepted)
{
    if(!dropSettle||serial!=dropSettleSerial)return;
    dropSettleResolved=true;
    if(!accepted||GetTickCount64()>=dropSettleEnd){
        dropSettleEnd=GetTickCount64();
        TickDropMotion();
    }
}

inline void Window::TickDropMotion()
{
    namespace P=NativeDesktopPlacement;
    KillTimer(hwnd,P::SettleTimer);
    if(!dropSettle)return;
    auto now=GetTickCount64();
    auto deadline=dropSettleEnd+(dropSettleResolved?0:1000);
    if(now<deadline&&SetTimer(hwnd,P::SettleTimer,static_cast<UINT>(deadline-now),nullptr))return;
    if(NativeRenderScope::busy&&SetTimer(hwnd,P::SettleTimer,16,nullptr))return;
    ClearDropMotion(true);
}
