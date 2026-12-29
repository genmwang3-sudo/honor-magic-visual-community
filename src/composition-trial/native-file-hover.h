#pragma once
inline std::wstring NativeHandoffHoverSize(double bytes){
    auto value=std::max(0.,bytes);std::array<wchar_t const*,5> units{L"B",L"KB",L"MB",L"GB",L"TB"};size_t unit=0;while(value>=1024&&unit+1<units.size()){value/=1024;++unit;}
    wchar_t text[64]{};swprintf_s(text,unit?L"%.2f %s":L"%.0f %s",value,units[unit]);return text;
}
inline std::wstring NativeHandoffHoverIdentity(JsonObject const &node){JsonObject identity;for(auto key:{L"path",L"name",L"kind",L"ext"})Put(identity,key,Str(node,key));Put(identity,L"bytes",Num(node,L"bytes"));return std::wstring(identity.Stringify());}
// Only the one hovered layout member is read. No directory scan or hover cache.
inline void Window::HideFileHover(bool releaseLayout){
    if(hwnd)KillTimer(hwnd,111);++fileHoverEpoch;fileHoverWaiting=false;fileHoverKey.clear();fileHoverIdentity.clear();fileHoverIndex=-1;if(releaseLayout){handoffHoverLayout=nullptr;handoffHoverMarkers.clear();handoffHoverKey.clear();}if(fileTooltip)fileTooltip->Hide(false);
}
inline void Window::ValidateFileHover(){
    if(fileHoverIndex<0||fileHoverKey.empty())return;
    auto tile=Find(fileHoverKey);auto flow=tile&&tile->card&&Str(tile->card,L"type")==L"system.handoff"?NativeHandoffView(*this,*tile).GetNamedArray(L"flow",JsonArray{}):JsonArray{};
    if(fileHoverIndex>=static_cast<int>(flow.Size())||fileHoverIdentity!=NativeHandoffHoverIdentity(flow.GetAt(fileHoverIndex).GetObject()))HideFileHover(true);
}
inline void Window::FileHover(float x,float y){
    if(!app.model.desktopRuntime||pressed||dragging||marquee||GridEditing()||renaming||closing||selected.size()>1){HideFileHover();return;}
    auto key=Hit(x,y);auto tile=Find(key);int attachment=-1;
    if(tile&&tile->card&&Str(tile->card,L"type")==L"system.handoff")attachment=HandoffAttachmentHit(*tile,x,y);
    else if(!tile||!key.starts_with(L"item:")||tile->card||!tile->folder.empty()){HideFileHover();return;}
    if(tile&&tile->card&&attachment<0){HideFileHover();return;}
    if(key==fileHoverKey&&attachment==fileHoverIndex)return;HideFileHover();fileHoverKey=key;fileHoverIndex=attachment;
    if(attachment>=0){auto flow=NativeHandoffView(*this,*tile).GetNamedArray(L"flow",JsonArray{});if(attachment>=static_cast<int>(flow.Size())){HideFileHover();return;}fileHoverIdentity=NativeHandoffHoverIdentity(flow.GetAt(attachment).GetObject());}
    fileHoverWaiting=true;SetTimer(hwnd,111,attachment>=0?110:550,nullptr);
}
inline void Window::ShowFileHover(){
    KillTimer(hwnd,111);ValidateFileHover();if(!fileHoverWaiting||fileHoverKey.empty()||pressed||dragging||renaming||marquee||!IsWindowVisible(hwnd))return;
    fileHoverWaiting=false;auto key=fileHoverKey;auto epoch=fileHoverEpoch;auto attachment=fileHoverIndex;auto state=providerState;std::wstring identity;JsonObject pending;
    if(attachment>=0)if(auto tile=Find(key);tile&&tile->card){auto flow=NativeHandoffView(*this,*tile).GetNamedArray(L"flow",JsonArray{});if(attachment<static_cast<int>(flow.Size())){auto node=flow.GetAt(attachment).GetObject();identity=NativeHandoffHoverIdentity(node);Put(pending,L"name",Str(node,L"name"));Put(pending,L"modified",NativeHandoffHoverSize(Num(node,L"bytes"))+L" · 正在读取预览…");FileHoverInfo(key,epoch,attachment,identity,pending);}}
    JsonObject request;Put(request,L"op",std::wstring(attachment>=0?L"handoff-info":L"file-info"));if(attachment>=0)Put(request,L"index",attachment);Put(request,L"board",boardId);Put(request,L"key",key);if(!folderId.empty())Put(request,L"folder",folderId);
    app.Request(request,[state,key,epoch,attachment,identity,pending](JsonObject const &response){
        auto window=Live(state);if(!window)return;
        if(Bool(response,L"ok"))window->FileHoverInfo(key,epoch,attachment,identity,response.GetNamedObject(L"result"));
        else if(attachment>=0&&!Str(pending,L"name").empty()){JsonObject fallback;Put(fallback,L"name",Str(pending,L"name"));Put(fallback,L"modified",L"预览暂不可用");window->FileHoverInfo(key,epoch,attachment,identity,fallback);}
    });
}
inline void Window::FileHoverInfo(std::wstring const &key,uint64_t epoch,int attachment,std::wstring const &identity,JsonObject const &info){
        if(fileHoverKey!=key||fileHoverEpoch!=epoch||fileHoverIndex!=attachment||pressed||dragging||renaming||marquee||closing||sessionPaused||GridEditing()||!IsWindowVisible(hwnd))return;
        if(attachment>=0){auto tile=Find(key);auto flow=tile&&tile->card?NativeHandoffView(*this,*tile).GetNamedArray(L"flow",JsonArray{}):JsonArray{};if(attachment>=static_cast<int>(flow.Size())||identity!=NativeHandoffHoverIdentity(flow.GetAt(attachment).GetObject())){HideFileHover();return;}}
        POINT cursor{};if(!fileHoverCursor(&cursor)||!ScreenToClient(hwnd,&cursor))return;float x=cursor.x*96/dpi,y=cursor.y*96/dpi;if(Hit(x,y)!=key)return;
        if(attachment>=0){auto tile=Find(key);if(!tile||HandoffAttachmentHit(*tile,x,y)!=attachment)return;}
        auto text=Str(info,L"name")+L"\n"+(attachment>=0?L"":L"最后修改时间：")+Str(info,L"modified");if(text.size()>1024)return;
        auto r=attachment>=0?handoffHoverBounds:Bounds(key);float scale=dpi/96;POINT origin{};ClientToScreen(hwnd,&origin);
        RECT icon{origin.x+static_cast<LONG>(r.left*scale),origin.y+static_cast<LONG>(r.top*scale),origin.x+static_cast<LONG>(r.right*scale),origin.y+static_cast<LONG>(r.bottom*scale)};
        JsonObject packet,payload,data,position;Put(packet,L"kind",std::wstring(L"@magic/bar-tooltip"));Put(packet,L"token",std::wstring(L"local-file-tooltip"));Put(position,L"x",icon.left);Put(position,L"y",icon.bottom+6);payload.Insert(L"desiredPosition",position);Put(payload,L"alignX",std::wstring(L"Start"));Put(payload,L"alignY",std::wstring(L"Start"));
        Put(data,L"text",text);if(attachment>=0)Put(data,L"previewPng",Str(info,L"png"));data.Insert(L"dark",JsonValue::CreateBooleanValue(Preview70Theme::systemDark));data.Insert(L"rows",JsonArray{});packet.Insert(L"payload",payload);packet.Insert(L"data",data);packet.Insert(L"account",JsonObject{});
        if(!fileTooltip)fileTooltip=std::make_unique<NativePopup>(app);fileTooltip->Show(packet);
        RECT tip{},overlap{};GetWindowRect(fileTooltip->hwnd,&tip);MONITORINFO monitor{sizeof(monitor)};GetMonitorInfoW(MonitorFromRect(&icon,MONITOR_DEFAULTTONEAREST),&monitor);
        if(IntersectRect(&overlap,&tip,&icon)){
            int w=tip.right-tip.left,h=tip.bottom-tip.top,x=tip.left,y=tip.top;
            if(icon.top-h-6>=monitor.rcWork.top)y=icon.top-h-6;
            else if(icon.right+w+6<=monitor.rcWork.right)x=icon.right+6;
            else if(icon.left-w-6>=monitor.rcWork.left)x=icon.left-w-6;
            else {fileTooltip->Hide(false);return;}
            SetWindowPos(fileTooltip->hwnd,HWND_TOPMOST,x,y,w,h,SWP_NOACTIVATE);
        }
}

inline size_t Window::AdditionalSurfaceBytes()const{
    size_t result=cardBackdropBytes+cardContentMotion.bytes+desktopNameBytes+pageCueBytes+(folderResize&&folderResize->scene?folderResize->scene->bytes:0)+(folderStyleScene?folderStyleScene->bytes:0)+(fileTooltip?fileTooltip->surfaceBytes+fileTooltip->glassSheet.bytes:0)+(fileDropHint?fileDropHint->surfaceBytes+fileDropHint->glassSheet.bytes:0);for(auto const &[_,v]:mediaTitles)result+=v.bytes;return result;
}
