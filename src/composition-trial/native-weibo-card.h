#pragma once
#include "native-weibo-layout.h"
namespace NativeWeiboCard {
inline float ReferenceWidth(float w){return NativeCardGeometry::ReferenceWidth((w+8)/96);}
inline int Hit(float x,float y,float w,float h,int entries=INT_MAX,bool singleColumn=false){
    float f=ReferenceWidth(w)/w;
    return Layout(w*f,h*f,singleColumn).Target(x*f,y*f,entries);
}
inline std::wstring Status(NativePaint &p,JsonObject const &data,Rect lane){
    using namespace NativeCardLayout;
    if(!Present(lane))return {};
    auto stamp=Str(data,L"updatedAt");
    auto fits=[&](std::wstring const &value){return NativeCardRunWidth(p,value,Height(lane),10.5f)<=Width(lane);};
    if(Bool(data,L"loading"))return fits(L"正在刷新")?L"正在刷新":fits(L"刷新中")?L"刷新中":L"";
    if(Bool(data,L"stale")){
        auto full=L"更新失败 · "+stamp;
        if(!stamp.empty()&&fits(full))return full;
        return fits(L"更新失败")?L"更新失败":L"";
    }
    if(stamp.empty())return fits(L"实时快照")?L"实时快照":L"";
    auto full=stamp+L" 更新";
    if(fits(full))return full;
    return fits(stamp)?stamp:L"";
}
inline void Paint(Window &window,NativePaint &p,Tile const &tile,float w,float h){
    float f=ReferenceWidth(w)/w,rw=w*f,rh=h*f;D2D1_MATRIX_3X2_F old;p.c->GetTransform(&old);p.c->SetTransform(D2D1::Matrix3x2F::Scale(1/f,1/f)*old);
    auto data=window.app.model.weiboData;D2D1_COLOR_F ink=p.theme.Ink(),muted=D2D1::ColorF(p.theme.dark?0x9aa2ae:0x8b9099),line=D2D1::ColorF(p.theme.dark?0xffffff:0x1e283c,.055f);
    auto plan=Layout(rw,rh,Num(tile.card,L"columns")==1);
    using NativeCardLayout::Present;
    if(!Present(plan.heading)){p.c->SetTransform(old);return;}
    auto lane=plan.heading;
    auto center=[](Rect r){return D2D1_POINT_2F{(r.left+r.right)/2,(r.top+r.bottom)/2};};
    float headHeight=NativeCardLayout::Height(lane);
    float label=NativeCardRunWidth(p,L"热搜",headHeight,15,600);
    if(NativeCardLayout::Width(lane)>=label+28){
        float cy=center(lane).y;
        p.Icon(L"flame",{lane.left,cy-9,lane.left+18,cy+9},D2D1::ColorF(p.theme.dark?0xff6b5c:0xf0483a));lane.left+=25;
    }
    auto title=lane;title.right=std::min(lane.right,lane.left+label);
    auto text=p.CardTextLayout(L"热搜",title,15,600,DWRITE_TEXT_ALIGNMENT_LEADING,0,false,0,false,true);
    if(text)p.c->DrawTextLayout(p.CardTextOrigin(text.get(),title),text.get(),p.Color(ink),D2D1_DRAW_TEXT_OPTIONS_CLIP);
    Rect statusLane{title.right+8,lane.top,lane.right,lane.bottom};
    auto status=Status(p,data,statusLane);
    if(!status.empty())NativeCardText(p,status,statusLane,10.5f,400,DWRITE_TEXT_ALIGNMENT_LEADING,&muted);
    auto button=center(plan.refresh);p.Icon(L"refresh",{button.x-9,button.y-9,button.x+9,button.y+9},muted);
    auto focused=window.weiboFocus.find(tile.key);auto focus=window.focusKey!=tile.key||focused==window.weiboFocus.end()?L"":focused->second;
    auto outline=[&](Rect r){NativeCornerGeometry::StrokeRounded(p.c,D2D1::RoundedRect(r,5,5),p.Color(p.theme.Accent()),1);};
    if(focus==L":refresh")outline(plan.refresh);
    auto rows=data?data.GetNamedArray(L"entries",JsonArray{}):JsonArray{};
    int shown=std::min(plan.capacity,static_cast<int>(rows.Size()));
    if(plan.overview){
        auto summary=rows.Size()?std::to_wstring(rows.Size())+L" 条热搜":std::wstring(window.materialPreview?L"热搜榜":Bool(data,L"error")?L"暂不可用":L"暂无热搜");
        NativeCardSummary(p,summary,plan.body,ink,17);
    }
    if(!shown&&plan.capacity)NativeCardText(p,window.materialPreview?L"添加到桌面后显示实时热搜":data&&Bool(data,L"error")?L"热搜暂不可用，点击刷新重试":L"正在获取微博热搜…",plan.body,13,400,DWRITE_TEXT_ALIGNMENT_CENTER,&muted);
    for(int i=0;i<shown;i++){
        auto row=rows.GetAt(i).GetObject();auto bounds=plan.Row(i);
        auto badge=Str(row,L"badge");bool hot=Num(row,L"rank")<=3;
        auto rank=CardNumber(Num(row,L"rank",i+1));
        double heat=Num(row,L"heat");auto heatText=heat>=1e8?CardNumber(heat/1e8,1)+L"亿":heat>=1e4?CardNumber(heat/1e4,1)+L"万":CardNumber(heat);
        auto lanes=Split(bounds,std::max(18.f,NativeCardRunWidth(p,rank,plan.height,13,hot?600:400,1)),
            std::max(48.f,NativeCardRunWidth(p,heatText,plan.height,11.5f,400,1)),!badge.empty());
        // On narrow lanes keep the topic legible before allocating a heat counter.
        auto word=Str(row,L"word");
        if(Present(lanes.heat)&&(plan.columns==2||NativeCardLayout::Width(bounds)<300)&&
           NativeCardRunWidth(p,word,plan.height,13)>NativeCardLayout::Width(lanes.word)){
            lanes.word.right=lanes.heat.right;
            lanes.heat={};
        }
        auto color=D2D1::ColorF(hot?(p.theme.dark?0xff6b5c:0xf0483a):(p.theme.dark?0x8b929e:0x9aa0aa));
        if(Present(lanes.rank))NativeCardText(p,rank,lanes.rank,13,hot?600:400,DWRITE_TEXT_ALIGNMENT_CENTER,&color,1);
        if(Present(lanes.heat))NativeCardText(p,heatText,lanes.heat,11.5f,400,DWRITE_TEXT_ALIGNMENT_TRAILING,&muted,1);
        NativeCardText(p,word,lanes.word,13,400);
        if(Present(lanes.badge)){
            p.Fill(lanes.badge,D2D1::ColorF(badge.find(L"新")!=badge.npos?0xff3852:badge.find(L"沸")!=badge.npos?0xf86400:0xff9406),4);
            auto white=D2D1::ColorF(0xffffff);NativeCardText(p,badge.substr(0,1),lanes.badge,10.5f,500,DWRITE_TEXT_ALIGNMENT_CENTER,&white);
        }
        p.Line(bounds.left,bounds.bottom,bounds.right,bounds.bottom,line,.7f);
        if(focus==Str(row,L"id"))outline(bounds);
    }
    bool compact=plan.more.top==plan.refresh.top;
    if(!compact)p.Line(plan.more.left,plan.more.top,plan.more.right,plan.more.top,line);
    auto link=D2D1::ColorF(p.theme.dark?0x6fa8ff:0x2b74e8);
    NativeCardText(p,compact?L"更多 ›":L"查看更多 ›",plan.more,11.5f,500,DWRITE_TEXT_ALIGNMENT_CENTER,&link);
    if(focus==L":more")outline(plan.more);
    p.c->SetTransform(old);
}
}
inline bool Window::WeiboKey(UINT key){
    if(GetKeyState(VK_CONTROL)&0x8000)return false;auto tile=Find(focusKey);if(!tile||!tile->card||Str(tile->card,L"type")!=L"system.weibo")return false;
    if(key==VK_F5){CardAction(tile->key,L"weibo-refresh");return true;}
    auto rows=app.model.weiboData?app.model.weiboData.GetNamedArray(L"entries",JsonArray{}):JsonArray{};auto size=NativeCardGeometry::RenderContent(*tile,CardBounds(tile->key));float factor=NativeWeiboCard::ReferenceWidth(size.x)/size.x;
    auto plan=NativeWeiboCard::Layout(size.x*factor,size.y*factor,Num(tile->card,L"columns")==1);
    if(!NativeCardLayout::Present(plan.heading))return false;
    int count=std::min(static_cast<int>(rows.Size()),plan.capacity);
    std::vector<std::wstring> controls{L":refresh"};for(int i=0;i<count;i++)controls.push_back(Str(rows.GetAt(i).GetObject(),L"id"));controls.push_back(L":more");auto &focus=weiboFocus[tile->key];auto at=std::find(controls.begin(),controls.end(),focus);int index=at==controls.end()?0:static_cast<int>(at-controls.begin());
    if(key==VK_TAB||key==VK_DOWN||key==VK_UP||key==VK_HOME||key==VK_END){int delta=key==VK_UP||key==VK_TAB&&(GetKeyState(VK_SHIFT)&0x8000)?-1:1;index=key==VK_HOME?0:key==VK_END?static_cast<int>(controls.size())-1:(index+delta+static_cast<int>(controls.size()))%static_cast<int>(controls.size());focus=controls[index];DrawCards(true,L"system.weibo");return true;}
    if(key==VK_RETURN||key==VK_SPACE){if(at==controls.end()&&!focus.empty()){focus=L":refresh";DrawCards(true,L"system.weibo");return true;}if(index==0)CardAction(tile->key,L"weibo-refresh");else if(index==count+1)CardAction(tile->key,L"weibo-more");else CardAction(tile->key,L"weibo-open",index-1);return true;}return false;
}
