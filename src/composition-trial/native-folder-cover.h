#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>
#include <utility>
#include <span>

namespace NativeFolderCover
{
inline constexpr std::wstring_view Hero=L"hero", Dense=L"grid-3x3", AppDrawer=L"app-drawer";
// One drawer lane spans two cells; the existing desktop contract allows 128.
inline constexpr int MaximumLanes=64;
using ScrollOffsets=std::array<float,MaximumLanes>;

inline std::pair<int,int> Grid(int columns,int rows,std::wstring_view layout)
{
    // A one-cell strip has no primary block. All modes share the same overflow slot.
    if(columns==1||rows==1||layout==Dense||layout==Hero)return {2*columns-1,2*rows-1};
    return {columns,rows};
}

template <class Rect> struct Layout
{
    Rect bounds{},caption{};
    int columns=2,rows=2;
    float tile=0,padding=0,paddingY=0,pitchX=0,pitchY=0,scale=1;
    float startX=0,startY=0,labelHeight=0,radius=10;
    bool names=false,hero=false,drawer=false;
    int lanes=1,drawerCount=0,drawerVisibleRows=0;
    ScrollOffsets scroll{};
    struct Scrollbar { Rect track{},thumb{}; int maximum=0; };

    Layout(Rect rect,int cols,int lines,bool showNames=false,bool titleBelow=false,std::wstring_view style={},float unit=1.f)
        : bounds(rect),scale(unit),names(showNames)
    {
        auto dimensions=Grid(cols,lines,style);
        columns=dimensions.first;rows=dimensions.second;
        bool strip=cols==1||lines==1;
        bool large=style!=Dense&&style!=Hero;
        hero=style==Hero&&!strip;
        float width=rect.right-rect.left,height=rect.bottom-rect.top;
        float margin=(large&&!strip?16.f:14.f)*unit,gap=(large&&!strip?14.f:8.f)*unit;
        float title=titleBelow?0.f:24.f*unit;
        labelHeight=names?16.f*unit:0.f;
        float interiorW=std::max(1.f,width-2*margin),interiorH=std::max(1.f,height-title-2*margin);
        float limit=(large?(strip?54.f:74.f):50.f)*unit;
        tile=std::max(1.f,std::min({limit,(interiorW-(columns-1)*gap)/columns,
            (interiorH-(rows-1)*gap)/rows-labelHeight}));
        pitchX=large&&!strip&&columns>1?(interiorW-tile)/(columns-1):tile+gap;
        pitchY=large&&!strip&&rows>1?(interiorH-tile-labelHeight)/(rows-1):tile+labelHeight+gap;
        startX=rect.left+(width-tile-(columns-1)*pitchX)/2;
        startY=rect.top+(height-title-tile-labelHeight-(rows-1)*pitchY)/2;
        caption={rect.left+margin,rect.bottom-title,rect.right-margin,rect.bottom-margin*.3f};
    }
    int Capacity() const { return columns*rows-(hero?3:0); }
    int MainCount(int count) const
    {
        if(drawer)return std::max(0,count);
        return count>Capacity()?Capacity()-1:std::clamp(count,0,Capacity());
    }
    int PreviewCount(int count) const
    {
        return !drawer&&count>Capacity()?std::min(4,count-MainCount(count)):0;
    }
    int VisibleCount(int count) const { return MainCount(count)+PreviewCount(count); }
    bool ExpandSlot(int count) const { return count!=Capacity(); }

    static constexpr float DrawerWidth=272,DrawerPitch=61,DrawerRow=59,DrawerTile=52;
    float DrawerFont() const {return std::min(std::max(11.f,17.f*scale),38.f*scale);}
    void Drawer(std::span<float const> offsets,int count,int footprintColumns,int footprintRows)
    {
        drawer=true;columns=1;lanes=std::clamp(footprintColumns/2,1,MaximumLanes);drawerCount=count;
        scroll.fill(0);
        drawerVisibleRows=footprintRows*2;rows=drawerVisibleRows;
        float laneWidth=(bounds.right-bounds.left)/lanes,height=bounds.bottom-bounds.top;
        paddingY=std::min(height*.16f,std::max(7.f,radius*.4f+1.5f));
        float usable=height-2*paddingY;
        scale=std::max(.01f,std::min(laneWidth/DrawerWidth,usable/((drawerVisibleRows-1)*DrawerPitch+DrawerRow)));
        tile=DrawerTile*scale;padding=12*scale;
        pitchY=(usable-DrawerRow*scale)/(drawerVisibleRows-1);
        for(int lane=0;lane<lanes;lane++)
            scroll[lane]=std::clamp(lane<static_cast<int>(offsets.size())?offsets[lane]:0.f,0.f,static_cast<float>(ScrollMax(count,lane)));
    }
    int LaneStart(int lane,int count)const{return (count/lanes)*lane+std::min(lane,count%lanes);}
    int Lane(int index)const{
        int lane=0;while(lane+1<lanes&&index>=LaneStart(lane+1,drawerCount))++lane;
        return lane;
    }
    int LaneAt(float x)const{return std::clamp(static_cast<int>((x-bounds.left)/std::max(1.f,(bounds.right-bounds.left)/lanes)),0,lanes-1);}
    int ScrollMax(int count,int lane=0)const
    {
        if(!drawer)return 0;
        return std::max(0,LaneStart(lane+1,count)-LaneStart(lane,count)-drawerVisibleRows);
    }
    float LaneEdge(int lane)const{return bounds.left+(bounds.right-bounds.left)/lanes*(lane+1);}
    Rect Viewport(int lane=0)const
    {
        float rightInset=ScrollMax(drawerCount,lane)>0?std::max(padding,12.f):padding;
        return {lane==0?bounds.left+padding:LaneEdge(lane-1)+padding,bounds.top+paddingY,
            LaneEdge(lane)-rightInset,bounds.bottom-paddingY};
    }
    Rect OpenButton()const
    {
        float inset=std::max(7.f,radius*.4f+1.5f);
        float right=bounds.right-inset,bottom=std::min(bounds.bottom-inset,Viewport(lanes-1).bottom);
        float side=std::max(1.f,std::min(std::clamp(47*scale,22.f,42.f),DrawerRow*scale));
        return {right-side,bottom-side,right,bottom};
    }
    Scrollbar Slider(int lane)const
    {
        int maximum=ScrollMax(drawerCount,lane);
        if(!maximum)return {};
        auto clip=Viewport(lane);
        float right=LaneEdge(lane)-std::max(3.f,3*scale),left=clip.right;
        float top=clip.top;
        float bottom=lane==lanes-1?std::min(clip.bottom,OpenButton().top-3*scale):clip.bottom;
        float height=bottom-top;
        if(height<=5)return {};
        float minThumb=std::min(15.f,height*.70f);
        float length=std::max(minThumb,height*drawerVisibleRows/(drawerVisibleRows+maximum));
        float thumbTop=top+(height-length)*scroll[lane]/maximum;
        return {{left,top,right,bottom},{left,thumbTop,right,thumbTop+length},maximum};
    }
    std::pair<int,int> VisibleRange(int count,int lane=0)const
    {
        if(!drawer)return {0,VisibleCount(count)};
        int start=LaneStart(lane,count),end=LaneStart(lane+1,count);
        int first=std::min(start+static_cast<int>(scroll[lane]),end);
        int last=start+static_cast<int>(std::ceil(scroll[lane]))+drawerVisibleRows;
        return {first,std::min(last,end)};
    }
    bool Visible(int index,int count)const
    {
        auto [first,last]=VisibleRange(count,Lane(index));
        return index>=first&&index<last;
    }
    Rect Row(int index)const
    {
        int lane=Lane(index);
        float slot=index-LaneStart(lane,drawerCount)-scroll[lane];
        auto clip=Viewport(lane);
        float y=clip.top+slot*pitchY;
        float right=lane==lanes-1&&y+DrawerRow*scale>OpenButton().top?
            std::min(clip.right,OpenButton().left-5*scale):clip.right;
        return {clip.left,y,right,y+DrawerRow*scale};
    }
    Rect Cell(int index) const
    {
        if(drawer){
            auto r=Row(index);
            float x=r.left+10*scale,y=(r.top+r.bottom-tile)/2;
            return {x,y,x+tile,y+tile};
        }
        if(hero&&index==0){
            float side=pitchX+tile;
            return {startX,startY,startX+side,startY+side};
        }
        if(hero){
            ++index;
            if(index>=columns)index+=2;
        }
        float x=startX+(index%columns)*pitchX,y=startY+(index/columns)*pitchY;
        return {x,y,x+tile,y+tile};
    }
    Rect Corner() const { return Cell(Capacity()-1); }
    Rect Name(int index) const
    {
        auto icon=Cell(index);
        if(drawer){
            auto row=Row(index);
            return {icon.right+10*scale,row.top,std::max(icon.right+10*scale,row.right-5*scale),row.bottom};
        }
        float mid=(icon.left+icon.right)/2,half=columns>1?(pitchX-2*scale)/2:(bounds.right-bounds.left)/2;
        return {std::max(bounds.left,mid-half),icon.bottom, std::min(bounds.right,mid+half),icon.bottom+labelHeight};
    }
    Rect Mini(int index) const
    {
        auto corner=Corner();
        float gap=std::min(tile*.35f,std::max(2*scale,tile*.09f)),side=(tile-gap)/2;
        float x=corner.left+(index%2)*(side+gap),y=corner.top+(index/2)*(side+gap);
        return {x,y,x+side,y+side};
    }
    Rect Item(int index,int count)const
    {
        return drawer||index<MainCount(count)?Cell(index):Mini(index-MainCount(count));
    }
    int HitMain(float x,float y,int count) const
    {
        if(drawer){
            for(int lane=0;lane<lanes;lane++){
                auto clip=Viewport(lane);
                if(x<clip.left||x>=clip.right||y<clip.top||y>=clip.bottom)continue;
                int index=LaneStart(lane,count)+static_cast<int>(scroll[lane]+(y-clip.top)/pitchY);
                if(index<VisibleRange(count,lane).second){
                    auto row=Row(index);
                    if(x<row.right&&y>=row.top&&y<row.bottom)return index;
                }
            }
            return -1;
        }
        for(int i=0;i<MainCount(count);i++){
            auto r=Cell(i);
            if(names){
                auto label=Name(i);
                r.left=std::min(r.left,label.left);r.right=std::max(r.right,label.right);r.bottom=label.bottom;
            }
            if(x>=r.left&&x<r.right&&y>=r.top&&y<r.bottom)return i;
        }
        return -1;
    }
    Rect Caption() const { return caption; }
};
} // namespace NativeFolderCover
