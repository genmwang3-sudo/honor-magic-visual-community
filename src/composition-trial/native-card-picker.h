#pragma once

namespace NativeCardPicker {
struct Category { wchar_t const *id,*label,*icon; };
inline constexpr Category Categories[]{
    {L"added",L"新增",L"plus"},{L"all",L"全部卡片",L"layout-grid"},
    {L"schedule",L"日程",L"calendar-days"},{L"efficiency",L"效率",L"clipboard-list"},
    {L"media",L"影音",L"headphones"},{L"news",L"资讯",L"flame"},
    {L"system",L"系统",L"monitor"},{L"custom",L"我的卡片",L"folder"}
};
struct SystemCard { wchar_t const *type,*category; };
inline constexpr SystemCard Order[]{
    {L"system.weather",L"system"},{L"system.calendar",L"schedule"},{L"system.media",L"media"},
    {L"system.start-search",L"efficiency"},{L"system.handoff",L"efficiency"},{L"system.status",L"system"},{L"system.storage",L"system"},{L"system.memory-clean",L"system"},
    {L"system.clipboard-image",L"efficiency"},{L"system.honor-service",L"system"},{L"system.clock",L"system"},
    {L"system.week",L"schedule"},{L"system.weibo",L"news"},{L"system.bilibili",L"news"},
    {L"system.encodeck",L"media"},{L"system.todo",L"schedule"},
    {L"system.battery",L"system"},{L"system.recorder",L"media"},
    {L"system.screen-time",L"system"},{L"system.countdown",L"schedule"}
};
inline constexpr float Gap=10.f,Caption=24.f;
inline constexpr int MotionMs=200;

inline JsonArray Sizes(JsonObject const &definition){
    auto preset=definition.TryLookup(L"recommendedSizes");
    if(preset&&preset.ValueType()==JsonValueType::Array&&preset.GetArray().Size())return preset.GetArray();
    return definition.GetNamedArray(L"sizes",JsonArray{});
}
inline bool NewSize(JsonObject const &definition,JsonObject const &size){
    for(auto const&value:definition.GetNamedArray(L"newSizes",JsonArray{})){
        auto added=value.GetObject();if(Num(added,L"columns")==Num(size,L"columns")&&Num(added,L"rows")==Num(size,L"rows"))return true;
    }return false;
}
inline int FirstNewSize(JsonObject const &definition){
    auto sizes=Sizes(definition);for(unsigned index=0;index<sizes.Size();++index)if(NewSize(definition,sizes.GetAt(index).GetObject()))return static_cast<int>(index);
    return -1;
}
inline int GallerySize(JsonObject const &definition,bool added=false)
{
    auto sizes=Sizes(definition);
    if(added)return FirstNewSize(definition);
    if(Bool(definition,L"preferPresets")&&sizes.Size())return 0;
    // Preserve the pre-expansion gallery defaults for sparse legacy sets.
    auto type=Str(definition,L"type");
    if(type==L"system.todo"||type==L"system.clock")
        for(unsigned i=0;i<sizes.Size();++i){
            auto s=sizes.GetAt(i).GetObject();
            if(Num(s,L"columns")==4&&Num(s,L"rows")==2)return static_cast<int>(i);
        }
    for(double columns:{2.0,4.0})for(unsigned index=0;index<sizes.Size();++index){
        auto size=sizes.GetAt(index).GetObject();
        if(Num(size,L"rows")==2&&Num(size,L"columns")==columns)return static_cast<int>(index);
    }
    return sizes.Size()?0:-1;
}
inline double Area(JsonObject const &size){return Num(size,L"columns",2)*Num(size,L"rows",2);}
inline std::wstring SizeName(JsonObject const &size)
{
    return std::to_wstring(static_cast<int>(Num(size,L"rows")))+L" 行 × "+
        std::to_wstring(static_cast<int>(Num(size,L"columns")))+L" 列";
}
inline bool Custom(JsonObject const &definition)
{
    auto value=definition.TryLookup(L"custom");
    return value&&value.ValueType()==JsonValueType::Object;
}
inline std::wstring Normalize(std::wstring text)
{
    std::erase_if(text,[](wchar_t value){return iswspace(value)!=0;});
    std::transform(text.begin(),text.end(),text.begin(),[](wchar_t value){return static_cast<wchar_t>(towlower(value));});
    return text;
}
inline auto FindCategory(std::wstring const &id)
{
    auto found=std::find_if(std::begin(Categories),std::end(Categories),[&](auto const &item){return item.id==id;});
    return found==std::end(Categories)?Categories[1]:*found;
}
}

