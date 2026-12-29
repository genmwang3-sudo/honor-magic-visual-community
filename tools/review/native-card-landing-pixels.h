#pragma once
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
// SDK interop ABI scoped here so its global Windows namespace does not collide
// with the renderer's established winrt::Windows imports.
extern "C" HRESULT __stdcall CreateDirect3D11DeviceFromDXGIDevice(IDXGIDevice*,IInspectable**);

// Capture only the fixture's own Composition visual on its non-input desktop.
// Static progress probes verify the actual compositor blend, not GPU timing.
namespace NativeCardLandingPixels {
using namespace Windows::Graphics::Capture;
struct __declspec(uuid("A9B3D012-3DF2-4EE3-B8D1-8695F457D3C1")) DxgiAccess : ::IUnknown{
    virtual HRESULT __stdcall GetInterface(REFIID iid,void **value)=0;
};
struct Pixels {
    UINT width=0,height=0;std::vector<BYTE> rgba;
    std::array<int,4> At(UINT x,UINT y)const{auto i=(size_t(y)*width+x)*4;return {rgba[i+2],rgba[i+1],rgba[i],rgba[i+3]};}
};
inline Pixels Read(Graphics &g,Direct3D11CaptureFrame const &frame){
    com_ptr<ID3D11Texture2D> texture;
    check_hresult(frame.Surface().as<DxgiAccess>()->GetInterface(__uuidof(ID3D11Texture2D),texture.put_void()));
    D3D11_TEXTURE2D_DESC desc{};texture->GetDesc(&desc);desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=0;desc.MiscFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    com_ptr<ID3D11Texture2D> staging;check_hresult(g.d3d->CreateTexture2D(&desc,nullptr,staging.put()));
    com_ptr<ID3D11DeviceContext> context;g.d3d->GetImmediateContext(context.put());context->CopyResource(staging.get(),texture.get());
    D3D11_MAPPED_SUBRESOURCE mapped{};check_hresult(context->Map(staging.get(),0,D3D11_MAP_READ,0,&mapped));
    Pixels result;auto size=frame.ContentSize();result.width=size.Width;result.height=size.Height;result.rgba.resize(size_t(result.width)*result.height*4);
    for(UINT y=0;y<result.height;++y)memcpy(result.rgba.data()+size_t(y)*result.width*4,static_cast<BYTE const*>(mapped.pData)+size_t(y)*mapped.RowPitch,size_t(result.width)*4);
    context->Unmap(staging.get(),0);return result;
}
inline void Png(Graphics &g,Pixels const &image,std::filesystem::path const &file){
    com_ptr<IWICBitmap> bitmap;check_hresult(g.wic->CreateBitmapFromMemory(image.width,image.height,GUID_WICPixelFormat32bppPBGRA,image.width*4,static_cast<UINT>(image.rgba.size()),const_cast<BYTE*>(image.rgba.data()),bitmap.put()));
    com_ptr<IWICStream> stream;check_hresult(g.wic->CreateStream(stream.put()));check_hresult(stream->InitializeFromFilename(file.c_str(),GENERIC_WRITE));
    com_ptr<IWICBitmapEncoder> encoder;check_hresult(g.wic->CreateEncoder(GUID_ContainerFormatPng,nullptr,encoder.put()));check_hresult(encoder->Initialize(stream.get(),WICBitmapEncoderNoCache));
    com_ptr<IWICBitmapFrameEncode> frame;check_hresult(encoder->CreateNewFrame(frame.put(),nullptr));check_hresult(frame->Initialize(nullptr));check_hresult(frame->SetSize(image.width,image.height));
    WICPixelFormatGUID format=GUID_WICPixelFormat32bppBGRA;check_hresult(frame->SetPixelFormat(&format));check_hresult(frame->WriteSource(bitmap.get(),nullptr));check_hresult(frame->Commit());check_hresult(encoder->Commit());
}
inline bool Check(App &app,NativeCardLifecycle &scene,std::filesystem::path const &output){
    std::filesystem::create_directories(output);
    JsonObject report;JsonArray samples;int checks=0,failures=0;
    auto check=[&](bool ok){++checks;if(!ok)++failures;};
    auto &g=app.graphics;auto c=g.compositor;
    // Detach only trajectory expressions for this static pixel experiment.
    // Production-path motion/batch completion is checked separately below.
    scene.pose.StopAnimation(L"Progress");scene.body.StopAnimation(L"Offset");scene.body.StopAnimation(L"Scale");
    float pad=std::ceil(std::max(scene.source.pad,scene.landing.pad)*2+4);auto body=scene.source.body;
    scene.body.Offset({pad,pad,0});scene.body.Scale({1,1,1});scene.root.Size({std::ceil(body.x+2*pad),std::ceil(body.y+2*pad)});
    auto marker=c.CreateSpriteVisual();marker.Size({4,4});auto color=c.CreateColorBrush({255,0,0,0});marker.Brush(color);scene.root.Children().InsertAtTop(marker);
    com_ptr<IInspectable> device;check_hresult(CreateDirect3D11DeviceFromDXGIDevice(g.d3d.as<IDXGIDevice>().get(),device.put()));
    auto item=GraphicsCaptureItem::CreateFromVisual(scene.root);
    auto pool=Direct3D11CaptureFramePool::CreateFreeThreaded(device.as<Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice>(),Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,2,item.Size());
    auto session=pool.CreateCaptureSession(item);session.IsCursorCaptureEnabled(false);session.StartCapture();
    struct Close{GraphicsCaptureSession &session;Direct3D11CaptureFramePool &pool;~Close(){session.Close();pool.Close();}}close{session,pool};
    auto capture=[&](float progress,BYTE tag){
        while(auto old=pool.TryGetNextFrame())old.Close();
        scene.pose.InsertScalar(L"Progress",progress);color.Color({255,tag,0,0});
        auto until=GetTickCount64()+1800;
        while(GetTickCount64()<until){
            if(auto frame=pool.TryGetNextFrame()){
                auto result=Read(g,frame);frame.Close();
                if(result.width>4&&result.height>4&&std::abs(result.At(1,1)[0]-tag)<=1)return result;
            }
            MSG message{};while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){
                // Freeze this scene for pixels; do not consume it via its old
                // motion batch or deadline. Other own messages still dispatch.
                if(message.hwnd==app.relay&&(message.message==App::CardLifecycleComplete||message.message==WM_TIMER&&message.wParam==App::CardLifecycleTimer))continue;
                if(message.message!=WM_QUIT){TranslateMessage(&message);DispatchMessageW(&message);}
            }
            Sleep(2);
        }
        throw std::runtime_error("Owned visual capture did not publish the requested marker/progress");
    };
    auto inspect=[&](bool pattern){
        std::vector<Pixels> frames;const float steps[]{0,.68f,.76f,.84f,.92f,1};
        for(UINT i=0;i<std::size(steps);++i)frames.push_back(capture(steps[i],static_cast<BYTE>((pattern?120:20)+i*15)));
        if(!pattern){
            for(UINT i=0;i<frames.size();++i){
                auto pixel=frames[i].At(static_cast<UINT>(pad+body.x*.5f),static_cast<UINT>(pad+body.y*.5f));
                // Calendar is opaque throughout its actual painted body.
                check(pixel[3]>=254);JsonObject row;Put(row,L"progress",steps[i]);Put(row,L"actualCardAlpha",pixel[3]);samples.Append(row);
            }
        }else for(UINT i=0;i<frames.size();++i){
            float weight=std::clamp((steps[i]-.68f)/.32f,0.f,1.f);JsonObject row;Put(row,L"progress",steps[i]);Put(row,L"weight",weight);JsonArray probes;
            for(float x:{1.f/6,.5f,5.f/6}){
                UINT px=static_cast<UINT>(pad+body.x*x),py=static_cast<UINT>(pad+body.y*.5f);
                auto first=frames.front().At(px,py),last=frames.back().At(px,py),actual=frames[i].At(px,py);JsonArray values,expected;
                for(int channel=0;channel<4;++channel){float target=first[channel]*(1-weight)+last[channel]*weight;check(std::abs(actual[channel]-target)<=2);values.Append(JsonValue::CreateNumberValue(actual[channel]));expected.Append(JsonValue::CreateNumberValue(target));}
                JsonObject probe;probe.Insert(L"actualRgba",values);probe.Insert(L"linearRgba",expected);probes.Append(probe);
            }
            row.Insert(L"probes",probes);samples.Append(row);
        }
        if(pattern){
            // Prove the patterns reached their own surfaces. Empty/cleared
            // textures must not make all interpolation assertions vacuous.
            for(auto const [index,last]:{std::pair{0u,false},std::pair{5u,true}}){
                auto opaque=frames[index].At(static_cast<UINT>(pad+body.x/6),static_cast<UINT>(pad+body.y/2));
                auto partial=frames[index].At(static_cast<UINT>(pad+body.x/2),static_cast<UINT>(pad+body.y/2));
                std::array<int,4> expected=last?std::array<int,4>{32,144,208,255}:std::array<int,4>{208,64,32,255};
                for(int channel=0;channel<4;++channel)check(std::abs(opaque[channel]-expected[channel])<=2);
                check(std::abs(partial[3]-(last?153:71))<=2);
            }
        }
        Png(g,frames[3],output/(pattern?L"midpoint-pattern.png":L"midpoint-calendar.png"));
    };
    inspect(false);
    // Two known premultiplied patterns exercise opaque, partial-alpha and
    // transparent pixels in the actual production visual/brush graph.
    for(auto const *image:{&scene.source,&scene.landing})NativeAppsPanel::DrawSurface(image->surface,96,{0,0},[&](auto dc){
        D2D1_MATRIX_3X2_F original;dc->GetTransform(&original);dc->Clear(D2D1::ColorF(0,0));dc->SetTransform(D2D1::Matrix3x2F::Translation(image->pad,image->pad)*original);NativePaint p(dc,g,false);
        bool incoming=image==&scene.landing;
        dc->FillRectangle({0,0,image->body.x/3,image->body.y},p.Color(D2D1::ColorF(incoming?0x2090d0:0xd04020,1)));
        dc->FillRectangle({image->body.x/3,0,image->body.x*2/3,image->body.y},p.Color(D2D1::ColorF(incoming?0x70c030:0x3060d0,incoming?.60f:.28f)));
    });
    inspect(true);scene.root.Children().Remove(marker);
    scene.deadline=GetTickCount64()+1000;check_bool(SetTimer(app.relay,App::CardLifecycleTimer,1000,nullptr)!=0);
    report.Insert(L"allPass",JsonValue::CreateBooleanValue(failures==0));Put(report,L"checks",checks);Put(report,L"failures",failures);report.Insert(L"samples",samples);
    Put(report,L"scope",std::wstring(L"Owned Composition visual WGC pixel readback at frozen progress on private desktop; not a recording of live user GPU/mouse handoff"));
    std::ofstream(output/L"pixels.json")<<to_string(report.Stringify());return failures==0;
}
}
