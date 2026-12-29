#pragma once
namespace Nov10CloseFixture {
inline void Pump(unsigned ms){auto end=GetTickCount64()+ms;do{MSG msg{};while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}MsgWaitForMultipleObjectsEx(0,nullptr,2,QS_ALLINPUT,MWMO_INPUTAVAILABLE);}while(GetTickCount64()<end);}
inline void Foreground(HWND owned){
    // Test fixture only: temporarily share the foreground input queue to activate
    // our own child process without synthesizing Alt/clicks in another app.
    auto other=GetWindowThreadProcessId(GetForegroundWindow(),nullptr),current=GetCurrentThreadId();
    bool attached=other&&other!=current&&AttachThreadInput(current,other,TRUE);
    ShowWindow(owned,SW_RESTORE);SetForegroundWindow(owned);BringWindowToTop(owned);
    if(attached)AttachThreadInput(current,other,FALSE);
}
inline LRESULT CALLBACK TargetProc(HWND h,UINT m,WPARAM w,LPARAM l){
    if(m==WM_APP+84){Foreground(h);return GetForegroundWindow()==h;}
    if(m==WM_APP+81){SetWindowLongPtrW(h,GWLP_USERDATA,w);return 0;}
    if(m==WM_APP+82){
        if(w){SetWindowLongPtrW(h,GWL_STYLE,WS_POPUP|WS_THICKFRAME);RECT r{};GetClientRect(h,&r);
            auto button=CreateWindowExW(0,L"BUTTON",L"Close",WS_CHILD|WS_VISIBLE|BS_PUSHBUTTON,r.right-76,2,72,32,h,reinterpret_cast<HMENU>(11),GetModuleHandleW(nullptr),nullptr);SetPropW(h,L"OwnedClientClose",button);
        }else{if(auto button=GetPropW(h,L"OwnedClientClose")){DestroyWindow(static_cast<HWND>(button));RemovePropW(h,L"OwnedClientClose");}SetWindowLongPtrW(h,GWL_STYLE,WS_OVERLAPPEDWINDOW);}
        SetWindowPos(h,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_FRAMECHANGED);return 0;
    }
    if(m==WM_APP+83){if(auto button=GetPropW(h,L"OwnedClientClose"))SetWindowTextW(static_cast<HWND>(button),w?L"Close tab":L"Close");return 0;}
    if(m==WM_COMMAND&&LOWORD(w)==11){SendMessageW(h,WM_CLOSE,0,0);return 0;}
    if(m==WM_CLOSE){auto mode=GetWindowLongPtrW(h,GWLP_USERDATA);if(mode==1)return 0;if(mode==2){ShowWindow(h,SW_MINIMIZE);return 0;}if(mode==3){ShowWindow(h,SW_HIDE);return 0;}}
    if(m==WM_PAINT){PAINTSTRUCT ps{};auto dc=BeginPaint(h,&ps);RECT r{};GetClientRect(h,&r);auto brush=CreateSolidBrush(RGB(45,112,168));FillRect(dc,&r,brush);DeleteObject(brush);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,RGB(255,255,255));DrawTextW(dc,L"Magic · 关闭动画测试\n\n仅使用自有窗口和演示画面\n400 ms · 向中间收拢",-1,&r,DT_CENTER|DT_WORDBREAK);EndPaint(h,&ps);return 0;}
    if(m==WM_TIMER){DestroyWindow(h);return 0;}if(m==WM_DESTROY){PostQuitMessage(0);return 0;}return DefWindowProcW(h,m,w,l);
}
inline int Target(){WNDCLASSW wc{};wc.hInstance=GetModuleHandleW(nullptr);wc.lpfnWndProc=TargetProc;wc.lpszClassName=L"MagicOwnedCaptionCloseFixture";wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);RegisterClassW(&wc);
    HWND h=CreateWindowExW(0,wc.lpszClassName,L"Magic · owned close fixture",WS_OVERLAPPEDWINDOW,240,220,520,360,nullptr,nullptr,wc.hInstance,nullptr);if(!h)return 2;ShowWindow(h,SW_SHOW);ShowWindow(h,SW_RESTORE);SetForegroundWindow(h);UpdateWindow(h);SetTimer(h,1,30000,nullptr);MSG msg{};while(GetMessageW(&msg,nullptr,0,0)>0){TranslateMessage(&msg);DispatchMessageW(&msg);}return 0;}
