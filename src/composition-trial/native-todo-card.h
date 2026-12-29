#pragma once
#include "native-responsive-card.h"
#include "native-card-text.h"
// One shared data projection; selection/scroll are view state, never copied tasks.
#include "native-todo-projection.h"
inline std::vector<NativeTodoItem> NativeTodoItems(JsonObject const &settings){
    std::vector<NativeTodoItem> result;std::set<std::wstring> ids;auto values=settings.GetNamedArray(L"items",JsonArray{});int index=0;
    for(auto const &value:values){if(index>=512)break;int at=index++;if(value.ValueType()!=JsonValueType::Object)continue;auto row=value.GetObject();auto id=Str(row,L"id");if(id.empty()||id.size()>64||!ids.insert(id).second)continue;result.push_back({at,std::move(id),Str(row,L"text"),Num(row,L"order",at+1),Bool(row,L"done"),Str(row,L"date"),Str(row,L"priority")});}
    std::stable_sort(result.begin(),result.end(),[](auto const&a,auto const&b){return a.order<b.order;});return result;
}
inline JsonObject NativeTodoData(Window const &window,Tile const &tile){return window.app.model.todoData?window.app.model.todoData:tile.card.GetNamedObject(L"settings",JsonObject{});}
inline std::wstring NativeTodoToday(){SYSTEMTIME now{};GetLocalTime(&now);wchar_t date[16]{};swprintf_s(date,L"%04d-%02d-%02d",now.wYear,now.wMonth,now.wDay);return date;}
inline std::vector<NativeTodoItem> NativeTodoVisible(JsonObject const &settings,std::wstring const &date=L""){
    auto values=NativeTodoItems(settings);NativeTodoFilter(values,date);return values;
}
inline D2D1_RECT_F NativeTodoBody(float width,float height){return NativeResponsive::List(width,height).body;}
struct NativeTodoRowLayout{D2D1_RECT_F text{},tag{},done{};};
inline NativeTodoRowLayout NativeTodoRowBounds(D2D1_RECT_F row){
    using namespace NativeCardLayout;NativeTodoRowLayout r;
    r.done=Clamp({row.right-32,row.top,row.right,row.bottom},row);
    if(Width(row)<150){
        r.text=Clamp({row.left+6,row.top,r.done.left,row.bottom-2},row);
        return r;
    }
    r.tag=Clamp({r.done.left-33,row.top+4,r.done.left-1,row.bottom-6},row);
    r.text=Clamp({row.left+9,row.top,std::max(row.left+9,r.tag.left-26),row.bottom-2},row);return r;
}
// Only the responsive to-do card can rebalance its prose and date lanes.
inline NativeTodoRowLayout NativeTodoDatedRow(NativePaint &p,D2D1_RECT_F row,std::wstring const &tag){
    using namespace NativeCardLayout;
    auto lanes=NativeTodoRowBounds(row);
    float end=lanes.done.left-1;
    float available=end-row.left-9-8-46; // inset, separation and readable task fragment
    if(!tag.empty()&&available>=32){
        float need=std::max(32.f,NativeCardRunWidth(p,tag,Height(row)-10,NativeCardType::Caption)+6);
        if(need<=available){
            lanes.tag={end-need,row.top+4,end,row.bottom-6};
            lanes.text={row.left+9,row.top,lanes.tag.left-8,row.bottom-2};
            return lanes;
        }
    }
    lanes.tag={};lanes.text.right=lanes.done.left;
    return lanes;
}
inline float NativeTodoScrollMax(JsonObject const &settings,D2D1_RECT_F body,float step,std::wstring const &date=L""){if(!NativeCardLayout::Present(body))return 0;return NativeTodoScrollExtent(NativeTodoVisible(settings,date).size(),body,step);}
inline void PaintNativeTodoRows(NativePaint &p,std::vector<NativeTodoItem> const &values,D2D1_RECT_F body,float step,float offset,std::wstring const &date=L"",bool responsive=false){
    float maximum=NativeTodoScrollExtent(values.size(),body,step);offset=std::clamp(offset,0.f,maximum);
    bool fade=maximum-offset>2&&NativeCardLayout::Height(body)>40;com_ptr<ID2D1LinearGradientBrush> opacity;
    p.c->PushAxisAlignedClip(body,D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    if(fade){D2D1_GRADIENT_STOP stops[]{{0,D2D1::ColorF(0xffffff,1)},{1,D2D1::ColorF(0xffffff,0)}};com_ptr<ID2D1GradientStopCollection> collection;check_hresult(p.c->CreateGradientStopCollection(stops,2,collection.put()));check_hresult(p.c->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({0,body.bottom-24},{0,body.bottom}),collection.get(),opacity.put()));p.c->PushLayer(D2D1::LayerParameters(body,nullptr,D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,D2D1::Matrix3x2F::Identity(),1,opacity.get()),nullptr);}
    for(size_t i=0;i<values.size();i++){float y=body.top+i*step-offset;if(y+step<body.top||y>body.bottom)continue;auto const &item=values[i];
        auto color=D2D1::ColorF(item.priority==L"urgent"?(p.theme.dark?0xe05c55:0xc0453c):item.priority==L"relaxed"?(p.theme.dark?0x5c8be0:0x3a6bbf):(p.theme.dark?0x57b97a:0x3f8f5e));
        p.Fill({body.left,y,body.right,y+step-2},date.empty()?D2D1::ColorF(0xffffff,p.theme.dark?.035f:.42f):D2D1::ColorF(p.theme.dark?0xffffff:0x1b1b1b,.035f),7);p.Fill({body.left,y+6,body.left+3,y+step-8},color,2);
        D2D1_RECT_F row{body.left,y,body.right,y+step};
        std::wstring tag=item.date.empty()?L"每天":item.date.size()==10?item.date.substr(5,2)+L"/"+item.date.substr(8,2):L"";
        auto lanes=responsive?NativeTodoDatedRow(p,row,tag):NativeTodoRowBounds(row);
        NativeCardText(p,item.text,lanes.text,NativeCardType::Body);
        if(NativeCardLayout::Present(lanes.tag)){
            auto tagInk=date.empty()?p.theme.MaterialMuted():D2D1::ColorF(p.theme.dark?0xe8913c:0xd4691f);
            p.Fill({lanes.tag.left,y+7,lanes.tag.right,y+step-9},D2D1::ColorF(p.theme.dark?0xffffff:0x786455,.1f),5);
            NativeCardText(p,tag,lanes.tag,NativeCardType::Caption,400,DWRITE_TEXT_ALIGNMENT_CENTER,&tagInk);
        }
        p.c->DrawEllipse({{body.right-18,y+(step-2)/2},8.5f,8.5f},p.Color(D2D1::ColorF(p.theme.dark?0xffffff:0x1c1d21,p.theme.dark?.5f:.42f)),1);
    }
    if(fade)p.c->PopLayer();p.c->PopAxisAlignedClip();
}
inline std::pair<std::wstring,int> NativeTodoRowHit(JsonObject const &settings,float x,float y,D2D1_RECT_F body,float step,float offset,std::wstring const &date=L""){
    if(!NativeCardLayout::Present(body)||!Inside(body,x,y))return {L"todo-edit",-1};auto values=NativeTodoVisible(settings,date);offset=std::clamp(offset,0.f,NativeTodoScrollExtent(values.size(),body,step));int at=static_cast<int>((y-body.top+offset)/step);
    if(at<0||at>=static_cast<int>(values.size()))return {L"todo-edit",-1};return {x>=body.right-32?L"todo-toggle":L"todo-edit",values[at].index};
}
inline std::pair<std::wstring,int> NativeTodoHit(JsonObject const &settings,float x,float y,float width=376,float height=184,float offset=0,bool singleColumn=false){
    if(x<0||y<0||x>width||y>height)return {};
    auto plan=NativeResponsive::Todo(width,height,singleColumn);
    if(Inside(plan.action,x,y))return {L"todo-add",-1};
    if(plan.overview)return {};
    if(!Str(settings,L"error").empty())return {L"todo-edit",-1};
    return NativeTodoRowHit(settings,x,y,NativeTodoBody(width,height),32,offset);
}
inline void PaintNativeTodo(NativePaint &p,JsonObject const &settings,float width,float height,float offset=0,bool singleColumn=false){
    auto values=NativeTodoVisible(settings);auto orange=D2D1::ColorF(p.theme.dark?0xe8913c:0xd4691f);auto ink=p.theme.Ink(),muted=p.theme.MaterialMuted();
    auto plan=NativeResponsive::Todo(width,height,singleColumn);
    auto count=std::to_wstring(values.size());
    if(plan.overview){
        auto error=Str(settings,L"error");
        NativeCardSummary(p,L"待办",plan.title,orange);
        NativeCardSummary(p,error.empty()?L"剩余 "+count:std::wstring(L"读取失败"),plan.body,ink,18);
    }else{
        float line=NativeCardLayout::Height(plan.title);
        auto head=NativeResponsive::FitHeading(plan.title,NativeCardRunWidth(p,L"待办",line,NativeCardType::Body,600),
            NativeCardRunWidth(p,count,line,30,800));
        if(NativeCardLayout::Present(head.count))NativeCardText(p,count,head.count,30,800,DWRITE_TEXT_ALIGNMENT_LEADING,values.empty()?&muted:&ink);
        auto label=p.CardTextLayout(L"待办",head.title,NativeCardType::Body,600,DWRITE_TEXT_ALIGNMENT_LEADING,0,false,0,false,true);
        if(label)p.c->DrawTextLayout(p.CardTextOrigin(label.get(),head.title),label.get(),p.Color(orange),D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
    float cx=(plan.action.left+plan.action.right)/2,cy=(plan.action.top+plan.action.bottom)/2;
    if(NativeCardLayout::Height(plan.action)>=30){
        p.c->FillEllipse({{cx,cy},15,15},p.Color(orange));
        p.Icon(L"add",{cx-8,cy-8,cx+8,cy+8},D2D1::ColorF(p.theme.dark?0x26201b:0xffffff));
    }
    if(plan.overview||!NativeCardLayout::Present(plan.body))return;
    auto error=Str(settings,L"error");
    if(!error.empty()||values.empty()){
        auto empty=NativeCardLayout::Width(plan.body)<148?L"暂无待办":L"还没有待办，点击添加";
        NativeCardText(p,error.empty()?std::wstring(empty):error,plan.body,12,400,DWRITE_TEXT_ALIGNMENT_CENTER,&muted);
    }else PaintNativeTodoRows(p,values,plan.body,32,offset,L"",true);
}
