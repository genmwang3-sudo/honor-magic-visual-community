#pragma once
#include "native-grab-motion.h"
namespace NativeSharedPreview {
// A card owns both its chrome and live shared visual. Hover, press and keyboard
// focus change only this parent pose; input always retains the original bounds.
struct CardVisualLayer {
    struct Item {
        ContainerVisual root{nullptr};SpriteVisual chrome{nullptr};
        CompositionDrawingSurface pixels{nullptr};NativeCornerGeometry::Shape contour{nullptr};
        RECT bounds{};size_t bytes=0;bool raised=false;unsigned state=0;
        void Clear()noexcept{
            if(root)try{root.StopAnimation(L"Scale");if(auto parent=root.Parent())parent.Children().Remove(root);}catch(...){}
            root=nullptr;chrome=nullptr;pixels=nullptr;contour=nullptr;bytes=0;
        }
    };
    ContainerVisual viewport{nullptr};CompositionRectangleGeometry viewportClip{nullptr};
    std::map<HWND,Item> items;size_t bytes=0;
    void Begin(Compositor const &compositor,ContainerVisual const &parent,RECT clip){
        if(!viewport){viewport=compositor.CreateContainerVisual();viewportClip=compositor.CreateRectangleGeometry();viewport.Clip(compositor.CreateGeometricClip(viewportClip));parent.Children().InsertAtTop(viewport);}
        else if(viewport.Parent()!=parent){if(auto old=viewport.Parent())old.Children().Remove(viewport);parent.Children().InsertAtTop(viewport);}
        viewportClip.Offset({float(clip.left),float(clip.top)});viewportClip.Size({float(std::max(0L,clip.right-clip.left)),float(std::max(0L,clip.bottom-clip.top))});
    }
    Item &Place(Compositor const &compositor,HWND key,RECT bounds,float radius){
        auto &item=items[key];
        if(!item.root){item.root=compositor.CreateContainerVisual();item.root.IsVisible(false);item.chrome=compositor.CreateSpriteVisual();item.contour=NativeCornerGeometry::Shape{compositor};item.root.Clip(compositor.CreateGeometricClip(item.contour));item.root.Children().InsertAtBottom(item.chrome);viewport.Children().InsertAtTop(item.root);}
        float w=float(bounds.right-bounds.left),h=float(bounds.bottom-bounds.top);
        item.bounds=bounds;item.root.Offset({float(bounds.left),float(bounds.top),0});item.root.Size({w,h});item.root.CenterPoint({w/2,h/2,0});
        item.chrome.Size({w,h});item.contour.Size({w,h});float r=std::min(radius,std::min(w,h)/2);item.contour.CornerRadius({r,r});return item;
    }
    ContainerVisual Parent(HWND key)const{auto found=items.find(key);return found==items.end()?ContainerVisual{nullptr}:found->second.root;}
    void Paint(Item &item,CompositionGraphicsDevice const &drawing,float dpi,std::function<void(ID2D1DeviceContext*,POINT)> const &paint){
        auto w=std::max(1L,item.bounds.right-item.bounds.left),h=std::max(1L,item.bounds.bottom-item.bounds.top);size_t next=size_t(w)*h*4;
        bool replace=!item.pixels||item.bytes!=next||item.pixels.Size().Width!=w||item.pixels.Size().Height!=h;
        auto surface=item.pixels;
        if(replace)surface=drawing.CreateDrawingSurface({float(w),float(h)},Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,Windows::Graphics::DirectX::DirectXAlphaMode::Premultiplied);
        auto interop=surface.as<abiComposition::ICompositionDrawingSurfaceInterop>();com_ptr<ID2D1DeviceContext> dc;POINT offset{};check_hresult(interop->BeginDraw(nullptr,__uuidof(ID2D1DeviceContext),dc.put_void(),&offset));
        try{dc->SetDpi(dpi,dpi);dc->Clear(D2D1::ColorF(0,0));paint(dc.get(),offset);}catch(...){interop->EndDraw();throw;}
        check_hresult(interop->EndDraw());
        if(replace){auto brush=item.root.Compositor().CreateSurfaceBrush(surface);item.chrome.Brush(brush);bytes=bytes-item.bytes+next;item.bytes=next;item.pixels=surface;}
        item.root.IsVisible(true);
    }
    void Pose(HWND hovered,HWND pressed,HWND selected,bool animate){
        for(auto &[key,item]:items){
            unsigned state=(key==hovered?1u:0u)|(key==pressed?2u:0u)|(key==selected?4u:0u);bool raised=state!=0;item.state=state;
            if(item.raised==raised&&animate)continue;item.raised=raised;
            float target=1+(raised?NativeGrabMotion::LiftGain:0);
            if(!animate){item.root.StopAnimation(L"Scale");item.root.Scale({target,target,1});continue;}
            auto compositor=item.root.Compositor();auto motion=compositor.CreateVector3KeyFrameAnimation();motion.InsertExpressionKeyFrame(0,L"this.StartingValue");motion.InsertKeyFrame(1,{target,target,1},NativeGrabMotion::Ease(compositor));motion.Duration(std::chrono::milliseconds(NativeGrabMotion::LiftMs));item.root.StartAnimation(L"Scale",motion);
        }
    }
    void Erase(HWND key){auto found=items.find(key);if(found==items.end())return;bytes-=found->second.bytes;found->second.Clear();items.erase(found);}
    void Prune(std::span<HWND const> live){
        for(auto it=items.begin();it!=items.end();)if(std::find(live.begin(),live.end(),it->first)==live.end()){bytes-=it->second.bytes;it->second.Clear();it=items.erase(it);}else ++it;
    }
    void Clear()noexcept{
        for(auto &[_,item]:items)item.Clear();items.clear();bytes=0;
        if(viewport)try{viewport.StopAnimation(L"Offset");viewport.StopAnimation(L"Opacity");if(auto parent=viewport.Parent())parent.Children().Remove(viewport);}catch(...){}
        viewport=nullptr;viewportClip=nullptr;
    }
};
}
