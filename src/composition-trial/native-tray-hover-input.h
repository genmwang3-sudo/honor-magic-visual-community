#pragma once
inline void NativeTrayHoverFields(JsonObject const&data,NativeTrayHover::Target const&t,bool enter){
    Put(data,L"hoverLease",t.lease);Put(data,L"hoverWindow",std::to_wstring(reinterpret_cast<UINT_PTR>(t.window)));
    Put(data,L"hoverVersion",t.version);Put(data,L"hoverIcon",t.icon);
    Put(data,L"x",t.point.x);Put(data,L"y",t.point.y);
    JsonObject bounds;Put(bounds,L"left",t.bounds.left);Put(bounds,L"top",t.bounds.top);
    Put(bounds,L"right",t.bounds.right);Put(bounds,L"bottom",t.bounds.bottom);data.Insert(L"hoverBounds",bounds);
    data.Insert(L"hoverEntering",JsonValue::CreateBooleanValue(enter));
}
inline bool NativeTrayHoverBounds(HWND hwnd,D2D1_RECT_F rect,float x,float y,float dpi,RECT &bounds,POINT &point){
    float s=dpi/96;POINT corners[2]{{std::lround(rect.left*s),std::lround(rect.top*s)},{std::lround(rect.right*s),std::lround(rect.bottom*s)}};
    point={std::lround(x*s),std::lround(y*s)};
    if(!ClientToScreen(hwnd,&corners[0])||!ClientToScreen(hwnd,&corners[1])||!ClientToScreen(hwnd,&point))return false;
    bounds={corners[0].x,corners[0].y,corners[1].x,corners[1].y};return !IsRectEmpty(&bounds);
}
inline void NativeBar::SendTrayHover(NativeTrayHover::Target const&t,bool enter){
    if(app.stopping)return;JsonObject command;Put(command,L"id",t.row);
    Put(command,L"verb",std::wstring(enter?L"tray-hover-enter":L"tray-hover-leave"));NativeTrayHoverFields(command,t,enter);
    JsonObject request;Put(request,L"op",std::wstring(L"shell-command"));
    Put(request,L"window",static_cast<double>(reinterpret_cast<UINT_PTR>(t.window)));request.Insert(L"command",command);
    app.Request(request); // Hover never increments inputEpoch or grants foreground.
}
inline void NativeBar::CancelTrayHover(){
    if(hwnd)KillTimer(hwnd,NativeTrayHover::Timer);trayHover.Cancel([this](auto const&t,bool enter){SendTrayHover(t,enter);});
}
inline void NativeBar::PointTrayHover(float x,float y){
    NativeTrayHover::Target next;
    int i=Hit(x,y);
    if(!edge&&visible&&!barDrag&&!menuOpen&&pointerKind==PT_MOUSE&&downId.empty()&&i>=0&&i<static_cast<int>(entries.size())&&i<static_cast<int>(rows.size())&&rows[i].enabled&&Str(entries[i],L"type")==L"Tray"){
        auto item=entries[i];next.window=hwnd;next.row=!Str(item,L"commandId").empty()?Str(item,L"commandId"):dock?Str(item,L"key"):rows[i].id;
        next.icon=Str(item,L"nativeTrayId");next.token=L"bar";next.version=static_cast<int>(Num(item,L"nativeTrayVersion",-1));
        auto r=rows[i].rect;r.left+=contentX;r.right+=contentX;r.top+=contentY;r.bottom+=contentY;
        if(!NativeTrayHoverBounds(hwnd,r,x,y,dpi,next.bounds,next.point))next={};
    }
    if(trayHover.Point(std::move(next),[this](auto const&t,bool enter){SendTrayHover(t,enter);})){
        if(!SetTimer(hwnd,NativeTrayHover::Timer,NativeTrayHover::Dwell,nullptr))CancelTrayHover();
    }else if(!trayHover.pending&&hwnd)KillTimer(hwnd,NativeTrayHover::Timer);
}
inline void NativeBar::TickTrayHover(){
    if(hwnd)KillTimer(hwnd,NativeTrayHover::Timer);
    POINT p{};if(!hwnd||!GetCursorPos(&p)||WindowFromPoint(p)!=hwnd){CancelTrayHover();return;}
    ScreenToClient(hwnd,&p);auto old=trayHover.pending;PointTrayHover(p.x*96/dpi,p.y*96/dpi);
    if(!old||!trayHover.pending.Same(old))return;
    trayHover.Enter([this](auto const&t,bool enter){SendTrayHover(t,enter);});
}
inline void NativeBar::ValidateTrayHover(){
    trayHover.Validate([this](auto const&t){
        if(!visible||edge||barDrag||menuOpen)return false;
        for(size_t i=0;i<entries.size()&&i<rows.size();++i)if((!Str(entries[i],L"commandId").empty()?Str(entries[i],L"commandId"):dock?Str(entries[i],L"key"):rows[i].id)==t.row)
            {
                auto r=rows[i].rect;r.left+=contentX;r.right+=contentX;r.top+=contentY;r.bottom+=contentY;RECT bounds{};POINT point{};
                return rows[i].enabled&&Str(entries[i],L"type")==L"Tray"&&Str(entries[i],L"nativeTrayId")==t.icon&&Num(entries[i],L"nativeTrayVersion",-1)==t.version&&
                    NativeTrayHoverBounds(hwnd,r,0,0,dpi,bounds,point)&&EqualRect(&bounds,&t.bounds);
            }
        return false;
    },[this](auto const&t,bool enter){SendTrayHover(t,enter);});
    if(!trayHover.pending&&hwnd)KillTimer(hwnd,NativeTrayHover::Timer);
}
inline void NativePopup::SendTrayHover(NativeTrayHover::Target const&t,bool enter){
    if(app.stopping)return;JsonObject result;Put(result,L"action",std::wstring(L"native-command"));Put(result,L"id",t.row);
    Put(result,L"button",enter?7:8);NativeTrayHoverFields(result,t,enter);
    JsonObject request;Put(request,L"op",std::wstring(L"popup-command"));Put(request,L"token",t.token);
    request.Insert(L"result",result);app.Request(request); // No input/activation grant.
}
inline void NativePopup::CancelTrayHover(){
    if(hwnd)KillTimer(hwnd,NativeTrayHover::Timer);trayHover.Cancel([this](auto const&t,bool enter){SendTrayHover(t,enter);});
}
inline void NativePopup::PointTrayHover(float x,float y){
    NativeTrayHover::Target next;int i=Hit(x,y);
    if(kind==L"@magic/system-tray"&&visible&&!opening&&!closing&&!dismissing&&!trayAnchorEditing&&!trayDragging&&pressedTray<0&&i>=0&&i<static_cast<int>(rows.size())&&rows[i].enabled&&rows[i].control==L"tray"){
        auto const&r=rows[i];
        for(auto const&v:Data().GetNamedArray(L"rows",JsonArray{})){auto item=v.GetObject();if(Str(item,L"id")!=r.id)continue;
            next.window=hwnd;next.row=r.id;next.icon=Str(item,L"nativeTrayId");next.token=token;next.version=static_cast<int>(Num(item,L"nativeTrayVersion",-1));
            auto b=r.rect;b.left+=contentX;b.right+=contentX;b.top+=contentY;b.bottom+=contentY;
            if(!NativeTrayHoverBounds(hwnd,b,x,y,dpi,next.bounds,next.point))next={};break;
        }
    }
    if(trayHover.Point(std::move(next),[this](auto const&t,bool enter){SendTrayHover(t,enter);})){
        if(!SetTimer(hwnd,NativeTrayHover::Timer,NativeTrayHover::Dwell,nullptr))CancelTrayHover();
    }else if(!trayHover.pending&&hwnd)KillTimer(hwnd,NativeTrayHover::Timer);
}
inline void NativePopup::TickTrayHover(){
    if(hwnd)KillTimer(hwnd,NativeTrayHover::Timer);
    POINT p{};if(!hwnd||!GetCursorPos(&p)||WindowFromPoint(p)!=hwnd){CancelTrayHover();return;}
    ScreenToClient(hwnd,&p);auto old=trayHover.pending;PointTrayHover(p.x*96/dpi,p.y*96/dpi);
    if(!old||!trayHover.pending.Same(old))return;
    trayHover.Enter([this](auto const&t,bool enter){SendTrayHover(t,enter);});
}
inline void NativePopup::ValidateTrayHover(){
    trayHover.Validate([this](auto const&t){
        if(kind!=L"@magic/system-tray"||token!=t.token||!visible||closing||dismissing||trayDragging||trayAnchorEditing)return false;
        for(auto const&v:Data().GetNamedArray(L"rows",JsonArray{})){auto item=v.GetObject();if(Str(item,L"id")==t.row)
            {
                auto row=std::find_if(rows.begin(),rows.end(),[&](auto const&r){return r.id==t.row;});if(row==rows.end()||!row->enabled||row->control!=L"tray")return false;
                auto r=row->rect;r.left+=contentX;r.right+=contentX;r.top+=contentY;r.bottom+=contentY;RECT bounds{};POINT point{};
                return Str(item,L"nativeTrayId")==t.icon&&Num(item,L"nativeTrayVersion",-1)==t.version&&
                    NativeTrayHoverBounds(hwnd,r,0,0,dpi,bounds,point)&&EqualRect(&bounds,&t.bounds);
            }}
        return false;
    },[this](auto const&t,bool enter){SendTrayHover(t,enter);});
    if(!trayHover.pending&&hwnd)KillTimer(hwnd,NativeTrayHover::Timer);
}
