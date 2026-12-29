#pragma once
// Uses the existing native transient cascade. No independent HWND, renderer,
// timer or system state is owned by this feature.
namespace NativeHotspotMenu {
inline bool Opens(bool center,bool editing,std::wstring_view module,bool active){
    return center&&!editing&&module==L"center.mobile-hotspot"&&active;
}
template<class Popup> void Show(Popup& popup,int index) {
    if(!popup.ControlCenterHome()||popup.ControlCenterEditing()||popup.quickDevices||
       index<0||index>=static_cast<int>(popup.rows.size()))return;
    auto const row=popup.rows[index];
    if(row.control!=L"center-tile"||!row.enabled||row.offscreen||!Opens(true,false,row.handle,row.active))return;
    JsonObject offered{nullptr};
    for(auto const& value:popup.Data().GetNamedArray(L"rows",JsonArray{})){
        auto item=value.GetObject();if(Str(item,L"id")==row.id){offered=item;break;}
    }
    if(!offered)return;
    JsonArray choices;
    auto add=[&](std::wstring const& id,std::wstring const& label,std::wstring const& icon,bool disabled){
        JsonObject value;Put(value,L"id",id);Put(value,L"label",label);Put(value,L"detail",icon);
        value.Insert(L"disabled",JsonValue::CreateBooleanValue(disabled));choices.Append(value);
    };
    add(L"refresh",popup.Ui(L"刷新",L"Refresh"),L"refresh-cw",Bool(offered,L"hotspotReading"));
    add(L"stop",popup.Ui(L"关闭",L"Turn off"),L"power",!Bool(offered,L"hotspotCanDisable"));
    add(L"settings",popup.Ui(L"Windows 设置",L"Windows Settings"),L"settings",false);
    auto bounds=row.rect;
    POINT point{static_cast<LONG>((popup.contentX+bounds.left)*popup.dpi/96),
                static_cast<LONG>((popup.contentY+bounds.bottom)*popup.dpi/96)};
    if(!ClientToScreen(popup.hwnd,&point))return;
    auto owner=popup.life;auto token=popup.token;auto key=row.id;
    auto &menus=Menus(popup.app);
    menus.Begin(point,L"desktop",[owner,token,key](size_t,std::wstring const& command){
        if(!owner||!owner->owner)return;auto &current=*owner->owner;
        if(!current.visible||current.dismissing||current.token!=token||!current.ControlCenterHome()||current.ControlCenterEditing()||current.quickDevices)return;
        current.CloseAppMenu();
        auto found=std::find_if(current.rows.begin(),current.rows.end(),[&](auto const& value){return value.id==key;});
        if(found==current.rows.end()||found->handle!=L"center.mobile-hotspot"||found->offscreen)return;
        JsonObject latest{nullptr};
        for(auto const& value:current.Data().GetNamedArray(L"rows",JsonArray{})){
            auto item=value.GetObject();if(Str(item,L"id")==key){latest=item;break;}
        }
        if(!latest||(command!=L"refresh"&&command!=L"stop"&&command!=L"settings"))return;
        if(command==L"settings"&&(!found->enabled||!found->active))return;
        if(command==L"stop"&&(!found->enabled||!found->active||!Bool(latest,L"hotspotCanDisable")))return;
        if(command==L"refresh"&&Bool(latest,L"hotspotReading"))return;
        SetForegroundWindow(current.hwnd);
        current.Command(*found,-1,0,command);
    },[owner,token](){
        if(!owner||!owner->owner)return;auto &current=*owner->owner;
        if(current.token!=token)return;current.contextMenuOpen=false;
        if(!current.visible||current.dismissing)return;
        auto active=GetForegroundWindow();
        if(current.app.menus&&current.app.menus->Family(active))SetForegroundWindow(current.hwnd);
        else if(active!=current.hwnd&&!IsChild(current.hwnd,active)&&!current.InputFamily(active))current.Hide();
    });
    popup.contextMenuOpen=true;menus.Show(0,choices);
}
}
