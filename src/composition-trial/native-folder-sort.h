#pragma once
// Shared menu projection only. Ordering, metadata and group geometry belong to
// the existing backend and the folder layout pipeline.
namespace NativeFolderSort {
struct Header {
    D2D1_RECT_F title,sort,close;
    explicit Header(D2D1_RECT_F r):title{r.left+24,r.top+22,std::max(r.left+24,r.right-102),r.top+50},
        sort{r.right-92,r.top+20,r.right-62,r.top+50},close{r.right-54,r.top+20,r.right-24,r.top+50}{}
};
struct Snapshot {
    std::wstring board,folder,key,mode,lastMode,groupBy;
    long long revision=0;bool descending=false,enabled=true;
};
inline Snapshot Capture(std::wstring const &board,Tile const &tile,long long revision,bool enabled=true){
    return {board,tile.folder,tile.key,tile.folderSortMode,tile.folderSortLastMode,tile.folderGroupBy,revision,tile.folderSortDescending,enabled};
}
inline JsonObject Row(std::wstring const &id,std::wstring const &label,bool enabled,bool checked=false,std::wstring const &control=L"",std::wstring const &icon=L""){
    JsonObject row;Put(row,L"id",id);Put(row,L"label",label);Put(row,L"control",control);Put(row,L"detail",icon);
    row.Insert(L"enabled",JsonValue::CreateBooleanValue(enabled));row.Insert(L"checked",JsonValue::CreateBooleanValue(checked));return row;
}
inline JsonArray Options(Snapshot const &s){
    JsonArray rows;
    for(auto const &[mode,label]:std::vector<std::pair<std::wstring,std::wstring>>{{L"name",L"名称"},{L"modified",L"修改日期"},{L"type",L"类型"},{L"size",L"大小"}})
        rows.Append(Row(L"folder-sort-mode:"+mode,label,s.enabled,s.mode==mode,L"radio"));
    rows.Append(Row(L"folder-sort-direction-divider",L"",false,false,L"separator"));
    rows.Append(Row(L"folder-sort-ascending",L"递增",s.enabled,s.mode!=L"custom"&&!s.descending,L"radio"));
    rows.Append(Row(L"folder-sort-descending",L"递减",s.enabled,s.mode!=L"custom"&&s.descending,L"radio"));
    rows.Append(Row(L"folder-sort-manual-divider",L"",false,false,L"separator"));
    rows.Append(Row(L"folder-sort-mode:custom",L"手动排序",s.enabled,s.mode==L"custom",L"radio"));
    JsonArray groups;for(auto const &[group,label]:std::vector<std::pair<std::wstring,std::wstring>>{{L"none",L"无"},{L"type",L"类型"},{L"modified",L"修改日期"}})
        groups.Append(Row(L"folder-sort-group:"+group,label,s.enabled,s.groupBy==group,L"radio"));
    auto grouping=Row(L"folder-sort-group",L"分组依据",s.enabled,false,L"submenu",L"layout-list");grouping.Insert(L"children",groups);rows.Append(grouping);return rows;
}
inline JsonObject Entry(Snapshot const &s){auto row=Row(L"folder-sort",L"排序方式",s.enabled,false,L"submenu",L"sort");row.Insert(L"children",Options(s));return row;}
inline bool Leaf(std::wstring const &id){return id.starts_with(L"folder-sort-mode:")||id.starts_with(L"folder-sort-group:")||id==L"folder-sort-ascending"||id==L"folder-sort-descending";}
inline bool Command(Snapshot const &s,std::wstring const &id,JsonObject const &request){
    if(!s.enabled||s.board.empty()||s.folder.empty())return false;
    auto mode=s.mode,group=s.groupBy;bool descending=s.descending;
    if(id.starts_with(L"folder-sort-mode:")){
        mode=id.substr(17);if(mode!=L"custom"&&mode!=L"name"&&mode!=L"modified"&&mode!=L"type"&&mode!=L"size")return false;
    }else if(id==L"folder-sort-ascending"||id==L"folder-sort-descending"){
        descending=id==L"folder-sort-descending";if(mode==L"custom")mode=s.lastMode;
    }else if(id.starts_with(L"folder-sort-group:")){
        group=id.substr(18);if(group!=L"none"&&group!=L"type"&&group!=L"modified")return false;
    }else return false;
    Put(request,L"op",std::wstring(L"folder-sort"));Put(request,L"board",s.board);Put(request,L"folder",s.folder);
    Put(request,L"menuRevision",static_cast<double>(s.revision));Put(request,L"mode",mode);Put(request,L"groupBy",group);request.Insert(L"descending",JsonValue::CreateBooleanValue(descending));return true;
}
}
