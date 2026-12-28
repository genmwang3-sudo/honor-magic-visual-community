#pragma once
#include "native-folder-drop-policy.h"
inline void NativeOleFailure(App &,wchar_t const *,HRESULT) noexcept;

inline DWORD NativeFolderTransferEffect(Window const &window,std::wstring const &folder,DWORD keys,DWORD offered){
    auto board=window.app.model.Find(window.boardId);if(!board)return DROPEFFECT_NONE;
    auto target=std::find_if(board->tiles.begin(),board->tiles.end(),[&](auto const &t){return t.folder==folder;});
    return target==board->tiles.end()?DROPEFFECT_NONE:NativeFolderDrop::Effect(keys,offered,target->hasSourceShortcut);
}
inline bool NativeFolderReorderContext(Window const &window,JsonObject const &drag,std::wstring const &folder){
    return window.FolderDropOpen()&&!folder.empty()&&window.folderId==folder&&
        Str(drag,L"board")==window.boardId&&Str(drag,L"folder")==folder;
}
inline DWORD NativeFolderDragEffect(Window const &window,JsonObject const &drag,std::wstring const &folder,DWORD keys,DWORD offered){
    // Inside the same collection, moving means ordering even when its source
    // was opened through a shortcut. Explicit copy remains a file transfer.
    return NativeFolderReorderContext(window,drag,folder)?NativeFolderDrop::Effect(keys,offered,false):
        NativeFolderTransferEffect(window,folder,keys,offered);
}
inline bool NativeOrdinaryDragFiles(Window const &window,JsonObject const &drag){
    auto board=window.app.model.Find(Str(drag,L"board"));if(!board)return false;
    auto entries=&board->tiles;auto folder=Str(drag,L"folder");
    if(!folder.empty()){auto parent=std::find_if(entries->begin(),entries->end(),[&](auto const &t){return t.folder==folder;});if(parent==entries->end())return false;entries=&parent->items;}
    auto keys=drag.GetNamedArray(L"keys",JsonArray{});if(!keys.Size())return false;
    for(auto const &key:keys){
        if(key.ValueType()!=JsonValueType::String)return false;auto id=std::wstring(key.GetString());
        auto item=std::find_if(entries->begin(),entries->end(),[&](auto const &t){return t.key==id;});
        if(!id.starts_with(L"item:")||item==entries->end()||item->card||item->isVirtual||!item->folder.empty()||item->target.empty())return false;
    }
    return true;
}
inline std::wstring NativeDropDescriptionText(DROPDESCRIPTION const &description){
    auto length=[](wchar_t const *s){auto end=std::wmemchr(s,0,MAX_PATH);return end?static_cast<size_t>(end-s):size_t(0);};
    std::wstring text(description.szMessage,length(description.szMessage)),insert(description.szInsert,length(description.szInsert));
    for(size_t p=0;(p=text.find(L"%1",p))!=std::wstring::npos;p+=insert.size())text.replace(p,2,insert);
    return text;
}
inline void NativeSetDropDescription(IDataObject *data,DWORD effect,std::wstring const &target){
    if(!data)return;DROPDESCRIPTION value{};value.type=effect==DROPEFFECT_COPY?DROPIMAGE_COPY:effect==DROPEFFECT_MOVE?DROPIMAGE_MOVE:DROPIMAGE_INVALID;
    if(effect){wcsncpy_s(value.szMessage,effect==DROPEFFECT_COPY?L"复制到 %1":L"移动到 %1",_TRUNCATE);wcsncpy_s(value.szInsert,target.c_str(),_TRUNCATE);}
    auto memory=GlobalAlloc(GMEM_MOVEABLE,sizeof(value));if(!memory)return;auto bytes=GlobalLock(memory);if(!bytes){GlobalFree(memory);return;}memcpy(bytes,&value,sizeof(value));GlobalUnlock(memory);
    FORMATETC format{static_cast<CLIPFORMAT>(RegisterClipboardFormatW(CFSTR_DROPDESCRIPTION)),nullptr,DVASPECT_CONTENT,-1,TYMED_HGLOBAL};
    STGMEDIUM medium{};medium.tymed=TYMED_HGLOBAL;medium.hGlobal=memory;
    if(FAILED(data->SetData(&format,&medium,TRUE)))ReleaseStgMedium(&medium);
}
inline void NativeShowDropHint(Window &window,POINTL point,DWORD effect,std::wstring text) noexcept {
    try{window.ShowFileDropHint(point,effect,std::move(text));}
    catch(...){try{window.HideFileDropHint();}catch(...){}NativeOleFailure(window.app,L"drop-hint",E_FAIL);}
}
