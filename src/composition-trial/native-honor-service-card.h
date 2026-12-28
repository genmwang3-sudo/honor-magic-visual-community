#pragma once
inline std::vector<JsonObject> NativeServiceRows(Window &window,Tile const &tile){
    std::set<std::wstring> removed;auto settings=tile.card.GetNamedObject(L"settings",JsonObject{});for(auto const &v:settings.GetNamedArray(L"removed",JsonArray{}))if(v.ValueType()==JsonValueType::String)removed.insert(std::wstring(v.GetString()));
    std::vector<JsonObject> rows;if(window.app.model.honorData)for(auto const &v:window.app.model.honorData.GetNamedArray(L"items",JsonArray{})){auto row=v.GetObject();if(!removed.contains(Str(row,L"id")))rows.push_back(row);}return rows;
}
inline int NativeServiceCapacity(Tile const &tile){return 2*std::clamp(static_cast<int>(Num(tile.card,L"columns",4)),2,4);}
inline int NativeServicePage(Window &window,Tile const &tile,int count){
    auto &page=window.honorServicePages[tile.key];page=std::clamp(page,0,std::max(0,(count+NativeServiceCapacity(tile)-1)/NativeServiceCapacity(tile)-1));return page;
}
inline D2D1_RECT_F NativeServiceCell(int index,float width,int columns){float gap=6,cell=(width-30-(columns-1)*gap)/columns,top=width>200?41.f:42.f,height=width>200?61.5f:60.5f;return {15+(index%columns)*(cell+gap),top+(index/columns)*(height+gap),15+(index%columns)*(cell+gap)+cell,top+(index/columns)*(height+gap)+height};}
struct NativeServicePager{D2D1_RECT_F previous,count,next;};
inline NativeServicePager NativeServicePaging(float width){
    // The compact header gives the full fixed title priority over decoration
    // and a redundant numeric page caption; both paging actions remain.
    return width>200?NativeServicePager{{width-89,14,width-69,34},{width-66,14,width-38,34},{width-35,14,width-15,34}}:
                     NativeServicePager{{width-55,14,width-35,34},{},{width-29,14,width-9,34}};
}
inline int NativeServiceHit(Window &window,Tile const &tile,float x,float y,float width){
    auto pager=NativeServicePaging(width);if(Inside(pager.previous,x,y))return -2;if(Inside(pager.next,x,y))return -3;
    auto rows=NativeServiceRows(window,tile);int capacity=NativeServiceCapacity(tile),page=NativeServicePage(window,tile,static_cast<int>(rows.size()));
    for(int i=0;i<capacity&&page*capacity+i<static_cast<int>(rows.size());i++){auto r=NativeServiceCell(i,width,capacity/2);if(x>=r.left&&x<=r.right&&y>=r.top&&y<=r.bottom)return static_cast<int>(Num(rows[page*capacity+i],L"index",-1));}return -1;
}
inline void Window::HonorPage(Tile const &tile,int direction){auto rows=NativeServiceRows(*this,tile);int last=std::max(0,(static_cast<int>(rows.size())+NativeServiceCapacity(tile)-1)/NativeServiceCapacity(tile)-1);auto &page=honorServicePages[tile.key];page=std::clamp(page+direction,0,last);honorServiceFocus[tile.key]=-1;DrawCards(true,L"system.honor-service");}
inline void PaintNativeHonorService(Window &window,NativePaint &paint,Tile const &tile,float width,float){
    if(!window.app.model.honorSignedIn){paint.Text(L"卡片暂不可用",{14,60,width-14,164},12,paint.theme.MaterialMuted(),400,DWRITE_TEXT_ALIGNMENT_CENTER);return;}
    auto rows=NativeServiceRows(window,tile);int capacity=NativeServiceCapacity(tile),page=NativeServicePage(window,tile,static_cast<int>(rows.size())),pages=std::max(1,(static_cast<int>(rows.size())+capacity-1)/capacity);
    auto pager=NativeServicePaging(width);auto header=NativeCardHeader(paint,L"荣耀服务中心",width,14,20,12,400,width>200?36.f:14.f,width>200?94.f:61.f);
    if(width>200)paint.Icon(L"locate",{15,17,29,31},paint.theme.MaterialMuted());paint.Text(L"荣耀服务中心",header.title,12,paint.theme.MaterialMuted());
    auto film=D2D1::ColorF(paint.theme.dark?0xffffff:0x0e1f33,paint.theme.dark?.08f:.06f),edge=D2D1::ColorF(paint.theme.dark?0xffffff:0x0e1f33,paint.theme.dark?.13f:.14f);
    for(bool next:{false,true}){auto box=next?pager.next:pager.previous;paint.Fill(box,film,7);NativeCornerGeometry::StrokeRounded(paint.c,D2D1::RoundedRect(box,7,7),paint.Color(edge),1);paint.Icon(next?L"right":L"left",{box.left+4.5f,18.5f,box.right-4.5f,29.5f},paint.theme.Ink());}
    if(width>200)NativeCardSummary(paint,std::to_wstring(page+1)+L"/"+std::to_wstring(pages),pager.count,paint.theme.MaterialMuted(),10.5f);
    if(rows.empty()){paint.Text(window.app.model.honorData&&Bool(window.app.model.honorData,L"loading")?L"正在读取本机服务…":L"没有保留的入口\n右键卡片可全部恢复",{14,60,width-14,164},12,paint.theme.MaterialMuted(),400,DWRITE_TEXT_ALIGNMENT_CENTER,0,true);return;}
    for(int i=0;i<capacity&&page*capacity+i<static_cast<int>(rows.size());i++){
        auto row=rows[page*capacity+i];auto rect=NativeServiceCell(i,width,capacity/2);auto ink=Bool(row,L"available")?paint.theme.Ink():paint.theme.MaterialMuted();paint.Fill(rect,film,10);NativeCornerGeometry::StrokeRounded(paint.c,D2D1::RoundedRect(rect,10,10),paint.Color(edge),1);float cx=(rect.left+rect.right)/2,iy=rect.top+8;
        std::wstring key=Str(row,L"id"),png=Str(row,L"png");bool painted=false;
        if(!png.empty()){auto &app=window.app;if(app.honorServicePng[key]!=png){Preview70Icons icons;icons.Load(app.graphics,key,png);if(auto found=icons.values.find(key);found!=icons.values.end()){app.honorServiceIcons[key]=found->second;app.honorServicePng[key]=png;}}
            if(auto found=app.honorServiceIcons.find(key);found!=app.honorServiceIcons.end()){paint.c->DrawBitmap(found->second.bitmap.get(),{cx-8,iy,cx+8,iy+16},Bool(row,L"available")?1.f:.45f,D2D1_INTERPOLATION_MODE_LINEAR);painted=true;}}
        if(!painted)paint.Icon(L"apps",{cx-8,iy,cx+8,iy+16},ink);
        NativeCardText(paint,Str(row,L"name"),{rect.left+5,rect.top+25,rect.right-5,rect.top+41},11,600,DWRITE_TEXT_ALIGNMENT_CENTER);
        paint.Text(Bool(row,L"available")&&Str(row,L"status")==L"可用"?Str(row,L"group"):Str(row,L"status"),{rect.left+5,rect.top+41,rect.right-5,rect.bottom-5},9.5f,paint.theme.MaterialMuted(),400,DWRITE_TEXT_ALIGNMENT_CENTER);
        if(window.honorServiceFocus.contains(tile.key)&&window.honorServiceFocus[tile.key]==page*capacity+i)NativeCornerGeometry::StrokeRounded(paint.c,D2D1::RoundedRect(rect,10,10),paint.Color(paint.theme.Accent()),1.5f);
    }
}
inline bool Window::HonorKey(UINT key){
    auto tile=Find(focusKey);if(!tile||!tile->card||Str(tile->card,L"type")!=L"system.honor-service")return false;
    if(key==VK_LEFT||key==VK_RIGHT){HonorPage(*tile,key==VK_LEFT?-1:1);return true;}
    auto rows=NativeServiceRows(*this,*tile);if(rows.empty())return false;
    if(key==VK_TAB){auto &index=honorServiceFocus[tile->key];index=std::clamp(index+((GetKeyState(VK_SHIFT)&0x8000)?-1:1),0,static_cast<int>(rows.size())-1);honorServicePages[tile->key]=index/NativeServiceCapacity(*tile);DrawCards(true,L"system.honor-service");return true;}
    if(key==VK_RETURN&&honorServiceFocus.contains(tile->key)){int index=honorServiceFocus[tile->key];if(index>=0&&index<static_cast<int>(rows.size()))CardAction(tile->key,L"honor-open",static_cast<int>(Num(rows[index],L"index")));return true;}return false;
}
