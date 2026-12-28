#pragma once

inline D2D1_RECT_F NativePopup::CenterRemoveRect(D2D1_RECT_F r)
{
    return {r.right-26,r.top+2,r.right-2,r.top+26};
}

inline std::vector<int> NativePopup::CenterRows(bool catalog,bool preview) const
{
    std::vector<int> result;
    std::wstring_view control=catalog?L"center-catalog":L"center-tile";
    for(int i=0;i<static_cast<int>(rows.size());++i)
        if(rows[i].control==control)result.push_back(i);
    if(!preview||!centerDrag||centerDrag->catalog!=catalog||!centerDrag->moving)return result;

    auto order=NativeTrayOrder::Build(static_cast<int>(result.size()),centerDrag->from,centerDrag->to);
    if(order.empty())return result;
    for(auto &item:order)item=result[item];
    return order;
}

inline int NativePopup::CenterTileHit(float x,float y) const
{
    int index=Hit(x,y);
    if(index<0)return -1;
    auto const &row=rows[index];
    return row.control==L"center-tile"||row.control==L"center-catalog"?index:-1;
}

inline bool NativePopup::PressCenter(float x,float y)
{
    if(centerDrag)return true;
    int index=CenterTileHit(x,y);
    if(index<0)return false;
    auto const &row=rows[index];
    bool catalog=row.control==L"center-catalog";
    auto order=CenterRows(catalog,false);
    int from=static_cast<int>(std::find(order.begin(),order.end(),index)-order.begin());
    float2 point{x-contentX,y-contentY};
    centerDrag.emplace();
    centerDrag->module=row.handle;
    centerDrag->from=centerDrag->to=from;
    centerDrag->catalog=catalog;
    centerDrag->remove=ControlCenterEditing()&&!catalog&&Inside(CenterRemoveRect(row.rect),point.x,point.y);
    centerDrag->press=centerDrag->pointer=point;
    centerDrag->grab={point.x-row.rect.left,point.y-row.rect.top};
    if(row.enabled)focus=index;
    SetCapture(hwnd);
    return true;
}

inline D2D1_RECT_F NativePopup::CenterFloatingBounds(D2D1_RECT_F tile)const
{
    auto const &drag=*centerDrag;
    auto body=MaterialBounds();
    float w=tile.right-tile.left,h=tile.bottom-tile.top;
    float x=std::clamp(drag.pointer.x-drag.grab.x,body.left,std::max(body.left,body.right-w));
    float y=std::clamp(drag.pointer.y-drag.grab.y,body.top,std::max(body.top,body.bottom-h));
    return {x,y,x+w,y+h};
}

inline void NativePopup::ReleaseCenterMotion(bool keepFloating)
{
    auto &drag=*centerDrag;
    if(drag.shiftLayer&&drag.shiftLayer.Parent())drag.shiftLayer.Parent().Children().Remove(drag.shiftLayer);
    for(auto const &[id,shift]:drag.shifts)drag.motionBytes-=shift.bytes;
    drag.shiftLayer=nullptr;
    drag.shifts.clear();
    drag.previousSlots.clear();
    if(!keepFloating){
        if(drag.floating&&drag.floating.Parent())drag.floating.Parent().Children().Remove(drag.floating);
        drag.floating=nullptr;
        drag.motionBytes=0;
    }
}

