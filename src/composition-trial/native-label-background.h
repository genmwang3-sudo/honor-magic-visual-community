#pragma once
#include "native-contrast-policy.h"
// Read the configured wallpaper once per settings/display event, never capture the
// desktop. A bounded thumbnail supplies local label contrast without a polling loop.
struct NativeLabelBackground {
    bool valid=false,available=false;
    RECT monitor{},canvas{};
    DESKTOP_WALLPAPER_POSITION position=DWPOS_FILL;
    COLORREF background=RGB(0,0,0);
    UINT imageWidth=0,imageHeight=0,pixelWidth=0,pixelHeight=0;
    std::vector<BYTE> pixels;
    void Invalidate(){valid=false;available=false;pixels.clear();}
    void Load(Graphics &graphics,HWND window){
        if(valid)return;valid=true;available=false;pixels.clear();
        try{
            com_ptr<IDesktopWallpaper> wallpaper;
            check_hresult(CoCreateInstance(__uuidof(DesktopWallpaper),nullptr,CLSCTX_ALL,__uuidof(IDesktopWallpaper),wallpaper.put_void()));
            MONITORINFO display{sizeof(display)};if(!GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&display))return;
            monitor=canvas=display.rcMonitor;wallpaper->GetPosition(&position);wallpaper->GetBackgroundColor(&background);
            UINT count=0;check_hresult(wallpaper->GetMonitorDevicePathCount(&count));
            std::wstring path;bool matched=false;
            for(UINT i=0;i<std::min(count,32u);++i){
                LPWSTR id=nullptr;check_hresult(wallpaper->GetMonitorDevicePathAt(i,&id));
                RECT rect{};HRESULT hr=wallpaper->GetMonitorRECT(id,&rect);
                LPWSTR file=nullptr;if(SUCCEEDED(hr)&&EqualRect(&rect,&monitor)){hr=wallpaper->GetWallpaper(id,&file);matched=SUCCEEDED(hr);}
                CoTaskMemFree(id);if(file){if(matched)path=file;CoTaskMemFree(file);}if(matched)break;
            }
            if(!matched)return; // Unknown display/wallpaper is not a solid background.
            available=true; // An empty path represents the solid Windows background.
            if(path.empty())return;
            if(position==DWPOS_SPAN)canvas={GetSystemMetrics(SM_XVIRTUALSCREEN),GetSystemMetrics(SM_YVIRTUALSCREEN),GetSystemMetrics(SM_XVIRTUALSCREEN)+GetSystemMetrics(SM_CXVIRTUALSCREEN),GetSystemMetrics(SM_YVIRTUALSCREEN)+GetSystemMetrics(SM_CYVIRTUALSCREEN)};
            if(path.rfind(L"\\\\",0)==0){available=false;return;}
            com_ptr<IWICBitmapDecoder> decoder;check_hresult(graphics.wic->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnDemand,decoder.put()));
            com_ptr<IWICBitmapFrameDecode> frame;check_hresult(decoder->GetFrame(0,frame.put()));check_hresult(frame->GetSize(&imageWidth,&imageHeight));
            if(!imageWidth||!imageHeight||static_cast<uint64_t>(imageWidth)*imageHeight>64000000){available=false;return;}
            float scale=std::min(1.f,256.f/std::max(imageWidth,imageHeight));
            pixelWidth=std::max(1u,static_cast<UINT>(std::lround(imageWidth*scale)));pixelHeight=std::max(1u,static_cast<UINT>(std::lround(imageHeight*scale)));
            com_ptr<IWICBitmapScaler> scaler;check_hresult(graphics.wic->CreateBitmapScaler(scaler.put()));check_hresult(scaler->Initialize(frame.get(),pixelWidth,pixelHeight,WICBitmapInterpolationModeFant));
            com_ptr<IWICFormatConverter> converter;check_hresult(graphics.wic->CreateFormatConverter(converter.put()));check_hresult(converter->Initialize(scaler.get(),GUID_WICPixelFormat32bppBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom));
            pixels.resize(pixelWidth*pixelHeight*4);check_hresult(converter->CopyPixels(nullptr,pixelWidth*4,static_cast<UINT>(pixels.size()),pixels.data()));
        }catch(...){available=false;pixels.clear();}
    }
    double Luminance(double x,double y)const{
        auto luminance=NativeContrastPolicy::Luminance;
        if(pixels.empty())return luminance(GetRValue(background),GetGValue(background),GetBValue(background));
        double w=canvas.right-canvas.left,h=canvas.bottom-canvas.top,sx=w/imageWidth,sy=h/imageHeight;
        x-=canvas.left;y-=canvas.top;
        if(position==DWPOS_TILE){x=std::fmod(x+imageWidth,imageWidth);y=std::fmod(y+imageHeight,imageHeight);}
        else{
            if(position==DWPOS_CENTER)sx=sy=1;
            else if(position==DWPOS_FIT)sx=sy=std::min(sx,sy);
            else if(position!=DWPOS_STRETCH)sx=sy=std::max(sx,sy);
            x=(x-(w-imageWidth*sx)/2)/sx;y=(y-(h-imageHeight*sy)/2)/sy;
        }
        if(x<0||y<0||x>=imageWidth||y>=imageHeight)return luminance(GetRValue(background),GetGValue(background),GetBValue(background));
        UINT px=std::min(pixelWidth-1,static_cast<UINT>(x*pixelWidth/imageWidth)),py=std::min(pixelHeight-1,static_cast<UINT>(y*pixelHeight/imageHeight));
        auto p=&pixels[(py*pixelWidth+px)*4];return luminance(p[2],p[1],p[0]);
    }
    bool LightInkAt(D2D1_RECT_F label,float dpi,POINT origin)const{
        if(!available||!std::isfinite(dpi)||dpi<=0||label.right<=label.left||label.bottom<=label.top)return true;
        double total=0;float scale=dpi/96;
        for(int y=0;y<3;++y)for(int x=0;x<5;++x)total+=Luminance(origin.x+(label.left+(label.right-label.left)*(x+.5f)/5)*scale,origin.y+(label.top+(label.bottom-label.top)*(y+.5f)/3)*scale);
        return NativeContrastPolicy::Light(total/15);
    }
    bool LightInk(Graphics &graphics,HWND window,D2D1_RECT_F label,float dpi){
        Load(graphics,window);POINT origin{};if(!ClientToScreen(window,&origin))return true;
        return LightInkAt(label,dpi,origin);
    }
};
inline D2D1_RECT_F NativeLabelSampleBounds(D2D1_RECT_F bounds,DWRITE_TEXT_METRICS const &metrics){
    float left=std::clamp(bounds.left+metrics.left,bounds.left,bounds.right);
    float top=std::clamp(bounds.top+metrics.top,bounds.top,bounds.bottom);
    return {left,top,std::clamp(left+metrics.width,left,bounds.right),std::clamp(top+metrics.height,top,bounds.bottom)};
}