inline JsonObject NativeCardDependency(JsonObject const &definition)
{
    auto value=definition.TryLookup(L"dependency");
    return value&&value.ValueType()==JsonValueType::Object?value.GetObject():JsonObject{};
}
inline JsonObject NativePopup::PickerDefinition(std::wstring_view type) const
{
    for(auto const &entry:PickerDefinitions()){
        auto definition=entry.GetObject();
        if(Str(definition,L"type")==type)return definition;
    }
    return JsonObject{};
}
inline JsonObject NativePopup::PickerDefinition() const{return PickerDefinition(pickerType);}
inline D2D1_SIZE_F NativePopup::PickerStep() const
{
    auto board=app.model.Find(pickerBoard);
    if(board&&std::isfinite(board->stepX)&&std::isfinite(board->stepY)&&board->stepX>0&&board->stepY>0)
        return {board->stepX,board->stepY};
    return {96,96};
}
inline float NativePopup::PickerRail() const{return std::clamp(width*.15f,120.f,175.f);}
inline D2D1_RECT_F NativePopup::PickerPane() const{return {PickerRail()+12,62,width-18,height-17};}
inline D2D1_RECT_F NativePopup::PickerViewport() const
{
    auto pane=PickerPane();
    float bottom=std::max(pane.top+44,pane.bottom-(pickerDetail?66.f:25.f));
    float top=std::min(bottom-1,pane.top+(pickerDetail?120.f:40.f));
    return {pane.left+5,top,std::max(pane.left+6,pane.right-4),bottom};
}

inline void NativePopup::SetPickerStatusVisible(bool shown){
    if(pickerShowsStatus==shown)return;
    pickerShowsStatus=shown;
    if(!app.model.components||measurement||!hwnd||app.stopping)return;
    JsonObject request;Put(request,L"op",std::wstring(L"picker-status-visibility"));
    request.Insert(L"visible",JsonValue::CreateBooleanValue(shown));app.Request(request);
}