inline void NativePopup::SyncCenterMotion()
{
    auto &drag=*centerDrag;
    if(!drag.moving||!popupRoot)return;
    if(!NativeMotion(app.model)||drag.rasterUnavailable){ReleaseCenterMotion();return;}
    auto &g=app.graphics;
    float scale=dpi/96;
    auto tile=[&](int index,bool floating)->NativeCenterDrag::Shift{
        auto r=rows[index].rect;
        float w=r.right-r.left,h=r.bottom-r.top;
        if(w<=0||h<=0)return {};
        float2 pixels{std::ceil(w*scale),std::ceil(h*scale)};
        size_t bytes=static_cast<size_t>(pixels.x)*static_cast<size_t>(pixels.y)*4;
        if(bytes>NativeCenterDrag::MotionBudget-drag.motionBytes)return {};
        auto surface=NativeAppsPanel::Surface(g,pixels);
        NativeAppsPanel::DrawSurface(surface,dpi,{},[&](auto canvas){
            NativePaint p(canvas,g,dark);
            PaintCenterTile(p,index,{0,0,w,h},floating,false);
        });
        auto result=g.compositor.CreateSpriteVisual();result.Size(pixels);
        result.Brush(g.compositor.CreateSurfaceBrush(surface));
        drag.motionBytes+=bytes;
        return {result,{},bytes};
    };
    auto position=[&](D2D1_RECT_F const &bounds){return float3{(bounds.left+contentX)*scale,(bounds.top+contentY)*scale,0};};
    try{
        if(!drag.waiting)for(int i=0;i<static_cast<int>(rows.size());++i)if(rows[i].handle==drag.module){
            if(!drag.floating){
                drag.floating=tile(i,true).visual;
                if(drag.floating)popupRoot.Children().InsertAtTop(drag.floating);
            }
            if(drag.floating)drag.floating.Offset(position(CenterFloatingBounds(rows[i].rect)));
            break;
        }
        if(drag.previousSlots.empty())return;
        for(int i : CenterRows(drag.catalog,false)){
            auto const &r=rows[i];
            auto prior=drag.previousSlots.find(r.id);
            if(r.handle==drag.module||prior==drag.previousSlots.end())continue;
            auto found=drag.shifts.find(r.id);
            if(found==drag.shifts.end()){
                auto before=prior->second;
                if(NativeAppsPanel::SameRect(before,r.rect))continue;
                if(r.offscreen&&(before.bottom<=functionalTop||before.top>=functionalBottom))continue;
                auto sprite=tile(i,false);
                if(!sprite.visual)continue;
                if(!drag.shiftLayer){
                    drag.shiftLayer=g.compositor.CreateContainerVisual();
                    drag.shiftLayer.Size({(width+contentX)*scale,(height+contentY)*scale});
                    auto clip=g.compositor.CreateInsetClip();
                    clip.LeftInset((14+contentX)*scale);clip.RightInset(14*scale);
                    clip.TopInset((functionalTop+contentY)*scale);clip.BottomInset((height-functionalBottom)*scale);
                    drag.shiftLayer.Clip(clip);
                    if(drag.floating)popupRoot.Children().InsertBelow(drag.shiftLayer,drag.floating);
                    else popupRoot.Children().InsertAtTop(drag.shiftLayer);
                }
                sprite.destination=before;
                sprite.visual.Offset(position(before));
                drag.shiftLayer.Children().InsertAtTop(sprite.visual);
                found=drag.shifts.emplace(r.id,std::move(sprite)).first;
            }
            auto &shift=found->second;
            if(!NativeAppsPanel::SameRect(shift.destination,r.rect)){
                NativeTrayOrder::AnimateSlot(g.compositor,shift.visual,position(r.rect));
                shift.destination=r.rect;
            }
        }
        drag.previousSlots.clear();
    }catch(hresult_error const &){
        ReleaseCenterMotion();
        drag.rasterUnavailable=true;
    }
}

inline void NativePopup::MoveCenter(float x,float y)
{
    if(!centerDrag||centerDrag->remove||centerDrag->waiting)return;
    auto &drag=*centerDrag;
    float2 point{x-contentX,y-contentY};
    if(!drag.moving&&std::abs(point.x-drag.press.x)<6&&std::abs(point.y-drag.press.y)<6)return;
    auto order=CenterRows(drag.catalog,true);
    if(order.empty())return;
    auto const first=!drag.moving;
    drag.moving=true;
    drag.pointer=point;
    if(first){
        hover=-1;
        interactionVisual.Release(popupRoot);
        if(tooltip)SendMessageW(tooltip,TTM_POP,0,0);
    }
    std::vector<PopupRow> slots;
    slots.reserve(order.size());
    for(auto i:order){
        PopupRow row;
        row.rect=rows[i].rect;
        slots.push_back(std::move(row));
    }
    int slot=NativeTrayOrder::Nearest(slots,point.x,std::clamp(point.y,functionalTop,functionalBottom));
    bool reordered=slot>=0&&slot!=drag.to;
    if(reordered){
        if(NativeMotion(app.model)&&!drag.rasterUnavailable)
            for(int index:order)drag.previousSlots.try_emplace(rows[index].id,rows[index].rect);
        drag.to=slot;
        BuildRows();
    }
    if(!centerDrag)return;
    auto &current=*centerDrag;
    const int maximum=static_cast<int>(std::ceil(functionalOverflow/56));
    int edge=point.y<functionalTop+24&&point.y>=functionalTop-10&&scroll>0?-1:
        point.y>functionalBottom-24&&point.y<=functionalBottom+10&&scroll<maximum?1:0;
    if(point.x<14||point.x>width-14)edge=0;
    if(edge!=current.edge){
        current.edge=edge;
        if(edge)SetTimer(hwnd,CenterDragTimer,88,nullptr);
        else KillTimer(hwnd,CenterDragTimer);
    }
    if(current.floating&&!NativeRenderScope::busy){
        auto dragged=std::find_if(rows.begin(),rows.end(),[&](auto const &row){return row.handle==current.module;});
        if(dragged!=rows.end()){
            auto bounds=CenterFloatingBounds(dragged->rect);
            current.floating.Offset({(bounds.left+contentX)*dpi/96,(bounds.top+contentY)*dpi/96,0});
        }
    }
    if(first||reordered||!current.floating||NativeRenderScope::busy)InvalidateRect(hwnd,nullptr,FALSE);
}

