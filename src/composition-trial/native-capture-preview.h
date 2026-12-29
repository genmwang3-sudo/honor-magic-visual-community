#pragma once
#include "trial-ole.h"
#include "native-capture-render.h"

inline std::wstring NativeCaptureCurrentPath(JsonObject const &capture)
{
    auto path=Str(capture,L"path");
    if(path.size()<4||path[1]!=L':'||path[2]!=L'\\')return {};
    WIN32_FILE_ATTRIBUTE_DATA file{};
    constexpr DWORD unavailable=FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_OFFLINE|FILE_ATTRIBUTE_REPARSE_POINT;
    if(!GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&file)||(file.dwFileAttributes&unavailable))return {};
    auto join=[](DWORD low,DWORD high){return (static_cast<ULONGLONG>(high)<<32)|low;};
    if(std::to_wstring(join(file.ftLastWriteTime.dwLowDateTime,file.ftLastWriteTime.dwHighDateTime))!=Str(capture,L"fileTime")||
        std::to_wstring(join(file.nFileSizeLow,file.nFileSizeHigh))!=Str(capture,L"length"))return {};
    return path;
}

inline com_ptr<IDataObject> NativeCaptureFileData(std::wstring const &path)
{
    com_ptr<IShellItem> item;
    com_ptr<IDataObject> data;
    if(!path.empty()&&SUCCEEDED(SHCreateItemFromParsingName(path.c_str(),nullptr,IID_PPV_ARGS(item.put()))))
        item->BindToHandler(nullptr,BHID_DataObject,IID_PPV_ARGS(data.put()));
    return data;
}

inline void NativePopup::AddCapturePreview(std::wstring const &id,JsonObject const &capture,D2D1_RECT_F bounds,bool offscreen)
{
    auto key=L"capture:"+id;
    if(!captureImages.values.contains(key))
        captureImages.Load(app.graphics,key,Str(capture,L"png"),true,128);
    // One request per visible capture per popup token. No disk access, timer
    // or request is issued by painting or for offscreen rows.
    if(kind==L"@magic/notifications"&&!offscreen&&!captureImages.values.contains(key)&&
        !Str(capture,L"path").empty()&&capturePreviewRequests.size()<32&&capturePreviewRequests.insert(id).second){
        JsonObject request;Put(request,L"op",std::wstring(L"popup-icons"));Put(request,L"token",token);
        JsonArray keys;keys.Append(JsonValue::CreateStringValue(L"capture-preview:"+id));request.Insert(L"keys",keys);app.Request(request);
    }
    PopupRow row;
    row.id=row.key=key;
    row.handle=id;
    row.label=Bool(capture,L"video")?Ui(L"复制录屏文件",L"Copy screen recording"):Ui(L"复制截图",L"Copy screenshot");
    row.action=L"native-command";
    row.control=L"capture-preview";
    row.rect=bounds;
    row.offscreen=offscreen;
    row.active=Bool(capture,L"video");
    rows.push_back(std::move(row));
}

inline void NativePopup::ReadNotificationCaptures()
{
    if(capturePreviewToken!=token){capturePreviewRequests.clear();capturePreviewToken=token;}
    captureNoticeRows.clear();
    for(auto const &value:Data().GetNamedArray(L"rows",JsonArray{})){
        auto meta=value.GetObject();
        auto capture=meta.GetNamedObject(L"capture",JsonObject{});
        auto id=Str(meta,L"id");
        if(id.starts_with(L"notification:")&&!Str(capture,L"path").empty())
            captureNoticeRows.emplace(std::move(id),std::move(capture));
    }
    std::erase_if(capturePreviewRequests,[&](auto const &id){return !captureNoticeRows.contains(L"notification:"+id);});
}