inline void NativePopup::BuildPickerRows()
{
    using namespace NativeCardPicker;
    auto add=[&](std::wstring id,std::wstring label,D2D1_RECT_F rect,std::wstring action)->PopupRow&{
        PopupRow row;row.id=row.key=std::move(id);row.label=std::move(label);row.rect=rect;row.action=std::move(action);
        rows.push_back(std::move(row));return rows.back();
    };
    if(pickerConfirm){
        SetPickerStatusVisible(false);
        add(L"picker-cancel",L"取消",{width/2-146,height/2+48,width/2-14,height/2+82},L"picker-cancel");
        add(L"picker-uninstall",L"卸载卡片",{width/2+14,height/2+48,width/2+146,height/2+82},L"picker-uninstall");
        return;
    }
    auto definition=PickerDefinition();
    if(pickerDetail&&Str(definition,L"type").empty())pickerDetail=false;
    auto pane=PickerPane(),view=PickerViewport();
    auto step=PickerStep();
    float rail=PickerRail();
    add(L"picker-close",L"关闭",{width-50,16,width-18,48},L"picker-close");
    auto &field=add(L"picker-search",L"搜索卡片",{21,71,rail-9,101},L"picker-search");
    field.control=L"text";
    if(hwnd&&visible&&!dismissing){
        bool newInput=!edits.contains(field.id);
        HWND edit=EnsureInput(field);
        if(newInput){
            SendMessageW(edit,EM_SETLIMITTEXT,128,0);
            SendMessageW(edit,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(L"搜索卡片"));
            if(!pickerQuery.empty())SetWindowTextW(edit,pickerQuery.c_str());
        }
        auto r=EditSlot(field);
        auto px=[&](float dip){return static_cast<int>(std::lround(dip*dpi/96));};
        int x=px(contentX+r.left+26),y=px(contentY+r.top+3);
        PlaceInput(field.id,x,y,std::max(1,px(contentX+r.right-6)-x),
            std::max(1,px(contentY+r.bottom-3)-y),!opening&&!resizeInputsBlocked);
    }
    float categoryHeight=std::clamp((height-150)/static_cast<float>(std::size(Categories)),15.f,39.f),y=108.f;
    for(auto const &category:Categories){
        auto &row=add(L"category:"+std::wstring(category.id),category.label,{19,y,rail-9,y+categoryHeight-2},L"picker-category");
        row.detail=category.icon;row.active=pickerQuery.empty()&&pickerCategory==category.id;
        y+=categoryHeight;
    }
    add(L"picker-import",L"打开卡片目录",{19,height-47,rail-9,height-20},L"picker-import");

    size_t first=rows.size();
    float endX=view.left,endY=view.top;
    if(pickerDetail){
        auto sizes=Sizes(definition);
        pickerSize=std::clamp(pickerSize,0,std::max(0,static_cast<int>(sizes.Size())-1));
        std::vector<unsigned> order;
        for(unsigned index=0;index<sizes.Size();++index)order.push_back(index);
        std::stable_sort(order.begin(),order.end(),[&](unsigned a,unsigned b){
            return Area(sizes.GetAt(a).GetObject())<Area(sizes.GetAt(b).GetObject());
        });
        const float available=view.right-view.left;
        float widest=0,combined=0;
        for(unsigned index:order){
            float w=static_cast<float>(Num(sizes.GetAt(index).GetObject(),L"columns",2))*step.width;
            widest=std::max(widest,w);combined+=w;
        }
        // Fit only when a single footprint is wider than the pane. The same scale applies to every card.
        pickerDetailScale=widest>available?available/widest:1.f;
        const bool singleRow=combined*pickerDetailScale+Gap*std::max(0,static_cast<int>(order.size())-1)<=available;
        if(!singleRow)std::stable_sort(order.begin(),order.end(),[&](unsigned a,unsigned b){
            auto sizeA=sizes.GetAt(a).GetObject(),sizeB=sizes.GetAt(b).GetObject();
            return std::pair{Num(sizeA,L"rows"),Num(sizeA,L"columns")}>
                std::pair{Num(sizeB,L"rows"),Num(sizeB,L"columns")};
        });
        for(unsigned index:order){
            auto size=sizes.GetAt(index).GetObject();
            float w=static_cast<float>(Num(size,L"columns",2))*step.width*pickerDetailScale;
            float h=static_cast<float>(Num(size,L"rows",2))*step.height*pickerDetailScale+Caption;
            D2D1_RECT_F rect{rows.size()==first?view.left:endX+Gap,view.top,0,0};
            if(!singleRow){
                // A shorter card can fill the space beneath a card in the same column.
                std::vector<float> candidatesX{view.left},candidatesY{view.top};
                for(size_t i=first;i<rows.size();++i){
                    candidatesX.push_back(rows[i].rect.right+Gap);
                    candidatesY.push_back(rows[i].rect.bottom+Gap);
                }
                rect={view.left,endY+Gap,0,0};
                for(float y:candidatesY)for(float x:candidatesX){
                    if(x+w>view.right+.01f||std::pair{y,x}>=std::pair{rect.top,rect.left})continue;
                    auto overlaps=[&](auto const &placed){
                        auto r=placed.rect;
                        return x<r.right+Gap-.01f&&x+w+Gap>r.left+.01f&&
                            y<r.bottom+Gap-.01f&&y+h+Gap>r.top+.01f;
                    };
                    if(std::none_of(rows.begin()+first,rows.end(),overlaps))rect={x,y,0,0};
                }
            }
            rect.right=rect.left+w;rect.bottom=rect.top+h;
            auto label=SizeName(size);
            if(FirstNewSize(definition)>=0)label+=NewSize(definition,size)?L" · 新增":L" · 已有";
            auto &row=add(L"size:"+std::to_wstring(index),label,rect,L"size");
            row.value=index;row.active=static_cast<int>(index)==pickerSize;
            endX=std::max(endX,rect.right);endY=std::max(endY,rect.bottom);
        }
    }else{
        std::vector<JsonObject> catalog;
        auto definitions=PickerDefinitions();
        auto query=Normalize(pickerQuery);
        if(query.empty()&&pickerCategory==L"added"){
            for(auto const&value:definitions){auto item=value.GetObject();if(FirstNewSize(item)>=0)catalog.push_back(std::move(item));}
        }else{
            for(auto const &item:Order){
                auto entry=PickerDefinition(item.type);
                if(entry.Size())catalog.push_back(std::move(entry));
            }
            for(auto const &value:definitions){
                auto entry=value.GetObject();auto type=Str(entry,L"type");
                if(std::none_of(std::begin(Order),std::end(Order),[&](auto const &item){return type==item.type;}))
                    catalog.push_back(std::move(entry));
            }
        }
        float lane=2*step.width+Gap;
        int columns=std::max(1,static_cast<int>((view.right-view.left+Gap)/lane)),column=0;
        float band=0;
        y=view.top;
        for(auto const &entry:catalog){
            auto type=Str(entry,L"type"),title=Str(entry,L"title");
            if(!query.empty()){
                if(Normalize(title+type+Str(entry,L"description")).find(query)==std::wstring::npos)continue;
            }else if(pickerCategory!=L"added"&&pickerCategory!=L"all"){
                auto known=std::find_if(std::begin(Order),std::end(Order),[&](auto const &item){return type==item.type;});
                std::wstring_view category=Custom(entry)?L"custom":known==std::end(Order)?L"system":known->category;
                if(pickerCategory!=category)continue;
            }
            auto sizes=Sizes(entry);
            int size=GallerySize(entry,query.empty()&&pickerCategory==L"added");
            auto sample=size>=0?sizes.GetAt(static_cast<unsigned>(size)).GetObject():JsonObject{};
            float cellsX=static_cast<float>(Num(sample,L"columns",2)),cellsY=static_cast<float>(Num(sample,L"rows",2));
            int span=std::max(1,static_cast<int>(std::ceil(cellsX/2)));
            if(column&&column+span>columns){column=0;y+=band;band=0;}
            float x=view.left+static_cast<float>(column)*lane,w=cellsX*step.width,h=cellsY*step.height+Caption;
            band=std::max(band,h+Gap);
            auto &row=add(L"pick:"+type,title,{x,y,x+w,y+h},L"pick");
            row.value=size;row.detail=type;
            endX=std::max(endX,row.rect.right);endY=std::max(endY,row.rect.bottom);
            column+=span;
        }
    }
    pickerMaxX=pickerDetail?0.f:std::max(0.f,endX-view.right);
    pickerMaxY=std::max(0.f,endY-view.bottom);
    pickerX=std::clamp(pickerX,0.f,pickerMaxX);pickerY=std::clamp(pickerY,0.f,pickerMaxY);
    for(size_t i=first;i<rows.size();++i){
        auto &row=rows[i];auto &r=row.rect;
        r.left-=pickerX;r.right-=pickerX;r.top-=pickerY;r.bottom-=pickerY;
        row.offscreen=r.right<=view.left||r.left>=view.right||r.bottom<=view.top||r.top>=view.bottom;
    }
    bool statusInView=std::any_of(rows.begin()+first,rows.end(),[&](auto const &r){
        return !r.offscreen && ((r.action==L"pick"&&r.detail==L"system.status") ||
                                (r.action==L"size"&&pickerType==L"system.status"));
    });
    SetPickerStatusVisible(visible&&!dismissing&&statusInView);
    if(!pickerDetail)return;
    add(L"picker-back",L"返回",{pane.left,pane.top+4,pane.left+78,pane.top+35},L"picker-back");
    float addWidth=std::clamp((pane.right-pane.left)*.55f,85.f,138.f);
    float addLeft=std::max(pane.left+5,pane.right-4-addWidth);
    if(NativeCardDependency(definition).Size()){
        float linkRight=std::min(addLeft-8,pane.left+152);
        if(linkRight>pane.left+4)
            add(L"picker-dependency",linkRight-pane.left>=105?L"前往 GitHub Releases":L"下载",
                {pane.left+4,pane.bottom-55,linkRight,pane.bottom-24},L"picker-dependency");
    }
    add(L"picker-add",L"添加到桌面",{addLeft,pane.bottom-55,pane.right-4,pane.bottom-24},L"picker-add").enabled=Sizes(definition).Size()>0;
}

