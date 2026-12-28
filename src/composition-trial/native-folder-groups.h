#pragma once
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

struct NativeFolderGroup {
    std::wstring key,label;
    int start=0,count=0;
};
// One cached DIP layout is shared by paint, hit testing, icon demand, focus,
// morph and drag. It contains no surfaces, timers, file queries or animation.
struct NativeFolderGroupLayout {
    struct Header {NativeFolderGroup group;D2D1_RECT_F rect{};};
    static constexpr float HeaderHeight=32,Gap=16,ScrollStep=32;
    std::vector<D2D1_RECT_F> cells;
    std::vector<Header> headers;
    D2D1_RECT_F viewport{};
    float total=0;
    bool active=false;
    void Clear(){*this=NativeFolderGroupLayout{};}
    static bool Valid(std::vector<NativeFolderGroup> const &groups,int count){
        if(groups.empty()||count<1||count>2000||groups.size()>static_cast<size_t>(count))return false;
        int next=0;for(auto const &g:groups){if(g.key.empty()||g.key.size()>180||g.label.size()>160||g.start!=next||g.count<=0||g.count>count-next)return false;next+=g.count;}return next==count;
    }
    void Build(D2D1_RECT_F content,int columns,int count,std::vector<NativeFolderGroup> const &groups){
        Clear();if(columns<1||columns>128||!Valid(groups,count))return;
        float cell=(content.right-content.left-(columns-1)*15)/columns;if(!std::isfinite(cell)||cell<=0)return;
        viewport=content;cells.resize(count);float y=content.top,step=cell+15;
        for(auto const &g:groups){
            headers.push_back({g,{content.left,y,content.right,y+HeaderHeight}});y+=HeaderHeight;
            for(int n=0;n<g.count;++n){float x=content.left+(n%columns)*step,top=y+(n/columns)*step;cells[g.start+n]={x,top,x+cell,top+cell};}
            y+=((g.count+columns-1)/columns)*step-15+Gap;
        }
        total=y-content.top-Gap;active=true;
    }
    float Overflow()const{return std::max(0.f,total-(viewport.bottom-viewport.top));}
    int MaxScroll()const{return static_cast<int>(std::ceil(Overflow()/ScrollStep));}
    float Offset(int scroll)const{return std::clamp(scroll*ScrollStep,0.f,Overflow());}
    D2D1_RECT_F Bounds(int index,int scroll)const{if(index<0||index>=static_cast<int>(cells.size()))return {};auto r=cells[index];float offset=Offset(scroll);r.top-=offset;r.bottom-=offset;return r;}
    std::pair<int,int> Visible(int scroll)const{
        float offset=Offset(scroll),top=viewport.top+offset,bottom=viewport.bottom+offset;
        auto first=std::upper_bound(cells.begin(),cells.end(),top,[](float edge,auto const &r){return edge<r.bottom;});
        auto last=std::lower_bound(first,cells.end(),bottom,[](auto const &r,float edge){return r.top<edge;});
        return {static_cast<int>(first-cells.begin()),static_cast<int>(last-cells.begin())};
    }
    int Hit(float x,float y,int scroll)const{
        if(x<viewport.left||x>=viewport.right||y<viewport.top||y>=viewport.bottom)return -1;
        auto [first,last]=Visible(scroll);for(int at=first;at<last;++at){auto r=Bounds(at,scroll);if(x>=r.left&&x<r.right&&y>=r.top&&y<r.bottom)return at;}return -1;
    }
    int Reveal(int index,int scroll)const{
        if(index<0||index>=static_cast<int>(cells.size()))return scroll;auto r=Bounds(index,scroll);float target=Offset(scroll);
        if(r.top<viewport.top)target+=r.top-viewport.top;else if(r.bottom>viewport.bottom)target+=r.bottom-viewport.bottom;
        return std::clamp(static_cast<int>(r.top<viewport.top?std::floor(target/ScrollStep):std::ceil(target/ScrollStep)),0,MaxScroll());
    }
};