inline void NativePopup::LayoutNotificationCaptures()
{
    std::set<std::wstring> offered;
    for(auto const &[id,capture]:captureNoticeRows){
        auto row=std::find_if(rows.begin(),rows.end(),[&](PopupRow const &item){return item.id==id;});
        if(row==rows.end())continue;
        auto bounds=NativeCaptureBounds(row->rect);
        if(NotificationDrawer())if(auto box=notificationPreviewRects.find(id);box!=notificationPreviewRects.end())bounds=box->second;
        auto noticeId=id.substr(std::size(L"notification:")-1);
        auto dismiss=std::find_if(rows.begin(),rows.end(),[&](PopupRow const &item){return item.id==L"dismiss:"+noticeId;});
        if(dismiss!=rows.end()&&!NotificationDrawer()){
            float actionWidth=dismiss->rect.right-dismiss->rect.left;
            dismiss->rect.right=bounds.left-NativePanelLayout::NestedGap+(NativePanelIcons::ActionSize-NativePanelIcons::Size)/2;
            dismiss->rect.left=dismiss->rect.right-actionWidth;
        }
        AddCapturePreview(noticeId,capture,bounds,row->offscreen);
        offered.insert(rows.back().id);
    }
    for(auto item=captureImages.values.begin();item!=captureImages.values.end();){
        auto old=item++;
        if(!offered.contains(old->first))captureImages.Erase(old->first);
    }
}

inline bool NativePopup::CapturePreviewPointer(UINT message,WPARAM keys,LPARAM point)
{
    if(!Flyout()&&kind!=L"@magic/notifications")return false;
    bool pressed=!capturePressed.empty();
    if(pressed&&(message==WM_CAPTURECHANGED||message==WM_CANCELMODE||(message==WM_KEYDOWN&&keys==VK_ESCAPE))){
        capturePressed.clear();
        if(message!=WM_CAPTURECHANGED&&GetCapture()==hwnd)ReleaseCapture();
        if(Flyout()&&visible&&!dismissing)SetTimer(hwnd,84,1800,nullptr);
        return true;
    }
    if(message!=WM_LBUTTONDOWN&&(!pressed||(message!=WM_MOUSEMOVE&&message!=WM_LBUTTONUP)))return false;
    POINT p{GET_X_LPARAM(point),GET_Y_LPARAM(point)};
    int index=Hit(p.x*96/dpi,p.y*96/dpi);
    if(message==WM_LBUTTONDOWN){
        if(index<0||rows[index].control!=L"capture-preview")return false;
        capturePressed=rows[index].id;
        capturePressPoint=p;
        app.inputEpoch++;
        if(Flyout())KillTimer(hwnd,84);
        SetCapture(hwnd);
        return true;
    }
    if(message==WM_LBUTTONUP){
        auto key=std::move(capturePressed);
        capturePressed.clear();
        if(GetCapture()==hwnd)ReleaseCapture();
        if(index>=0&&rows[index].id==key)Activate(index);
        else if(Flyout())SetTimer(hwnd,84,1800,nullptr);
        return true;
    }
    if(std::abs(p.x-capturePressPoint.x)<GetSystemMetricsForDpi(SM_CXDRAG,static_cast<UINT>(dpi))&&
        std::abs(p.y-capturePressPoint.y)<GetSystemMetricsForDpi(SM_CYDRAG,static_cast<UINT>(dpi)))return true;
    auto key=std::move(capturePressed);
    capturePressed.clear();
    if(GetCapture()==hwnd)ReleaseCapture();
    auto pressedRow=std::find_if(rows.begin(),rows.end(),[&](PopupRow const &row){return row.id==key;});
    if(pressedRow==rows.end())return true;
    auto capture=Flyout()?Data().GetNamedObject(L"capture",JsonObject{}):JsonObject{};
    if(!Flyout()){
        auto meta=captureNoticeRows.find(L"notification:"+pressedRow->handle);
        if(meta==captureNoticeRows.end())return true;
        capture=meta->second;
    }
    auto data=NativeCaptureFileData(NativeCaptureCurrentPath(capture));
    if(!data){
        if(Flyout())SetTimer(hwnd,84,1800,nullptr);
        return true;
    }
    if(Flyout())Hide(false);
    com_ptr<TrialData> source;
    source.attach(new TrialData(JsonObject{},{}));
    DWORD effect=DROPEFFECT_NONE;
    DoDragDrop(data.get(),source.get(),DROPEFFECT_COPY,&effect);
    return true;
}

inline void NativePopup::UpdateCapturePreview(JsonObject const &message)
{
    if(!Flyout()||!visible||dismissing||Str(message,L"id")!=Str(Data(),L"notificationId")||
        Data().HasKey(L"capture"))return;
    auto capture=message.GetNamedObject(L"capture",JsonObject{});
    if(Str(capture,L"path").empty())return;
    Data().Insert(L"capture",capture);
    ResizeFlyout();
}
