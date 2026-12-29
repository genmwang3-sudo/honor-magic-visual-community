#include "protocol.h"
#include <dwmapi.h>
namespace {
constexpr wchar_t ConsentProperty[]=L"Magic.WindowMotion.R1.AllowSystemManaged";
constexpr UINT_PTR ConsentValue=0x31524d57;
LRESULT CALLBACK Proc(HWND window,UINT message,WPARAM w,LPARAM l){
    if(message==WM_CREATE){
        BOOL systemManaged=FALSE;
        // This own target explicitly starts with the set-only attribute FALSE.
        // Third-party windows do not gain this experimental consent implicitly.
        if(SUCCEEDED(DwmSetWindowAttribute(window,DWMWA_TRANSITIONS_FORCEDISABLED,&systemManaged,sizeof(systemManaged))))
            SetPropW(window,ConsentProperty,reinterpret_cast<HANDLE>(ConsentValue));
        return 0;
    }
    if(message==WM_PAINT||message==WM_PRINTCLIENT){
        PAINTSTRUCT paint{};auto dc=message==WM_PAINT?BeginPaint(window,&paint):reinterpret_cast<HDC>(w);
        RECT client{};GetClientRect(window,&client);auto middle=(client.left+client.right)/2;
        RECT a{client.left,client.top,middle,client.bottom},b{middle,client.top,client.right,client.bottom};
        auto blue=CreateSolidBrush(RGB(30,100,210)),orange=CreateSolidBrush(RGB(210,80,40));
        FillRect(dc,&a,blue);FillRect(dc,&b,orange);DeleteObject(blue);DeleteObject(orange);
        SetBkMode(dc,TRANSPARENT);SetTextColor(dc,RGB(255,255,255));
        RECT text=client;InflateRect(&text,-24,-24);
        DrawTextW(dc,L"Magic r1 自有验收窗口\n\n使用标题栏最小化，再从 Dock 还原。\n关闭窗口即可结束本次目标进程。",-1,&text,DT_LEFT|DT_TOP|DT_WORDBREAK);
        if(message==WM_PAINT)EndPaint(window,&paint);return 0;
    }
    if(message==WM_DESTROY){PostQuitMessage(0);return 0;}
    return DefWindowProcW(window,message,w,l);
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int){
    WNDCLASSW wc{};wc.hInstance=instance;wc.lpfnWndProc=Proc;wc.lpszClassName=L"MagicMotionR1OwnedAcceptance";
    wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);wc.hbrBackground=reinterpret_cast<HBRUSH>(COLOR_WINDOW+1);RegisterClassW(&wc);
    auto window=CreateWindowExW(WS_EX_APPWINDOW,wc.lpszClassName,L"Magic r1 自有窗口动画验收目标",WS_OVERLAPPEDWINDOW,CW_USEDEFAULT,CW_USEDEFAULT,720,460,nullptr,nullptr,instance,nullptr);
    if(!window)return 1;ShowWindow(window,SW_SHOWNORMAL);UpdateWindow(window);
    MSG message{};while(GetMessageW(&message,nullptr,0,0)>0){TranslateMessage(&message);DispatchMessageW(&message);}return 0;
}