inline void NativePopup::ChangeCenter(std::wstring_view change,std::wstring const &module,
    std::wstring const &destination,bool after)
{
    if(module.empty()||!ControlCenterHome()||!visible||dismissing)return;
    JsonObject result,request;
    Put(result,L"action",std::wstring(L"native-command"));
    Put(result,L"id",std::wstring(L"center:layout"));
    Put(result,L"change",std::wstring(change));
    Put(result,L"module",module);
    Put(result,L"destination",destination);
    result.Insert(L"after",JsonValue::CreateBooleanValue(after));
    Put(request,L"op",std::wstring(L"popup-command"));
    Put(request,L"token",token);
    request.Insert(L"result",result);
    app.Request(request);
}

inline bool NativePopup::ReleaseCenter(float x,float y)
{
    if(!centerDrag)return false;
    if(centerDrag->waiting)return true;
    MoveCenter(x,y);
    if(!centerDrag)return true;
    auto &drag=*centerDrag;
    bool moving=drag.moving, remove=drag.remove, catalog=drag.catalog;
    auto source=drag.module;
    if(moving&&Inside({14,functionalTop,width-14,functionalBottom},x-contentX,y-contentY)&&drag.to!=drag.from){
        auto order=CenterRows(catalog,false);
        if(drag.to>=0&&drag.to<static_cast<int>(order.size())){
            auto destination=rows[order[drag.to]].handle;
            drag.waiting=true;
            drag.edge=0;
            drag.settleAt=drag.shifts.empty()&&drag.previousSlots.empty()?0:GetTickCount64()+NativeTrayOrder::SlotMotionMs;
            if(drag.floating)drag.floating.IsVisible(false);
            if(GetCapture()==hwnd)ReleaseCapture();
            ChangeCenter(catalog?L"move-catalog":L"move-placed",source,destination,drag.to>drag.from);
            if(!SetTimer(hwnd,CenterDragTimer,360,nullptr))CancelCenter();
            else InvalidateRect(hwnd,nullptr,FALSE);
            return true;
        }
    }
    CancelCenter(moving);
    int index=CenterTileHit(x,y);
    if(moving||index<0||rows[index].handle!=source)return true;
    if(remove){
        if(Inside(CenterRemoveRect(rows[index].rect),x-contentX,y-contentY))
            ChangeCenter(L"remove",source);
    }else if(catalog||!ControlCenterEditing())
        Activate(index);
    return true;
}

inline void NativePopup::CancelCenter(bool redraw,bool flush)
{
    if(!centerDrag)return;
    auto deferred=centerDrag->deferred;
    ReleaseCenterMotion();
    centerDrag.reset();
    if(hwnd){
        KillTimer(hwnd,CenterDragTimer);
        if(GetCapture()==hwnd)ReleaseCapture();
    }
    if(!visible||dismissing)return;
    if(flush&&deferred)Update(deferred);
    else if(redraw){BuildRows();Draw();}
}

inline bool NativePopup::DeferCenterUpdate(JsonObject const &value)
{
    auto incoming=value.GetNamedObject(L"data");
    if(!Bool(incoming,L"nativeControlCenter")||Bool(incoming,L"centerEditing")!=ControlCenterEditing()){
        CancelCenter(false,false);
        return false;
    }
    auto const &drag=*centerDrag;
    std::wstring_view control=drag.catalog?L"center-catalog":L"center-tile";
    auto order=CenterRows(drag.catalog,false);
    size_t i=0;
    for(auto const &node:incoming.GetNamedArray(L"rows",JsonArray{})){
        auto row=node.GetObject();
        if(Str(row,L"control")!=control)continue;
        if(i==order.size()||Str(row,L"centerModule")!=rows[order[i]].handle){
            auto now=GetTickCount64();
            if(drag.waiting&&now<drag.settleAt&&SetTimer(hwnd,CenterDragTimer,static_cast<UINT>(drag.settleAt-now),nullptr)){
                centerDrag->deferred=value;
                return true;
            }
            CancelCenter(false,false);
            return false;
        }
        ++i;
    }
    if(i!=order.size()){
        CancelCenter(false,false);
        return false;
    }
    centerDrag->deferred=value;
    return true;
}

inline void NativePopup::TickCenterDrag()
{
    if(!centerDrag){KillTimer(hwnd,CenterDragTimer);return;}
    if(centerDrag->waiting){CancelCenter();return;}
    if(!centerDrag->edge)return;
    int next=std::clamp(scroll+centerDrag->edge,0,static_cast<int>(std::ceil(functionalOverflow/56)));
    if(next==scroll){centerDrag->edge=0;KillTimer(hwnd,CenterDragTimer);return;}
    auto point=centerDrag->pointer;
    ReleaseCenterMotion(true);
    scroll=next;
    BuildRows();
    MoveCenter(point.x+contentX,point.y+contentY);
}
