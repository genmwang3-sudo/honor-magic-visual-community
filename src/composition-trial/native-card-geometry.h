#pragma once
// Shared card/folder geometry. Grid data stays unchanged; visual insets and
// the reserved caption lane are converted through the actual grid scale.
namespace NativeCardGeometry {
inline constexpr float Cell=165.5f,WidthRatio=.85f,Corner=24.f;
inline constexpr float CaptionLine=15.f,CaptionGap=2.f;
// A wide card spans the same outer edges as adjacent two-column cards. A
// percentage of the whole card added a second, larger margin to wide cards.
inline float ReferenceWidth(float columns){return columns*Cell-2*Cell*(1-WidthRatio);}
inline float2 Content(Tile const &tile){return {static_cast<float>(Num(tile.card,L"columns",2))*96-8,static_cast<float>(Num(tile.card,L"rows",2))*96-8};}
inline float2 RenderContent(Tile const &tile,D2D1_RECT_F bounds){
    auto size=Content(tile);float width=std::max(1.f,bounds.right-bounds.left),height=std::max(1.f,bounds.bottom-bounds.top);
    if(Num(tile.card,L"rows",2)==1)size.y=height*size.x/width;
    else{float scale=std::min(width/size.x,height/size.y);size={width/scale,height/scale};}
    return size; // Extra space belongs to layout; never stretch glyphs or icons.
}
// Reserve the same external-caption lane for every card/folder. The panel and
// lane form one centred group with a per-cell inset. A percentage of the
// whole height would move the top edge whenever a taller footprint is chosen.
inline D2D1_RECT_F FromGrid(D2D1_RECT_F grid,float gridUnit,float minimumMargin=0){
    float width=grid.right-grid.left,height=grid.bottom-grid.top,dx=std::min(96.f*gridUnit*(1-WidthRatio),width*.25f);
    float margin=std::min(std::max(9.f*gridUnit,minimumMargin),height*.25f),caption=std::min((CaptionLine+CaptionGap)*gridUnit,height*.5f);
    float body=std::max(1.f,height-caption-2*margin),top=grid.top+(height-body-caption)/2;
    return {grid.left+dx,top,grid.right-dx,top+body};
}
inline D2D1_RECT_F FromAllocated(D2D1_RECT_F rect,float columns,float rows){float unit=(rect.right-rect.left)/(columns*96-8),vertical=(rect.bottom-rect.top)/(rows*96-8);rect.right+=8*unit;rect.bottom+=8*vertical;return FromGrid(rect,unit,8*vertical);}
inline D2D1_RECT_F FromAllocated(Tile const &tile,D2D1_RECT_F rect){return FromAllocated(rect,static_cast<float>(Num(tile.card,L"columns",2)),static_cast<float>(Num(tile.card,L"rows",2)));}
inline float Radius(float width,float columns){return Corner*width/ReferenceWidth(columns);}
inline float ContentRadius(float width){return Radius(width,(width+8)/96);}
inline float2 Point(Tile const &tile,D2D1_RECT_F rect,float x,float y){auto size=RenderContent(tile,rect);return {(x-rect.left)*size.x/std::max(1.f,rect.right-rect.left),(y-rect.top)*size.y/std::max(1.f,rect.bottom-rect.top)};}
inline bool Transparent(Tile const &tile){return Str(tile.card,L"type")==L"system.clock";}
}
