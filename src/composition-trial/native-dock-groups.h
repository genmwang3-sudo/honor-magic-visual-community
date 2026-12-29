#pragma once
// Visual grouping never rewrites the saved section/module/manual-separator order.
namespace NativeDockGroups {
inline constexpr auto Separator=L"@automatic:running";
struct PinChange{std::wstring id;bool pinned;};
inline bool PinSide(float center,float boundary,bool current){
    constexpr float hysteresis=6.f;
    if(center<boundary-hysteresis)return true;
    if(center>boundary+hysteresis)return false;
    return current;
}
inline bool FixedEndControl(JsonObject const &item){
    auto module=Str(item,L"nativeModule"),type=Str(item,L"type");
    return module==L"magic.recycle"||module==L"magic.tray"||module==L"magic.dock-pin"||type==L"Uac";
}
inline JsonObject Project(JsonObject const &source,JsonObject const &settings,std::wstring const &monitor,bool primary,bool line,bool pinDrag=false){
    if(Bool(source,L"groupedRunningApps"))return source;
    JsonObject result;result.Insert(L"groupedRunningApps",JsonValue::CreateBooleanValue(true));
    std::vector<JsonObject> groups[3],running;
    wchar_t const *names[]={L"left",L"center",L"right"};
    for(int s=0;s<3;++s)for(auto const &value:source.GetNamedArray(names[s],JsonArray{})){
        auto item=value.GetObject();
        if(Str(item,L"type")==L"AppOrFile"){
            bool pinned=Bool(item,L"pinned"),hasWindows=false;
            for(auto const &window:item.GetNamedArray(L"windows",JsonArray{}))
                if(Str(settings,L"temporalItemsVisibility")!=L"OnMonitor"||Str(window.GetObject(),L"monitor")==monitor){hasWindows=true;break;}
            if(!hasWindows&&(!pinned||(!primary&&Str(settings,L"pinnedItemsVisibility")==L"WhenPrimary")))continue;
            if(!pinned){running.push_back(item);continue;}
        }
        groups[s].push_back(item);
    }
    int lastGroup=-1;size_t lastIndex=0;
    for(int s=0;s<3;++s){
        auto &group=groups[s];
        auto controls=std::find_if(group.begin(),group.end(),FixedEndControl);
        // Old layouts can contain applications inserted after the utilities.
        // Move those apps to the app side while keeping the saved sections and
        // order of all controls and separators.
        std::stable_partition(controls,group.end(),[](auto const &row){return Str(row,L"type")==L"AppOrFile";});
        for(size_t i=0;i<group.size();++i)if(Str(group[i],L"type")==L"AppOrFile"){lastGroup=s;lastIndex=i+1;}
    }
    int target=lastGroup<0?1:lastGroup;size_t at=lastGroup<0?groups[target].size():lastIndex;
    // The trailing controls are an anchor for the running group. Changing the
    // final pinned app must not move the group across any of these controls.
    for(int s=2;s>=0;--s){
        size_t end=groups[s].size(),start=end;
        while(start>0&&FixedEndControl(groups[s][start-1]))--start;
        if(start!=end){target=s;at=start;}
        if(start>0)break;
    }
    if((lastGroup>=0&&!running.empty())||(line&&pinDrag)){
        JsonObject marker;Put(marker,L"id",std::wstring(Separator));Put(marker,L"key",std::wstring(Separator));Put(marker,L"type",std::wstring(L"Separator"));
        marker.Insert(L"automaticRunningSeparator",JsonValue::CreateBooleanValue(true));marker.Insert(L"separatorVisible",JsonValue::CreateBooleanValue(line));
        groups[target].insert(groups[target].begin()+at++,marker);
    }
    groups[target].insert(groups[target].begin()+at,running.begin(),running.end());
    for(int s=0;s<3;++s){JsonArray rows;for(auto const &item:groups[s])rows.Append(item);result.Insert(names[s],rows);}
    return result;
}
}
