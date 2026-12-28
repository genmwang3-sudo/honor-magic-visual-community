#pragma once
#include "native-desktop-corner-geometry.h"
// One bounded native-density mask shared by two mirrored sprites in the bar's
// own host. It sits above both material and item visuals; there is no extra HWND.
struct NativeToolbarCorners {
    ContainerVisual layer{nullptr};SpriteVisual left{nullptr},right{nullptr};CompositionDrawingSurface surface{nullptr};
    int radius=0,rows=0,width=0;size_t bytes=0;
    void Raise(ContainerVisual const &host){if(layer&&host&&layer.Parent()==host){host.Children().Remove(layer);host.Children().InsertAtTop(layer);}}
    bool Reset(){
        bool had=static_cast<bool>(layer);if(layer&&layer.Parent())layer.Parent().Children().Remove(layer);
        surface=nullptr;left=right=nullptr;layer=nullptr;radius=rows=width=0;bytes=0;return had;
    }
    bool Sync(Graphics &g,ContainerVisual const &host,int w,int h,int r){
        if(!host||w<1||h<1||r<1)return Reset();
        r=std::min(r,512);int visible=std::min(r,h);bool changed=!surface||radius!=r||rows!=visible;
        if(changed){
            std::vector<uint32_t> pixels(static_cast<size_t>(r)*visible);
            for(int y=0;y<visible;++y)for(int x=0;x<r;++x)pixels[y*r+x]=uint32_t(NativeDesktopCornerGeometry::Alpha(x,y,r,0))<<24;
            auto next=g.composition.CreateDrawingSurface({static_cast<float>(r),static_cast<float>(visible)},Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,Windows::Graphics::DirectX::DirectXAlphaMode::Premultiplied);
            auto interop=next.as<abiComposition::ICompositionDrawingSurfaceInterop>();com_ptr<ID2D1DeviceContext> c;POINT offset{};
            check_hresult(interop->BeginDraw(nullptr,__uuidof(ID2D1DeviceContext),c.put_void(),&offset));bool ended=false;
            try{c->SetDpi(96,96);c->SetTransform(D2D1::Matrix3x2F::Translation(static_cast<float>(offset.x),static_cast<float>(offset.y)));c->Clear(D2D1::ColorF(0,0));
                com_ptr<ID2D1Bitmap1> bitmap;check_hresult(c->CreateBitmap({static_cast<UINT32>(r),static_cast<UINT32>(visible)},pixels.data(),r*4,D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED)),bitmap.put()));
                c->DrawBitmap(bitmap.get(),{0,0,static_cast<float>(r),static_cast<float>(visible)},1,D2D1_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
                auto hr=interop->EndDraw();ended=true;check_hresult(hr);
            }catch(...){if(!ended)interop->EndDraw();throw;}
            if(!layer){layer=g.compositor.CreateContainerVisual();left=g.compositor.CreateSpriteVisual();right=g.compositor.CreateSpriteVisual();layer.Children().InsertAtTop(left);layer.Children().InsertAtTop(right);host.Children().InsertAtTop(layer);}
            surface=next;auto brush=g.compositor.CreateSurfaceBrush(surface);brush.Stretch(CompositionStretch::None);left.Brush(brush);right.Brush(brush);
            left.Size({static_cast<float>(r),static_cast<float>(visible)});right.Size(left.Size());right.Scale({-1,1,1});radius=r;rows=visible;bytes=static_cast<size_t>(r)*visible*4;
        }
        changed|=width!=w;width=w;layer.Size({static_cast<float>(w),static_cast<float>(h)});right.Offset({static_cast<float>(w),0,0});return changed;
    }
};
