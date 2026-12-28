#pragma once
#include "native-toolbar-background.h"
#include "native-contrast-policy.h"
// Read only two text-free scanlines INSIDE the rendered toolbar, not the
// wallpaper/theme guess. 512 pixels / 2 KiB, never persisted or transmitted.
// A low-rate visible-only sample also covers video/page changes without a
// foreground event. No frame capture, compositor rebuild or per-frame timer.
struct NativeToolbarContrast : NativeContrastPolicy {
    static constexpr UINT_PTR Timer=107;
    static constexpr UINT Interval=1000,Columns=256;
    std::array<double,Columns> luminance{};
    bool available=false;
    bool Sample(HWND window,float dpi){
        RECT rect{};if(!window||!IsWindowVisible(window)||!GetClientRect(window,&rect)||rect.right<8||rect.bottom<8)return false;
        POINT origin{};if(!ClientToScreen(window,&origin))return false;
        HDC screen=GetDC(nullptr);if(!screen)return false;
        bool ok=SamplePixels(screen,rect,origin,dpi);
        ReleaseDC(nullptr,screen);return ok;
    }
    bool SamplePixels(HDC screen,RECT rect,POINT origin,float dpi){
        int inset=std::clamp(static_cast<int>(std::lround(3*dpi/96)),2,static_cast<int>((rect.bottom-1)/2));
        HDC memory=CreateCompatibleDC(screen);
        BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=Columns;info.bmiHeader.biHeight=-2;info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;
        void *pixels=nullptr;HBITMAP bitmap=memory?CreateDIBSection(screen,&info,DIB_RGB_COLORS,&pixels,nullptr,0):nullptr;
        bool ok=false;
        if(bitmap){auto old=SelectObject(memory,bitmap);SetStretchBltMode(memory,COLORONCOLOR);
            ok=StretchBlt(memory,0,0,Columns,1,screen,origin.x,origin.y+inset,rect.right,1,SRCCOPY|CAPTUREBLT)&&
                StretchBlt(memory,0,1,Columns,1,screen,origin.x,origin.y+rect.bottom-inset-1,rect.right,1,SRCCOPY|CAPTUREBLT);
            GdiFlush();
            if(ok){auto data=static_cast<BYTE const *>(pixels);for(UINT x=0;x<Columns;++x){double total=0;for(UINT y=0;y<2;++y){auto p=data+(y*Columns+x)*4;total+=Luminance(p[2],p[1],p[0]);}luminance[x]=total/2;}available=true;}
            SelectObject(memory,old);DeleteObject(bitmap);
        }
        if(memory)DeleteDC(memory);return ok;
    }
    double At(D2D1_RECT_F row,float width)const{
        if(width<=0)return .5;double sum=0;
        for(int i=0;i<5;++i){float x=row.left+(row.right-row.left)*(i+.5f)/5;sum+=luminance[std::clamp(static_cast<int>(x/width*Columns),0,static_cast<int>(Columns)-1)];}
        return sum/5;
    }
};

#include "native-dock-contrast.h"

