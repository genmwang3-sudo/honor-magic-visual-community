#pragma once
// Reuse the existing tooltip painter/contours. The OLE target supplies the
// negotiated operation; this surface never decides file operations or takes input.
inline LRESULT CALLBACK NativeFileDropHintProc(HWND window,UINT message,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR){
    if(message==WM_NCHITTEST)return HTTRANSPARENT;
    if(message==WM_MOUSEACTIVATE)return MA_NOACTIVATE;
    if(message==WM_NCDESTROY)RemoveWindowSubclass(window,NativeFileDropHintProc,id);
    return DefSubclassProc(window,message,w,l);
}
inline void Window::HideFileDropHint(){
    if(fileDropHint){fileDropHint->Hide(false);if(!NativeRenderScope::busy)fileDropHint.reset();}
    fileDropHintText.clear();fileDropHintEffect=0;
}
inline void Window::ShowFileDropHint(POINTL point,DWORD effect,std::wstring text){
    if(!effect||text.empty()||!app.graphicsReady||!app.model.desktopRuntime||app.stopping||!hwnd||sessionPaused||!IsWindowVisible(hwnd)){HideFileDropHint();return;}
    for(auto &c:text)if(c<32||c==127)c=L' ';
    if(text.size()>220)text.resize(220);
    std::wstring prefix=effect==DROPEFFECT_COPY?L"＋ ":effect==DROPEFFECT_MOVE?L"→ ":effect==DROPEFFECT_LINK?L"↗ ":L"";
    text=prefix+text;
    const int gapX=std::max(12,static_cast<int>(16*dpi/96)),gapY=std::max(18,static_cast<int>(22*dpi/96));
    int x=point.x+gapX,y=point.y+gapY;
    bool changed=!fileDropHint||!fileDropHint->visible||text!=fileDropHintText||effect!=fileDropHintEffect;
    if(changed){
        JsonObject packet,payload,data,position;
        Put(packet,L"kind",std::wstring(L"@magic/bar-tooltip"));Put(packet,L"token",std::wstring(L"local-file-drop-feedback"));
        Put(position,L"x",x);Put(position,L"y",y);payload.Insert(L"desiredPosition",position);
        Put(payload,L"alignX",std::wstring(L"Start"));Put(payload,L"alignY",std::wstring(L"Start"));
        Put(data,L"text",text);data.Insert(L"dark",JsonValue::CreateBooleanValue(Preview70Theme::systemDark));data.Insert(L"rows",JsonArray{});
        packet.Insert(L"payload",payload);packet.Insert(L"data",data);packet.Insert(L"account",JsonObject{});
        if(!fileDropHint)fileDropHint=std::make_unique<NativePopup>(app);
        if(fileDropHint->visible)fileDropHint->Update(packet);else fileDropHint->Show(packet);
        fileDropHintText=std::move(text);fileDropHintEffect=effect;
        if(fileDropHint->hwnd){
            SetWindowSubclass(fileDropHint->hwnd,NativeFileDropHintProc,0x4d434448,0);
            SetWindowLongPtrW(fileDropHint->hwnd,GWL_EXSTYLE,GetWindowLongPtrW(fileDropHint->hwnd,GWL_EXSTYLE)|WS_EX_NOACTIVATE|WS_EX_TRANSPARENT);
        }
    }
    if(!fileDropHint||!fileDropHint->hwnd)return;
    RECT bounds{};if(!GetWindowRect(fileDropHint->hwnd,&bounds))return;
    MONITORINFO monitor{sizeof(monitor)};
    if(GetMonitorInfoW(MonitorFromPoint({point.x,point.y},MONITOR_DEFAULTTONEAREST),&monitor)){
        int w=bounds.right-bounds.left,h=bounds.bottom-bounds.top;
        if(x+w>monitor.rcWork.right)x=point.x-gapX-w;
        if(y+h>monitor.rcWork.bottom)y=point.y-gapY-h;
        x=std::clamp<LONG>(x,monitor.rcWork.left,std::max<LONG>(monitor.rcWork.left,monitor.rcWork.right-w));
        y=std::clamp<LONG>(y,monitor.rcWork.top,std::max<LONG>(monitor.rcWork.top,monitor.rcWork.bottom-h));
    }
    if(bounds.left!=x||bounds.top!=y)SetWindowPos(fileDropHint->hwnd,HWND_TOPMOST,x,y,0,0,SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER);
}