inline thread_local NativeWindowClose::Controller *events=nullptr;
inline void CALLBACK Event(HWINEVENTHOOK,DWORD e,HWND h,LONG o,LONG c,DWORD,DWORD time){if(events)events->Event(e,h,o,c,time);}
inline COLORREF OwnedPixel(POINT p){auto dc=GetDC(nullptr);auto color=GetPixel(dc,p.x,p.y);ReleaseDC(nullptr,dc);return color;}
inline void OwnedPng(Graphics &g,std::filesystem::path const &path,HWND background,RECT r){
    POINT corner{r.left+2,r.top+2};
    if(GetAncestor(WindowFromPoint(corner),GA_ROOT)!=background)throw std::runtime_error("Owned animation backdrop obscured; screen capture skipped");
    UINT w=r.right-r.left,h=r.bottom-r.top;HDC screen=GetDC(nullptr),memory=CreateCompatibleDC(screen);void *pixels=nullptr;
    BITMAPINFO info{};info.bmiHeader={sizeof(BITMAPINFOHEADER),static_cast<LONG>(w),-static_cast<LONG>(h),1,32,BI_RGB,0,0,0,0,0};
    HBITMAP bitmap=CreateDIBSection(screen,&info,DIB_RGB_COLORS,&pixels,nullptr,0);auto old=SelectObject(memory,bitmap);
    struct Release{HDC screen,memory;HBITMAP bitmap;HGDIOBJ old;~Release(){SelectObject(memory,old);DeleteObject(bitmap);DeleteDC(memory);ReleaseDC(nullptr,screen);}} release{screen,memory,bitmap,old};
    if(!bitmap||!BitBlt(memory,0,0,w,h,screen,r.left,r.top,SRCCOPY|CAPTUREBLT))throw std::runtime_error("Owned screenshot failed");GdiFlush();
    auto bytes=static_cast<BYTE*>(pixels);for(size_t i=3;i<static_cast<size_t>(w)*h*4;i+=4)bytes[i]=255;
    com_ptr<IWICStream> stream;check_hresult(g.wic->CreateStream(stream.put()));check_hresult(stream->InitializeFromFilename(path.c_str(),GENERIC_WRITE));
    com_ptr<IWICBitmapEncoder> encoder;check_hresult(g.wic->CreateEncoder(GUID_ContainerFormatPng,nullptr,encoder.put()));check_hresult(encoder->Initialize(stream.get(),WICBitmapEncoderNoCache));
    com_ptr<IWICBitmapFrameEncode> image;check_hresult(encoder->CreateNewFrame(image.put(),nullptr));check_hresult(image->Initialize(nullptr));check_hresult(image->SetSize(w,h));WICPixelFormatGUID format=GUID_WICPixelFormat32bppBGRA;check_hresult(image->SetPixelFormat(&format));check_hresult(image->WritePixels(h,w*4,w*h*4,bytes));check_hresult(image->Commit());check_hresult(encoder->Commit());
}
inline int Check(std::wstring const &output){
    std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.preferences=JsonObject{};app.model.saverKnown=true;app.model.saverActive=false;
    int checks=0;auto check=[&](bool ok,char const *name){std::ofstream trace(std::filesystem::path(output)/L"progress.txt");trace<<checks<<" "<<name;if(!ok)throw std::runtime_error(name);++checks;};
    NativeWindowClose::Controller close(app,false);events=&close;std::vector<HWINEVENTHOOK> hooks;
    for(auto e:{EVENT_OBJECT_HIDE,EVENT_OBJECT_DESTROY,EVENT_OBJECT_SHOW,EVENT_SYSTEM_MINIMIZESTART,EVENT_SYSTEM_FOREGROUND,EVENT_OBJECT_LOCATIONCHANGE})hooks.push_back(SetWinEventHook(e,e,nullptr,Event,0,0,WINEVENT_OUTOFCONTEXT));
    struct Cleanup{std::vector<HWINEVENTHOOK> &hooks;~Cleanup(){events=nullptr;for(auto h:hooks)if(h)UnhookWinEvent(h);}} cleanup{hooks};
    auto backgroundBrush=CreateSolidBrush(RGB(24,42,64));WNDCLASSW backgroundClass{};backgroundClass.lpfnWndProc=DefWindowProcW;backgroundClass.hInstance=GetModuleHandleW(nullptr);backgroundClass.lpszClassName=L"MagicOwnedCloseBackdrop";backgroundClass.hbrBackground=backgroundBrush;RegisterClassW(&backgroundClass);
    HWND background=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,backgroundClass.lpszClassName,L"Owned animation background",WS_POPUP,232,212,536,376,nullptr,nullptr,backgroundClass.hInstance,nullptr);
    struct Background{HWND h;HBRUSH brush;~Background(){DestroyWindow(h);UnregisterClassW(L"MagicOwnedCloseBackdrop",GetModuleHandleW(nullptr));DeleteObject(brush);}} ownedBackground{background,backgroundBrush};
    check(background!=nullptr,"create-owned-backdrop");
    wchar_t path[32768];GetModuleFileNameW(nullptr,path,32768);auto command=L"\""+std::wstring(path)+L"\" --nov10-close-fixture";STARTUPINFOW startup{sizeof(startup)};startup.dwFlags=STARTF_USESHOWWINDOW;startup.wShowWindow=SW_HIDE;PROCESS_INFORMATION process{};
    check(CreateProcessW(path,command.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&startup,&process)!=FALSE,"start-owned-fixture");CloseHandle(process.hThread);
    HWND target=nullptr;struct Child{HANDLE process;HWND &window;~Child(){if(IsWindow(window)){SendMessageW(window,WM_APP+81,0,0);PostMessageW(window,WM_CLOSE,0,0);}WaitForSingleObject(process,1000);CloseHandle(process);}} child{process.hProcess,target};
    for(int i=0;i<200&&!target;i++){struct Find{DWORD pid;HWND hwnd;};Find find{process.dwProcessId,nullptr};EnumWindows([](HWND h,LPARAM v)->BOOL{auto &f=*reinterpret_cast<Find*>(v);DWORD pid=0;GetWindowThreadProcessId(h,&pid);wchar_t name[80];GetClassNameW(h,name,80);if(pid==f.pid&&std::wstring(name)==L"MagicOwnedCaptionCloseFixture"){f.hwnd=h;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&find));target=find.hwnd;Pump(10);}
    check(target!=nullptr,"find-owned-fixture");
    // Keep both owned windows above the current desktop. SWP_SHOWWINDOW also
    // avoids a hidden process startup flag overriding the backdrop's first show.
    UINT zFlags=SWP_NOACTIVATE|SWP_NOMOVE|SWP_NOSIZE;
    check(SetWindowPos(background,HWND_TOPMOST,0,0,0,0,zFlags|SWP_SHOWWINDOW)&&
        SetWindowPos(target,HWND_TOPMOST,0,0,0,0,zFlags),"isolate-fixture-from-desktop-z-order");
    UpdateWindow(background);
    SendMessageW(target,WM_APP+84,0,0);Foreground(target);
    check(SetWindowPos(background,target,0,0,0,0,zFlags),"place-owned-backdrop-directly-below-target");
    Pump(100);
    {std::ofstream diag(std::filesystem::path(output)/L"foreground.txt");wchar_t name[256]{};GetClassNameW(GetForegroundWindow(),name,256);diag<<"target="<<target<<" foreground="<<GetForegroundWindow()<<" class="<<to_string(name)<<" visible="<<IsWindowVisible(target)<<" iconic="<<IsIconic(target);}
    check(GetForegroundWindow()==target,"owned-fixture-foreground-required");
    RECT frame{};DwmGetWindowAttribute(target,DWMWA_EXTENDED_FRAME_BOUNDS,&frame,sizeof(frame));float dpi=GetDpiForWindow(target)/96.f;POINT point{frame.right-static_cast<LONG>(20*dpi),frame.top+static_cast<LONG>(15*dpi)};
    NativeWindowClose::Frame probe;probe.source=target;probe.down=point;
    bool recognized=NativeWindowClose::Probe(probe);
    if(!recognized){
        auto hitWindow=GetAncestor(WindowFromPoint(point),GA_ROOT);
        wchar_t hitClass[128]{};GetClassNameW(hitWindow,hitClass,128);
        DWORD_PTR hit=0;
        SendMessageTimeoutW(target,WM_NCHITTEST,0,MAKELPARAM(point.x,point.y),SMTO_ABORTIFHUNG,25,&hit);
        RECT safe=frame;
        std::ofstream diag(std::filesystem::path(output)/L"probe.txt");
        diag<<"point="<<point.x<<","<<point.y<<" hit="<<hit<<" hitClass="<<to_string(hitClass)
            <<" source="<<NativeWindowClose::Source(probe)<<" crop="<<NativeWindowClose::VisibleCrop(target,safe,true);
    }
    check(recognized,"real-cross-process-HTCLOSE-probe");probe.down={frame.right-static_cast<LONG>(110*dpi),point.y};check(!NativeWindowClose::Probe(probe),"minimize-caption-not-close");probe.down={frame.left+100,frame.top+100};check(!NativeWindowClose::Probe(probe),"client-click-not-close");
    size_t snapshotBytes=0;auto arm=[&](int mode,bool warm=false){
        SendMessageW(target,WM_APP+84,0,0);SendMessageW(target,WM_APP+81,mode,0);
        NativeWindowClose::Frame shown;shown.source=target;
        for(int attempt=0;attempt<20;++attempt){
            Pump(25);
            if(GetForegroundWindow()==target&&NativeWindowClose::Source(shown))break;
        }
        DwmFlush();
        if(warm)close.Move({point,GetTickCount(),false});else{close.BeforePress(point,GetTickCount());close.Down({point,GetTickCount(),true});}
        for(int i=0;i<150&&close.pending&&!close.pending->ready;i++)Pump(2);
        if(!close.pending||!close.pending->ready||!close.pending->valid){
            std::ofstream diag(std::filesystem::path(output)/L"arm.txt");
            shown.down=point;
            diag<<"mode="<<mode<<" warm="<<warm<<" pending="<<bool(close.pending)<<" foreground="
                <<(GetForegroundWindow()==target)<<" probe="<<NativeWindowClose::Probe(shown);
        }
        check(close.pending&&close.pending->ready&&close.pending->valid,"bounded-cross-process-frame-captured");snapshotBytes=close.pending->frame.pixels.size();check(snapshotBytes>0&&snapshotBytes<=NativeWindowClose::FrameLimit,"frame-budget");
        if(warm){check(!close.pending->suppressed,"hover-does-not-disable-DWM");close.BeforePress(point,GetTickCount());close.Down({point,GetTickCount(),true});}
        auto lease=close.BeforeRelease(point,GetTickCount());check(lease&&lease->suppressed,"per-window-DWM-suppressed-before-close-dispatch");close.Up({point,GetTickCount(),false,lease});};
    check(!NativeWindowClose::CloseIdentity(L"CloseTabButton",L"Close tab"),"tab-close-not-window-close");
    arm(1,true);auto canceled=close.pending;SendMessageW(target,WM_CLOSE,0,0);Pump(460);check(close.played==0&&!close.pending&&IsWindowVisible(target)&&!canceled->suppressed&&SUCCEEDED(canceled->restoreResult),"cancel-close-retains-window-restores-DWM-and-releases-frame");canceled.reset();
    arm(2);SendMessageW(target,WM_CLOSE,0,0);Pump(150);check(close.played==0&&!close.pending&&IsIconic(target),"close-to-minimize-does-not-fold");
    arm(3,true);close.Event(EVENT_SYSTEM_FOREGROUND,GetDesktopWindow(),OBJID_WINDOW,CHILDID_SELF,GetTickCount());check(close.pending!=nullptr,"foreground-before-hide-does-not-discard-confirmed-click");
    auto hidden=close.pending;SendMessageW(target,WM_CLOSE,0,0);Pump(35);check(close.played==1&&close.effect.surface,"real-hide-event-starts-close-effect");check(!hidden->suppressed,"hide-restores-surviving-HWND");hidden.reset();
    Foreground(background);
    close.Event(EVENT_SYSTEM_FOREGROUND,background,OBJID_WINDOW,CHILDID_SELF,GetTickCount());
    bool effectAbove=false;
    for(auto window=GetTopWindow(nullptr);window&&window!=background;window=GetWindow(window,GW_HWNDNEXT))
        if(window==close.effect.hwnd){effectAbove=true;break;}
    check(effectAbove,"close-effect-remains-above-overlapping-foreground-window");
    Pump(30);DwmFlush();
    POINT upper{(frame.left+frame.right)/2,frame.top+(frame.bottom-frame.top)/8};
    auto sampleWindow=GetAncestor(WindowFromPoint(upper),GA_ROOT);
    if(sampleWindow!=background&&sampleWindow!=close.effect.hwnd){
        wchar_t type[128]{};GetClassNameW(sampleWindow,type,128);
        std::ofstream diag(std::filesystem::path(output)/L"backdrop.txt");diag<<to_string(type);
    }
    check(sampleWindow==background||sampleWindow==close.effect.hwnd,"owned-backdrop-behind-close-effect");
    auto upperColor=OwnedPixel(upper);
    for(int attempt=0;attempt<8&&upperColor!=RGB(24,42,64);++attempt){Pump(16);DwmFlush();upperColor=OwnedPixel(upper);}
    {std::ofstream sample(std::filesystem::path(output)/L"overlap-pixel.txt");sample<<static_cast<unsigned>(GetRValue(upperColor))<<","<<static_cast<unsigned>(GetGValue(upperColor))<<","<<static_cast<unsigned>(GetBValue(upperColor));}
    check(close.effect.hwnd&&!IsWindowVisible(target)&&upperColor==RGB(24,42,64),
        "the backdrop is visible outside the shrinking layer while the old window stays hidden");
    OwnedPng(app.graphics,std::filesystem::path(output)/L"close-early.png",background,frame);Pump(60);OwnedPng(app.graphics,std::filesystem::path(output)/L"close-middle.png",background,frame);
    Pump(460);check(!close.effect.surface&&!close.effect.hwnd,"timer-releases-hide-effect");
    // Control replay: reproduce the old missing-suppression path using only the
    // owned source and backdrop. Production TryStart never permits this path.
    arm(3,true);auto control=close.pending;close.Reset();SendMessageW(target,WM_CLOSE,0,0);
    NativeWindowClose::Effect oldOverlay;oldOverlay.Start(app.graphics,control->frame);Pump(65);DwmFlush();auto controlColor=OwnedPixel(upper);
    OwnedPng(app.graphics,std::filesystem::path(output)/L"old-overlap-control.png",background,frame);Pump(460);oldOverlay.Reset();control.reset();
    {std::ofstream sample(std::filesystem::path(output)/L"control-pixel.txt");sample<<static_cast<unsigned>(GetRValue(controlColor))<<","<<static_cast<unsigned>(GetGValue(controlColor))<<","<<static_cast<unsigned>(GetBValue(controlColor));}
    // No hover and no wait: this must remain the normal close path, never start
    // an overlay after the source's own transition has already begun.
    Foreground(target);Pump(120);close.BeforePress(point,GetTickCount());
    auto early=close.BeforeRelease(point,GetTickCount());check(!early,"unprepared-instant-click-is-not-suppressed");close.Down({point,GetTickCount(),true});close.Up({point,GetTickCount(),false,early});SendMessageW(target,WM_CLOSE,0,0);Pump(460);check(close.played==1&&!close.pending&&!close.armed.load(),"late-capture-does-not-replay-or-retain-snapshot");
    // A client-drawn caption whose button has a real UIA Close identity.
    Foreground(target);SendMessageW(target,WM_APP+82,1,0);Pump(120);
    auto button=GetDlgItem(target,11);RECT br{};GetWindowRect(button,&br);point={(br.left+br.right)/2,(br.top+br.bottom)/2};DWORD_PTR hit=0;SendMessageTimeoutW(target,WM_NCHITTEST,0,MAKELPARAM(point.x,point.y),SMTO_ABORTIFHUNG,25,&hit);check(hit==HTCLIENT,"owned-custom-caption-returns-HTCLIENT");
    arm(3,true);check(close.pending->frame.accessibleButton,"UIA-client-caption-close-recognized");SendMessageW(target,WM_CLOSE,0,0);Pump(35);check(close.played==2&&close.effect.surface,"accessible-caption-close-animates");Pump(460);
    Foreground(target);SendMessageW(target,WM_APP+83,1,0);Pump(300);close.Move({point,GetTickCount(),false});for(int i=0;i<150&&close.pending&&!close.pending->ready;i++)Pump(2);Pump(10);check(!close.pending&&!close.armed.load(),"client-tab-close-name-rejected");SendMessageW(target,WM_APP+83,0,0);
    arm(0);SendMessageW(target,WM_CLOSE,0,0);Pump(35);check(close.played==3&&close.effect.surface&&!IsWindow(target),"real-destroy-event-starts-close-effect");Pump(460);check(!close.effect.surface&&!close.effect.hwnd&&!close.pending&&!close.armed.load(),"timer-releases-destroy-effect");
    // Install and remove the real passive hook on its own message thread. No
    // synthesized mouse event or click is sent to the user's applications.
    {NativeWindowClose::Controller observer(app,true);check(observer.hook!=nullptr,"passive-mouse-hook-installed");}
    JsonObject report;report.Insert(L"allPass",JsonValue::CreateBooleanValue(true));report.Insert(L"oldOverlapReproduced",JsonValue::CreateBooleanValue(controlColor!=RGB(24,42,64)));Put(report,L"checks",checks);Put(report,L"snapshotBytes",static_cast<double>(snapshotBytes));Put(report,L"effects",close.played);Put(report,L"preparedFrames",close.prepared.load());Put(report,L"maxReleaseGateUs",static_cast<double>(close.maxReleaseUs.load()));Put(report,L"notReadyAtRelease",close.notReadyAtRelease.load());Put(report,L"scope",std::wstring(L"Owned separate-process Win32 and UIA client-caption windows, prewarmed immediate clicks, per-window DWM calls before close dispatch, actual hide/destroy/minimize WinEvents and compositor cleanup. Button observations are fixture-fed; physical input and third-party acceptance remain manual."));std::ofstream file(std::filesystem::path(output)/L"report.json");file<<to_string(report.Stringify());return 0;
}
}
