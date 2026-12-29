#pragma once
// One bounded local Dock readback per visible bar, never per icon. Only
// luminance survives; no screenshot is retained, logged or transmitted.
struct NativeDockContrast {
    static constexpr unsigned Long=256,Short=32;
    unsigned columns=0,rows=0;
    std::vector<float> luminance;
    bool available=false;
    bool Sample(HWND window,bool vertical){
        available=false;
        RECT rect{};POINT origin{};
        if(!window||!IsWindowVisible(window)||!GetClientRect(window,&rect)||rect.right<8||rect.bottom<8||!ClientToScreen(window,&origin))return false;
        unsigned w=vertical?Short:Long,h=vertical?Long:Short;
        luminance.resize(w*h); // Allocate before acquiring any GDI handles.
        HDC screen=GetDC(nullptr);if(!screen)return false;HDC memory=CreateCompatibleDC(screen);
        BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=w;info.bmiHeader.biHeight=-static_cast<int>(h);info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;
        void *pixels=nullptr;auto bitmap=memory?CreateDIBSection(screen,&info,DIB_RGB_COLORS,&pixels,nullptr,0):nullptr;bool ok=false;
        if(bitmap){auto old=SelectObject(memory,bitmap);SetStretchBltMode(memory,COLORONCOLOR);
            ok=StretchBlt(memory,0,0,w,h,screen,origin.x,origin.y,rect.right,rect.bottom,SRCCOPY|CAPTUREBLT)!=FALSE;GdiFlush();
            if(ok){columns=w;rows=h;auto bytes=static_cast<BYTE const*>(pixels);
                for(unsigned i=0;i<w*h;++i)luminance[i]=static_cast<float>(NativeContrastPolicy::Luminance(bytes[i*4+2],bytes[i*4+1],bytes[i*4]));available=true;}
            SelectObject(memory,old);DeleteObject(bitmap);
        }if(memory)DeleteDC(memory);ReleaseDC(nullptr,screen);return ok;
    }
    static float2 MarkerPoint(float3 group,float3 mark,float3 hover,float3 host){return {group.x+mark.x+hover.x+host.x,group.y+mark.y+hover.y+host.y};}
    double At(float2 point,float2 client,bool vertical,float dpi)const{
        if(!available||!columns||!rows||luminance.size()!=columns*rows||client.x<=0||client.y<=0)return .5;
        // Sample either side of the mark, outside its 3 DIP dot/foreground
        // line, to prevent its own ink feeding back into the decision.
        float gap=std::max(4.f,4*dpi/96);double result=0;
        for(float side:{-1.f,1.f}){auto p=point;if(vertical)p.x+=side*gap;else p.y+=side*gap;
            auto x=std::clamp(static_cast<int>(p.x/client.x*columns),0,static_cast<int>(columns)-1);
            auto y=std::clamp(static_cast<int>(p.y/client.y*rows),0,static_cast<int>(rows)-1);result+=luminance[y*columns+x];}
        return result/2;
    }
};
