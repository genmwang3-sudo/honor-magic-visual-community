#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winrt/base.h>
#include <wincodec.h>
#include <filesystem>
#include <fstream>
#include "../../src/notification-permission/permission-presentation.h"

int wmain(int count,wchar_t **args){
    if(count!=2)return 2;std::filesystem::create_directories(args[1]);
    try{
        winrt::init_apartment(winrt::apartment_type::single_threaded);SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        auto h=CreateWindowExW(0,L"STATIC",L"Owned permission appearance fixture",WS_POPUP,-30000,-30000,480,222,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        for(int id:{1,2,3})CreateWindowExW(0,id==3?L"STATIC":L"BUTTON",id==3?L"说明":L"操作",WS_CHILD|WS_TABSTOP,0,0,0,0,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
        PermissionPresentation p;p.Initialize(h);int checks=0;auto check=[&](bool value){if(!value)throw std::runtime_error("Permission appearance check failed at "+std::to_string(checks));++checks;};
        auto screen=GetDC(nullptr);auto dc=CreateCompatibleDC(screen);float scale=GetDpiForWindow(h)/96.f;int width=static_cast<int>(480*scale),height=static_cast<int>(222*scale);
        BITMAPINFO info{};info.bmiHeader={sizeof(BITMAPINFOHEADER),width,-height,1,32,BI_RGB};void *bits=nullptr;auto bitmap=CreateDIBSection(screen,&info,DIB_RGB_COLORS,&bits,nullptr,0);auto previous=SelectObject(dc,bitmap);ReleaseDC(nullptr,screen);
        DWORD baseline=0;
        winrt::com_ptr<IWICImagingFactory> wic;winrt::check_hresult(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,__uuidof(IWICImagingFactory),wic.put_void()));
        for(bool dark:{false,true})for(bool glass:{true,false}){
            p.dark=dark;p.glass=glass;
            auto r=[&](int l,int t,int rr,int b){return RECT{static_cast<LONG>(l*scale),static_cast<LONG>(t*scale),static_cast<LONG>(rr*scale),static_cast<LONG>(b*scale)};};
            p.Paint(h,dc,r(0,0,480,222),0);p.Paint(h,dc,r(24,56,456,144),3,L"已允许。Magic 视界可以在通知面板中显示和清除通知。\n你可以随时在 Windows 设置中撤销权限。");
            p.Paint(h,dc,r(24,162,208,198),1,L"启用通知面板",ODS_FOCUS|ODS_HOTLIGHT);p.Paint(h,dc,r(218,162,456,198),2,L"Windows 通知隐私设置");
            auto pixels=static_cast<BYTE*>(bits);check(pixels[3]==(glass?(dark?224:230):255));
            // Composite an owned synthetic backdrop for legibility only. The
            // alpha check above is separate from actual DWM desktop acceptance.
            for(int y=0;y<height;y++)for(int x=0;x<width;x++){auto pixel=pixels+(static_cast<size_t>(y)*width+x)*4;float a=pixel[3]/255.f;BYTE bg[3]={static_cast<BYTE>(145+x*60/width),static_cast<BYTE>(164+y*25/height),static_cast<BYTE>(200-x*30/width)};for(int channel=0;channel<3;channel++)pixel[channel]=static_cast<BYTE>(std::min(255.f,pixel[channel]+bg[channel]*(1-a)));pixel[3]=255;}
            auto path=std::filesystem::path(args[1])/(std::wstring(dark?L"permission-dark":L"permission-light")+(glass?L"-glass.png":L"-opaque.png"));
            winrt::com_ptr<IWICStream> stream;wic->CreateStream(stream.put());winrt::check_hresult(stream->InitializeFromFilename(path.c_str(),GENERIC_WRITE));winrt::com_ptr<IWICBitmapEncoder> encoder;wic->CreateEncoder(GUID_ContainerFormatPng,nullptr,encoder.put());encoder->Initialize(stream.get(),WICBitmapEncoderNoCache);winrt::com_ptr<IWICBitmapFrameEncode> frame;encoder->CreateNewFrame(frame.put(),nullptr);frame->Initialize(nullptr);frame->SetSize(width,height);WICPixelFormatGUID format=GUID_WICPixelFormat32bppBGRA;frame->SetPixelFormat(&format);winrt::check_hresult(frame->WritePixels(height,width*4,width*height*4,pixels));frame->Commit();encoder->Commit();
        }
        p.Paint(h,dc,{0,0,width,height},0);baseline=GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS);
        for(int i=0;i<100;i++)p.Paint(h,dc,{0,0,width,height},0);
        check(GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS)==baseline);
        p.Apply(h);p.saver=true;p.Apply(h);check(!p.glass);p.saver=false;
        check(GetWindowLongW(GetDlgItem(h,1),GWL_STYLE)&WS_TABSTOP);check(GetWindowLongW(GetDlgItem(h,2),GWL_STYLE)&WS_TABSTOP);
        SelectObject(dc,previous);DeleteObject(bitmap);DeleteDC(dc);DestroyWindow(h);
        std::ofstream report(std::filesystem::path(args[1])/L"permission-checks.json");report<<"{\"allPass\":true,\"checks\":"<<checks<<",\"scope\":\"Owned offscreen dialog painter, alpha, resource balance, power fallback. No notification listener or authorization invoked.\"}";return 0;
    }catch(winrt::hresult_error const&e){std::ofstream file(std::filesystem::path(args[1])/L"permission-error.txt");file<<std::hex<<e.code().value;return 1;}catch(std::exception const&e){std::ofstream file(std::filesystem::path(args[1])/L"permission-error.txt");file<<e.what();return 1;}
}