// GDI readback can wait for DWM. Keep it off the input/render thread, with at
// most two callbacks across all monitors and one outstanding job per bar.
struct NativeToolbarContrastWork {
    static constexpr UINT Message=WM_APP+148;
    inline static std::atomic<unsigned> pending{0};
    struct State {
        HWND window{}, sampleWindow{};
        float dpi=96;
        RECT bounds{};
        bool readInk=true,dock=false,vertical=false;
        std::optional<RECT> strip;
        NativeToolbarContrast result;
        NativeDockContrast dockResult;
        NativeToolbarBackground::Capture background;
        ULONGLONG requestedAt=0;
        std::atomic<bool> cancelled{false},ready{false};
    };
    enum class Coverage { Clear, Obscured, HostEffect };
    static Coverage CheckCoverage(HWND window,RECT const &strip,DWORD hostPid=0){
        if(!window)return Coverage::Clear;
        if(!IsWindowVisible(window)||IsIconic(window))return Coverage::Obscured;
        struct Probe{HWND window;RECT strip;DWORD hostPid;Coverage result=Coverage::Obscured;};
        Probe coverage{window,strip,hostPid};
        EnumWindows([](HWND candidate,LPARAM context)->BOOL{
            auto &query=*reinterpret_cast<Probe *>(context);
            if(candidate==query.window){query.result=Coverage::Clear;return FALSE;}
            RECT bounds{},overlap{};
            if(!IsWindowVisible(candidate)||IsIconic(candidate)||!GetWindowRect(candidate,&bounds)||
               !IntersectRect(&overlap,&bounds,&query.strip))return TRUE;
            DWORD cloaked=0;
            if(SUCCEEDED(DwmGetWindowAttribute(candidate,DWMWA_CLOAKED,&cloaked,sizeof(cloaked)))&&cloaked)return TRUE;
            RECT visible{};
            if(SUCCEEDED(DwmGetWindowAttribute(candidate,DWMWA_EXTENDED_FRAME_BOUNDS,&visible,sizeof(visible)))&&
               !IntersectRect(&overlap,&visible,&query.strip))return TRUE;
            // Click-through host effects still appear in EnumWindows and can
            // paint into the sampled pixels. Never read through a live effect.
            if(query.hostPid){
                DWORD pid=0;GetWindowThreadProcessId(candidate,&pid);
                constexpr LONG_PTR mask=WS_EX_LAYERED|WS_EX_NOACTIVATE|WS_EX_TRANSPARENT|WS_EX_TOOLWINDOW;
                if(pid==query.hostPid&&(GetWindowLongPtrW(candidate,GWL_EXSTYLE)&mask)==mask)
                    query.result=Coverage::HostEffect;
            }
            return FALSE;
        },reinterpret_cast<LPARAM>(&coverage));
        return coverage.result;
    }
    static bool OnSampleWindow(HWND window,RECT const &strip){
        return CheckCoverage(window,strip)==Coverage::Clear;
    }
    static std::shared_ptr<State> Queue(HWND window,float dpi,bool readInk=true,
                                        std::optional<RECT> strip={},NativeToolbarBackground::Capture const &background={},
                                        HWND sampleWindow=nullptr,bool dock=false,bool vertical=false){
        if(!readInk&&!strip)return {};
        unsigned count=pending.load();do{if(count>=2)return {};}while(!pending.compare_exchange_weak(count,count+1));
        std::shared_ptr<State> state;
        try{
            state=std::make_shared<State>();
            state->window=window;
            state->dpi=dpi;
            state->readInk=readInk;state->dock=dock;state->vertical=vertical;
            state->strip=strip;
            state->sampleWindow=sampleWindow;
            if(strip)state->background=background;
            state->requestedAt=GetTickCount64();
            if(!GetWindowRect(window,&state->bounds)){--pending;return {};}
            auto context=std::make_unique<std::shared_ptr<State>>(state);
            if(!TrySubmitThreadpoolCallback([](PTP_CALLBACK_INSTANCE,void *value){
                std::unique_ptr<std::shared_ptr<State>> context(static_cast<std::shared_ptr<State>*>(value));auto state=*context;
                RECT before{},after{};DWORD process=0;GetWindowThreadProcessId(state->window,&process);
                state->background.available=false;
                if(!state->cancelled&&process==GetCurrentProcessId()&&IsWindowVisible(state->window)&&
                   GetWindowRect(state->window,&before)&&EqualRect(&before,&state->bounds)){
                    try{
                        if(state->strip&&OnSampleWindow(state->sampleWindow,*state->strip)){
                            state->background.Read(*state->strip);
                            if(!OnSampleWindow(state->sampleWindow,*state->strip))state->background.available=false;
                        }
                        if(state->readInk&&!state->cancelled){if(state->dock)state->dockResult.Sample(state->window,state->vertical);else state->result.Sample(state->window,state->dpi);}
                    }catch(...){
                        state->result.available=false;
                        state->background.available=false;
                    }
                    if(!GetWindowRect(state->window,&after)||!EqualRect(&after,&before)){
                        state->result.available=false;
                        state->background.available=false;
                    }
                }
                --pending;state->ready.store(true,std::memory_order_release);
                if(!state->cancelled)PostMessageW(state->window,Message,reinterpret_cast<WPARAM>(state.get()),0);
            },context.get(),nullptr)){--pending;return {};}
            context.release();return state;
        }catch(...){--pending;return {};}
    }
    static void Cancel(std::shared_ptr<State> &state){if(state)state->cancelled=true;state.reset();}
};