inline void NativePopup::PaintPickerPane(ID2D1DeviceContext *canvas,float stripeTop,float stripeBottom)
{
    using namespace NativeCardPicker;
    NativePaint p(canvas,app.graphics,dark);
    auto &theme=p.theme;
    auto ink=theme.Ink(),muted=theme.MaterialMuted();
    auto pane=PickerPane(),view=PickerViewport();
    auto step=PickerStep();
    auto definition=PickerDefinition();
    auto primary=pickerDetail?Str(definition,L"title"):pickerQuery.empty()?FindCategory(pickerCategory).label:L"搜索结果";
    float top=pane.top+(pickerDetail?42:4);
    p.Text(primary,{view.left,top,view.right,top+29},NativePanelType::Title,ink,600);
    if(pickerDetail){
        auto dependency=NativeCardDependency(definition);
        auto description=dependency.Size()?Str(dependency,L"title")+L" · "+Str(dependency,L"description"):Str(definition,L"description");
        p.Text(description,{view.left,top+31,view.right,view.top-3},NativePanelType::Caption,muted,400,DWRITE_TEXT_ALIGNMENT_LEADING,0,true);
    }
    int cards=0;
    Window preview(app,L"card-picker-preview");
    preview.materialPreview=Glass();
    canvas->PushAxisAlignedClip(view,D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    for(int i=0;i<static_cast<int>(rows.size());++i){
        auto const &row=rows[i];
        if(row.action!=L"pick"&&row.action!=L"size")continue;
        ++cards;
        if(row.offscreen||row.rect.bottom+24<stripeTop||row.rect.top-24>stripeBottom)continue;
        auto rect=row.rect;
        auto card=row.action==L"size"?definition:PickerDefinition(row.detail);
        D2D1_RECT_F footprint{rect.left,rect.top,rect.right,rect.bottom-Caption};
        NativeFileSelection::Paint(canvas,rect,NativeFileSelection::Radius,row.active,materialPreview&&i==hover,i==focus);
        auto sizes=Sizes(card);int index=static_cast<int>(row.value);
        if(index>=0&&index<static_cast<int>(sizes.Size())){
            auto size=sizes.GetAt(static_cast<unsigned>(index)).GetObject();
            Tile tile;tile.key=L"picker:"+Str(card,L"type");tile.name=Str(card,L"title");tile.card=JsonObject{};
            Put(tile.card,L"type",Str(card,L"type"));Put(tile.card,L"columns",Num(size,L"columns"));Put(tile.card,L"rows",Num(size,L"rows"));
            tile.card.Insert(L"settings",JsonObject{});if(auto custom=card.TryLookup(L"custom"))tile.card.Insert(L"custom",custom);
            float scale=row.action==L"size"?pickerDetailScale:1.f;
            auto surface=NativeCardGeometry::FromGrid(footprint,scale*step.width/96,8*scale*step.height/96);
            if(!(pickerFlightHidden&&row.action==L"size"&&row.active)){
                if(NativeCardGeometry::Transparent(tile))p.Fill(surface,D2D1::ColorF(dark?0x364653:0x506778),NativeMetrics::FloatingRadius);
                preview.PaintCard(canvas,tile,surface,NativeCardRenderPurpose::Preview);
            }
        }else{
            float x=(footprint.left+footprint.right)/2,y=(footprint.top+footprint.bottom)/2;
            p.Icon(L"layout-grid",{x-14,y-14,x+14,y+14},muted);
        }
        p.Text(row.label,{rect.left+4,footprint.bottom-4,rect.right-4,rect.bottom-1},
            NativePanelType::Body,row.active?theme.Accent():ink,500,DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    canvas->PopAxisAlignedClip();
    if(cards==0)p.Text(pickerQuery.empty()?L"暂无卡片":L"没有匹配的卡片",
        {view.left,view.top,view.right,view.top+40},NativePanelType::Body,muted);
    if(pickerMaxX>0){
        float span=view.right-view.left,thumb=std::min(span,std::max(22.f,span*span/(span+pickerMaxX)));
        float x=view.left+(span-thumb)*pickerX/pickerMaxX;
        p.Fill({x,view.bottom+4,x+thumb,view.bottom+6},theme.Gray(600,.45f),1);
    }
    if(pickerMaxY>0){
        float h=view.bottom-view.top,thumb=std::min(h,std::max(22.f,h*h/(h+pickerMaxY)));
        float y=view.top+(h-thumb)*pickerY/pickerMaxY;
        p.Fill({view.right+2,y,view.right+4,y+thumb},theme.Gray(600,.45f),1);
    }
    for(int i=0;i<static_cast<int>(rows.size());++i){
        auto const &row=rows[i];auto r=row.rect;
        if(row.action==L"picker-back"){
            p.Interaction(InteractionRegion(i),false,materialPreview&&i==hover,i==focus);
            p.Icon(L"chevron-left",{r.left+6,r.top+7,r.left+22,r.top+23},ink);
            p.Text(row.label,{r.left+27,r.top,r.right,r.bottom},NativePanelType::Body,ink);
        }else if(row.action==L"picker-dependency"||row.action==L"picker-add"){
            bool add=row.action==L"picker-add";
            p.Fill(r,add?theme.Accent(row.enabled?1.f:.4f):theme.Film(),6);
            p.Interaction(InteractionRegion(i),false,materialPreview&&i==hover,i==focus);
            p.Text(row.label,r,NativePanelType::Body,add?theme.OnAccent():ink,500,DWRITE_TEXT_ALIGNMENT_CENTER);
        }
    }
    auto count=std::to_wstring(cards)+L" 种卡片";
    if(!pickerDetail||!status.empty())p.Text(status.empty()?count:status,
        {view.left,pane.bottom-20,view.right,pane.bottom},
        NativePanelType::Caption,status.empty()?muted:theme.Danger());
}

inline void NativePopup::PaintPicker(ID2D1DeviceContext *canvas,float stripeTop,float stripeBottom)
{
    NativePaint p(canvas,app.graphics,dark);auto &theme=p.theme;
    auto ink=theme.Ink(),muted=theme.MaterialMuted();
    PaintPanelSurface(canvas);
    if(pickerConfirm){
        auto definition=PickerDefinition();
        p.Text(L"确认卸载「"+Str(definition,L"title")+L"」？",
            {24,height/2-80,width-24,height/2-40},20,ink,600,DWRITE_TEXT_ALIGNMENT_CENTER);
        p.Text(L"将移除 "+std::to_wstring(PickerInstances())+L" 张桌面卡片，卡片包送入回收站。",
            {24,height/2-26,width-24,height/2+14},13,muted,400,DWRITE_TEXT_ALIGNMENT_CENTER);
        for(auto const &row:rows){
            p.Fill(row.rect,theme.Film(),6);
            p.Text(row.label,row.rect,13,row.id==L"picker-uninstall"?theme.Danger():ink,500,DWRITE_TEXT_ALIGNMENT_CENTER);
        }
        return;
    }
    float rail=PickerRail();
    p.Line(18,60,width-18,60,theme.Edge(),.6f);
    p.Line(rail,60,rail,height-17,theme.Edge(),.6f);
    p.Icon(L"layout-grid",{24,24,43,43},theme.Accent());
    p.PanelHeading(L"新建卡片",{53,20,width-62,48});
    for(int i=0;i<static_cast<int>(rows.size());++i){
        auto const &row=rows[i];auto r=row.rect;
        if(row.action==L"picker-close"){
            p.Interaction(InteractionRegion(i),false,materialPreview&&i==hover,i==focus);
            p.Icon(L"x",{r.left+8,r.top+8,r.left+24,r.top+24},muted);
        }else if(row.action==L"picker-search"){
            PaintEdit(p,row);
            p.Icon(L"search",{r.left+6,r.top+7,r.left+22,r.top+23},muted);
            if(!hwnd)p.Text(pickerQuery.empty()?row.label:pickerQuery,{r.left+26,r.top,r.right-6,r.bottom},NativePanelType::Caption,muted);
        }else if(row.action==L"picker-category"||row.action==L"picker-import"){
            float y=(r.top+r.bottom-16)/2;
            if(row.active)p.Fill(r,theme.SectionFilm(),6);
            p.Interaction(InteractionRegion(i),false,materialPreview&&i==hover,i==focus);
            p.Icon(row.action==L"picker-import"?L"folder-open":row.detail,{r.left+7,y,r.left+23,y+16},row.active?theme.Accent():ink);
            p.Text(row.label,{r.left+30,r.top,r.right-4,r.bottom},NativePanelType::Body,row.active?theme.Accent():ink);
        }
    }
    if(!pickerPaneMotion)PaintPickerPane(canvas,stripeTop,stripeBottom);
}

inline void NativePopup::StopPickerPaneMotion()
{
    if(hwnd)KillTimer(hwnd,PickerMotionTimer);
    if(pickerPaneMotion&&pickerPaneMotion.Parent())pickerPaneMotion.Parent().Children().Remove(pickerPaneMotion);
    pickerPaneMotion=nullptr;
}

inline void NativePopup::SwitchPickerPane(bool forward)
{
    using namespace NativeCardPicker;
    StopPickerPaneMotion();
    auto pane=PickerPane();
    float scale=dpi/96,w=std::ceil((pane.right-pane.left)*scale),h=std::ceil((pane.bottom-pane.top)*scale);
    if(!hwnd||!popupRoot||opening||!NativeMotion(app.model)||!NativeMotion(app.model,true)||w<1||h<1||
        static_cast<double>(w)*h*4>20*1024*1024||surfaceBytes+static_cast<size_t>(w*h*4)>48*1024*1024){
        Draw();return;
    }
    try{
        auto &graphics=app.graphics;
        auto &compositor=graphics.compositor;
        auto layer=compositor.CreateContainerVisual();
        auto sprite=compositor.CreateSpriteVisual();
        auto texture=NativeAppsPanel::Surface(graphics,{w,h});
        {
            NativeRenderScope render(app.relay);
            if(!render){Draw();return;}
            NativeAppsPanel::DrawSurface(texture,dpi,{pane.left,pane.top},[&](auto canvas){PaintPickerPane(canvas);});
        }
        layer.Offset({(contentX+pane.left)*scale,(contentY+pane.top)*scale,0});
        layer.Size({w,h});layer.Clip(compositor.CreateInsetClip());
        sprite.Size(layer.Size());sprite.Brush(compositor.CreateSurfaceBrush(texture));
        sprite.Offset({0,(forward?8.f:-8.f)*scale,0});sprite.Opacity(.12f);
        layer.Children().InsertAtTop(sprite);pickerPaneMotion=layer;
        Draw();popupRoot.Children().InsertAtTop(layer);
        NativeInteractionMotion::Vector(compositor,sprite,L"Offset",{0,0,0},MotionMs);
        NativeInteractionMotion::Opacity(compositor,sprite,1,MotionMs);
        if(SetTimer(hwnd,PickerMotionTimer,MotionMs+16,nullptr))return;
    }catch(hresult_error const &){}
    StopPickerPaneMotion();Draw();
}

inline void NativePopup::PickerSearchChanged()
{
    auto found=edits.find(L"picker-search");
    if(found==edits.end()||found->second!=changedEdit||composingInputs.contains(found->second))return;
    wchar_t value[129]{};GetWindowTextW(found->second,value,static_cast<int>(std::size(value)));
    if(pickerQuery==value)return;
    ++pickerViewEpoch;pickerQuery=value;pickerDetail=false;pickerX=pickerY=0;
    focus=hover=-1;StopPickerPaneMotion();BuildRows();Draw();
}
inline void NativePopup::ScrollPicker(float amount,bool horizontal)
{
    auto &offset=horizontal?pickerX:pickerY;
    float next=std::clamp(offset+amount,0.f,horizontal?pickerMaxX:pickerMaxY);
    if(next==offset)return;
    offset=next;hover=-1;StopPickerPaneMotion();BuildRows();Draw();
}
inline bool NativePopup::BackPicker()
{
    if(pickerConfirm){++pickerViewEpoch;pickerConfirm=false;BuildRows();Draw();return true;}
    if(!pickerDetail)return false;
    ++pickerViewEpoch;pickerDetail=false;pickerX=pickerGalleryX;pickerY=pickerGalleryY;
    focus=hover=-1;BuildRows();SwitchPickerPane(false);return true;
}
inline void NativePopup::PickerActivate(PopupRow const &row)
{
    using namespace NativeCardPicker;
    if(row.action==L"picker-category"){
        ++pickerViewEpoch;pickerCategory=row.id.substr(9);pickerDetail=false;pickerQuery.clear();pickerX=pickerY=0;
        if(auto input=edits.find(L"picker-search");input!=edits.end())SetWindowTextW(input->second,L"");
        hover=focus=-1;StopPickerPaneMotion();BuildRows();Draw();return;
    }
    if(row.action==L"picker-search"){if(auto input=edits.find(row.id);input!=edits.end())SetFocus(input->second);return;}
    if(row.action==L"picker-back"||row.action==L"picker-cancel"){BackPicker();return;}
    if(row.action==L"pick"){
        ++pickerViewEpoch;pickerType=row.detail;pickerSize=std::max(0,static_cast<int>(row.value));
        pickerGalleryX=pickerX;pickerGalleryY=pickerY;pickerX=pickerY=0;pickerDetail=true;
        focus=hover=-1;BuildRows();SwitchPickerPane(true);return;
    }
    if(row.action==L"size"){
        ++pickerViewEpoch;pickerSize=static_cast<int>(row.value);
        StopPickerPaneMotion();BuildRows();Draw();return;
    }
    if(row.action==L"picker-close"){Hide(false,true);return;}
    JsonObject request;
    Put(request,L"board",pickerBoard);
    if(row.action==L"picker-dependency"||row.action==L"picker-import"||row.action==L"picker-uninstall"){
        Put(request,L"op",std::wstring(L"card-manage"));
        auto owner=life;
        if(row.action==L"picker-import"){Put(request,L"kind",std::wstring(L"open-directory"));app.Request(request);return;}
        Put(request,L"type",pickerType);
        if(row.action==L"picker-dependency"){
            Put(request,L"kind",std::wstring(L"open-dependency"));
            app.Request(request,[owner](JsonObject const &reply){if(!owner->owner)return;auto p=owner->owner;
                p->status=Bool(reply,L"ok")?L"":Str(reply,L"error");p->Draw();});return;
        }
        auto custom=PickerDefinition().TryLookup(L"custom");
        if(!custom||custom.ValueType()!=JsonValueType::Object)return;
        Put(request,L"kind",std::wstring(L"uninstall"));Put(request,L"fingerprint",Str(custom.GetObject(),L"fingerprint"));
        Put(request,L"instances",static_cast<double>(PickerInstances()));Put(request,L"catalogRevision",static_cast<double>(pickerRevision));
        app.Request(request,[owner](JsonObject const &reply){if(!owner->owner)return;auto p=owner->owner;p->pickerConfirm=false;
            p->status=Bool(reply,L"ok")?L"卡片包已送入回收站":Str(reply,L"error");p->LoadPickerCatalog();});return;
    }
    if(row.action!=L"picker-add"||pickerAddPending)return;
    auto sizes=Sizes(PickerDefinition());
    if(pickerSize<0||static_cast<unsigned>(pickerSize)>=sizes.Size())return;
    auto size=sizes.GetAt(static_cast<unsigned>(pickerSize)).GetObject();
    Put(request,L"op",std::wstring(L"card-action"));Put(request,L"kind",std::wstring(L"create"));Put(request,L"type",pickerType);
    Put(request,L"columns",Num(size,L"columns"));Put(request,L"rows",Num(size,L"rows"));request.Insert(L"settings",JsonObject{});
    if(pickerHasCell){Put(request,L"x",static_cast<double>(pickerCell.x));Put(request,L"y",static_cast<double>(pickerCell.y));}
    auto owner=life;
    app.PrepareCardAdd(*this);pickerAddPending=true;auto epoch=pickerPendingEpoch=pickerViewEpoch;
    app.Request(request,[owner,epoch](JsonObject const &reply){if(!owner->owner||owner->owner->pickerPendingEpoch!=epoch)return;
        owner->owner->pickerAddPending=false;if(owner->owner->pickerViewEpoch!=epoch)return;
        if(Bool(reply,L"ok"))owner->owner->Hide(false,true);
        else{owner->owner->pickerFlightHidden=false;owner->owner->status=Str(reply,L"error");owner->owner->Draw();}});
}

inline JsonArray NativePopup::PickerDefinitions()const
{
    return pickerDefinitions?pickerDefinitions:app.model.cardDefinitions;
}
inline int NativePopup::PickerInstances()const
{for(auto const &v:pickerCatalog){auto row=v.GetObject();if(Str(row.GetNamedObject(L"definition"),L"type")==pickerType)return static_cast<int>(Num(row,L"instances"));}return 0;}
inline void NativePopup::LoadPickerCatalog()
{
    if(!visible||!life)return;JsonObject r;Put(r,L"op",std::wstring(L"card-manage"));Put(r,L"board",pickerBoard);Put(r,L"kind",std::wstring(L"list"));auto owner=life;
    app.Request(r,[owner](JsonObject const &response){if(!owner->owner)return;auto popup=owner->owner;
        if(Bool(response,L"ok")){
            auto result=response.GetNamedObject(L"result");
            auto previous=popup->PickerDefinitions();
            popup->pickerCatalog=result.GetNamedArray(L"types");
            popup->pickerDefinitions=JsonArray{};
            for(auto const &v:popup->pickerCatalog)popup->pickerDefinitions.Append(v.GetObject().GetNamedObject(L"definition"));
            popup->pickerRevision=static_cast<long long>(Num(result,L"revision"));
            if(!popup->pickerConfirm&&previous&&previous.Stringify()==popup->pickerDefinitions.Stringify())return;
        }else popup->status=Str(response,L"error");
        popup->StopPickerPaneMotion();popup->BuildRows();popup->Draw();});
}
inline void NativePopup::PickerMenu(int index,POINT point)
{
    if(index<0||index>=static_cast<int>(rows.size())||rows[index].action!=L"pick")return;
    pickerType=rows[index].id.substr(5);auto definition=PickerDefinition();auto custom=definition.TryLookup(L"custom");if(!custom||custom.ValueType()!=JsonValueType::Object)return;
    HMENU menu=CreatePopupMenu();AppendMenuW(menu,MF_STRING,1,L"卸载卡片");
    contextMenuOpen=true;int choice=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_RIGHTBUTTON,point.x,point.y,0,hwnd,nullptr);DestroyMenu(menu);contextMenuOpen=false;
    if(choice==1){StopPickerPaneMotion();pickerConfirm=true;BuildRows();Draw();}
}
