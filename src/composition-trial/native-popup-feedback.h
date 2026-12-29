#pragma once
inline void NativePopup::AnimatePreview(bool close)
{
    auto& compositor=PopupCompositor();
    float unit=dpi/96;
    if(close){
        opening=false;
        KillTimer(hwnd,89);
        if(DockWindowPreview())previewCompletion.Begin(compositor,hwnd,DockPreviewFinishedMessage);
        popupRoot.CenterPoint({previewOrigin.x*unit,previewOrigin.y*unit,0});
        auto ease=compositor.CreateCubicBezierEasingFunction({.4f,0},{.9f,.6f});
        auto duration=std::chrono::milliseconds(NativeInteractionMotion::CloseMs);
        auto scale=compositor.CreateVector3KeyFrameAnimation();
        scale.InsertExpressionKeyFrame(0,L"this.StartingValue");
        scale.InsertKeyFrame(1,{.93f,.93f,1},ease);
        scale.Duration(duration);
        popupRoot.StartAnimation(L"Scale",scale);
        auto move=compositor.CreateVector3KeyFrameAnimation();
        move.InsertExpressionKeyFrame(0,L"this.StartingValue");
        move.InsertKeyFrame(1,NativePreviewMotion::Shift(previewSide,8*unit),ease);
        move.Duration(duration);
        popupRoot.StartAnimation(L"Offset",move);
        auto alpha=compositor.CreateScalarKeyFrameAnimation();
        alpha.InsertExpressionKeyFrame(0,L"this.StartingValue");
        alpha.InsertKeyFrame(1,0,ease);
        alpha.Duration(duration);
        popupRoot.StartAnimation(L"Opacity",alpha);
        if(previewCompletion.batch)previewCompletion.End();
        return;
    }
    ResetPanelMotion(false);
    opening=true;
    popupRoot.CenterPoint({previewOrigin.x*unit,previewOrigin.y*unit,0});
    popupRoot.Scale({previewMotion.scale,previewMotion.scale,1});
    popupRoot.Offset(NativePreviewMotion::Shift(previewSide,previewMotion.shift*unit));
    popupRoot.Opacity(0);
    NativeInteractionMotion::Vector(compositor,popupRoot,L"Scale",{1,1,1},previewMotion.duration);
    NativeInteractionMotion::Vector(compositor,popupRoot,L"Offset",{},previewMotion.duration);
    NativeInteractionMotion::Opacity(compositor,popupRoot,1,previewMotion.duration);
    if(!SetTimer(hwnd,89,previewMotion.duration+16,nullptr))ResetPanelMotion(false);
}
inline void NativePopup::SyncTextMarquees(){
    bool tray=kind==L"@magic/system-tray"&&trayLayoutList&&!trayDrag;
    bool media=kind==L"@magic/media-popup";
    if((!tray&&!media)||!popupRoot||!visible||dismissing||resizePainting||!NativeMotion(app.model)){
        ClearTextMarquees();return;
    }
    std::set<std::wstring> live;
    marqueeBytes=0;for(auto const &[_,m]:textMarquees)marqueeBytes+=m.bytes;
    D2D1_RECT_F viewport{contentX+14,contentY+(tray?appearanceTop:functionalTop),contentX+width-14,
        contentY+(tray?appearanceTop+appearanceView:functionalBottom)};
    auto retain=[&](std::wstring const &id,std::wstring const &label,D2D1_RECT_F r,float size,int weight,bool muted){
        r.left+=contentX;r.right+=contentX;r.top+=contentY;r.bottom+=contentY;
        auto &m=textMarquees[id];
        size_t used=marqueeBytes-m.bytes;
        constexpr size_t total=2*1024*1024,perLabel=512*1024;
        size_t budget=used>=total?0:std::min(perLabel,total-used);
        if(m.Sync(app.graphics,popupRoot,label,r,viewport,dpi/96,dark,true,budget,size,weight,muted))live.insert(id);
        marqueeBytes=used+m.bytes;
    };
    for(auto const &r:rows){
        if(r.offscreen)continue;
        if(tray&&r.control==L"tray"){
            retain(r.id,r.label,NativePanelLayout::TrayLabel(r.rect),NativePanelType::Body,400,!r.enabled);
        }else if(media&&r.id.starts_with(L"track:")){
            retain(r.id,r.label,{r.rect.left+36,r.rect.top+3,r.rect.right-6,r.rect.top+30},NativePanelType::Body,500,false);
            retain(r.id+L":artist",r.detail,{r.rect.left+36,r.rect.top+30,r.rect.right-6,r.rect.bottom-4},NativePanelType::Caption,400,true);
        }
    }
    for(auto i=textMarquees.begin();i!=textMarquees.end();){
        if(live.contains(i->first)){++i;continue;}
        marqueeBytes-=i->second.bytes;
        i->second.Release();i=textMarquees.erase(i);
    }
}
// One finite compositor rotation per accepted refresh, never a CPU frame loop.
inline void NativePopup::StopRefreshFeedback(){
    if(hwnd)KillTimer(hwnd,95);if(refreshVisual){refreshVisual.StopAnimation(L"RotationAngleInDegrees");if(refreshVisual.Parent())refreshVisual.Parent().Children().Remove(refreshVisual);}
    refreshVisual=nullptr;refreshSurface=nullptr;refreshId.clear();refreshUntil=0;refreshBytes=0;
}
inline void NativePopup::SyncRefreshFeedback(){
    if(refreshId.empty())return;if(GetTickCount64()>=refreshUntil||!visible||dismissing){StopRefreshFeedback();return;}
    auto row=std::find_if(rows.begin(),rows.end(),[&](auto const &r){return r.id==refreshId;});if(row==rows.end()||row->offscreen){StopRefreshFeedback();return;}
    if(refreshVisual){auto r=row->rect;float s=dpi/96;refreshVisual.Offset({(contentX+r.left+4)*s,(contentY+r.top+4)*s,0});}
}
inline bool NativePopup::StartRefreshFeedback(PopupRow const &row){
    if(!refreshId.empty()&&GetTickCount64()<refreshUntil)return false;
    StopRefreshFeedback();refreshId=row.id;refreshUntil=GetTickCount64()+900;
    if(!SetTimer(hwnd,95,900,nullptr)){StopRefreshFeedback();return true;}
    if(!NativeFeedbackMotion(app.model)||!popupRoot)return true;
    try{
        float w=row.rect.right-row.rect.left-8,h=row.rect.bottom-row.rect.top-8,s=dpi/96;int pw=static_cast<int>(std::ceil(w*s)),ph=static_cast<int>(std::ceil(h*s));
        if(pw<=0||ph<=0||static_cast<size_t>(pw)*ph*4>64*1024)return true;
        refreshSurface=app.graphics.composition.CreateDrawingSurface({static_cast<float>(pw),static_cast<float>(ph)},Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,Windows::Graphics::DirectX::DirectXAlphaMode::Premultiplied);
        auto draw=refreshSurface.as<abiComposition::ICompositionDrawingSurfaceInterop>();com_ptr<ID2D1DeviceContext> c;POINT o{};check_hresult(draw->BeginDraw(nullptr,__uuidof(ID2D1DeviceContext),c.put_void(),&o));
        try{c->SetDpi(dpi,dpi);c->SetTransform(D2D1::Matrix3x2F::Translation(o.x/s,o.y/s));c->Clear(D2D1::ColorF(0,0));NativePaint p(c.get(),app.graphics,dark);p.Icon(L"refresh",{0,0,w,h},p.theme.MaterialMuted());check_hresult(draw->EndDraw());}catch(...){draw->EndDraw();throw;}
        refreshVisual=app.graphics.compositor.CreateSpriteVisual();refreshVisual.Size({pw*1.f,ph*1.f});refreshVisual.CenterPoint({pw/2.f,ph/2.f,0});refreshVisual.Brush(app.graphics.compositor.CreateSurfaceBrush(refreshSurface));popupRoot.Children().InsertAtTop(refreshVisual);refreshBytes=static_cast<size_t>(pw)*ph*4;SyncRefreshFeedback();
        auto spin=app.graphics.compositor.CreateScalarKeyFrameAnimation();spin.InsertKeyFrame(0,0);spin.InsertKeyFrame(1,1080,app.graphics.compositor.CreateLinearEasingFunction());spin.Duration(std::chrono::milliseconds(900));refreshVisual.StartAnimation(L"RotationAngleInDegrees",spin);
        Draw();
    }catch(...){if(refreshVisual&&refreshVisual.Parent())refreshVisual.Parent().Children().Remove(refreshVisual);refreshVisual=nullptr;refreshSurface=nullptr;refreshBytes=0;}
    return true;
}
