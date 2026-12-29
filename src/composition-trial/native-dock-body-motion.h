#pragma once
// Native counterpart of dock-enter.html. The demo's click-to-add/remove and
// hover pop are intentionally absent; only actual model deltas trigger reflow.
inline void NativeBar::ResetDockBodyMotion(){
    if(!dock)return;if(hwnd)KillTimer(hwnd,DockBodyTimer);dockEnterAt=dockResizeAt=0;dockBodyPending=false;dockShiftX=dockShiftY=0;
    dockItemScaleFrom=1;
    if(toolbarRoot){toolbarRoot.StopAnimation(L"Offset");toolbarRoot.Offset({0,0,0});toolbarRoot.StopAnimation(L"Scale");toolbarRoot.Scale({1,1,1});toolbarRoot.StopAnimation(L"Opacity");toolbarRoot.Opacity(1);}
    if(dockBodyLayer){dockBodyLayer.StopAnimation(L"Scale");dockBodyLayer.Scale({1,1,1});}
    if(dockReflowInsets){
        dockReflowInsets.StopAnimation(L"Reflow");
        dockReflowInsets=nullptr;
        if(dockViewportClip)for(auto property:Vertical()?std::array{L"TopInset",L"BottomInset"}:std::array{L"LeftInset",L"RightInset"})
            dockViewportClip.StopAnimation(property);
    }
    SyncDockYieldBody();
    for(auto &[_,v]:toolbarVisuals)if(v.mediaGeometry){v.mediaGeometry.StopAnimation(L"Size");v.mediaGeometry.Size(v.mediaSize);v.mediaResizeAt=0;v.visual.StopAnimation(L"Opacity");v.visual.Opacity(1);if(v.mediaClip){v.mediaClip.StopAnimation(L"Opacity");v.mediaClip.Opacity(1);}}
    if(dock&&hwnd&&!edge)UpdateDockRegion(true);
}
inline void NativeBar::StartDockEntrance(){
    dockHasShown=true;if(!dock||!toolbarRoot||!NativeMotion(app.model))return;ResetDockBodyMotion();dockEnterAt=GetTickCount64();UpdateDockRegion(true);
    auto side=Str(settings,L"position");float s=dpi/96;
    toolbarRoot.CenterPoint({(Vertical()?(side==L"Left"?0.f:width):width/2)*s,(Vertical()?height/2:side==L"Top"?0.f:height)*s,0});
    auto scale=NativeInteractionMotion::DockSpringVector(app.graphics.compositor,{0,0,1},{1,1,1});toolbarRoot.StartAnimation(L"Scale",scale);
    float3 from=Vertical()?float3{(side==L"Left"?-10.f:10.f)*s,0,0}:float3{0,(side==L"Top"?-10.f:10.f)*s,0};
    auto offset=NativeInteractionMotion::DockSpringVector(app.graphics.compositor,from,{});toolbarRoot.StartAnimation(L"Offset",offset);
    auto opacity=app.graphics.compositor.CreateScalarKeyFrameAnimation();opacity.InsertKeyFrame(0,0);opacity.InsertKeyFrame(1,1,NativeInteractionMotion::Ease(app.graphics.compositor));opacity.Duration(std::chrono::milliseconds(230));toolbarRoot.StartAnimation(L"Opacity",opacity);
    if(!SetTimer(hwnd,DockBodyTimer,NativeInteractionMotion::DockBodyMs+16,nullptr))ResetDockBodyMotion();
}
inline void NativeBar::PrepareDockReflow(float previousWidth,float previousHeight,RECT const &previous,float priorDpiRatio){
    if(!NativeMotion(app.model)||!dockHasShown||barDrag)return;
    auto now=GetTickCount64();float k=dockResizeAt?NativeInteractionMotion::DockSpring((now-dockResizeAt)/static_cast<float>(NativeInteractionMotion::DockBodyMs)):1;
    dockFromWidth=std::lerp(dockFromWidth*priorDpiRatio,previousWidth,k);
    dockFromHeight=std::lerp(dockFromHeight*priorDpiRatio,previousHeight,k);
    dockItemScaleFrom=std::max(.01f,std::lerp(dockItemScaleFrom,1.f,k)*priorDpiRatio);
    dockShiftX=(previous.left-full.left)*1.f;dockShiftY=(previous.top-full.top)*1.f;
    RECT envelope{std::min(previous.left,full.left),std::min(previous.top,full.top),std::max(previous.right,full.right),std::max(previous.bottom,full.bottom)};
    if(dockResizeAt){envelope.left=std::min(envelope.left,dockEnvelope.left);envelope.top=std::min(envelope.top,dockEnvelope.top);envelope.right=std::max(envelope.right,dockEnvelope.right);envelope.bottom=std::max(envelope.bottom,dockEnvelope.bottom);}
    dockEnvelope=envelope;dockResizeAt=now;dockBodyPending=true;
    if(!SetTimer(hwnd,DockBodyTimer,NativeInteractionMotion::DockBodyMs+16,nullptr))ResetDockBodyMotion();
}
inline void NativeBar::ApplyDockReflow(){
    if(!dock||!dockBodyPending)return;dockBodyPending=false;
    auto &c=app.graphics.compositor;
    if(dockBodyLayer){
        dockBodyLayer.CenterPoint({width*dpi/192,height*dpi/192,0});
        auto a=NativeInteractionMotion::DockSpringVector(c,{dockFromWidth/std::max(1.f,width),dockFromHeight/std::max(1.f,height),1},{1,1,1});
        dockBodyLayer.StartAnimation(L"Scale",a);
    }
    if(dockViewportClip){
        // Hover and provider reflow contribute to the viewport independently.
        // Neither animation owns or resets the other's part of the inset.
        bool vertical=Vertical();
        float from=((vertical?height:width)-(vertical?dockFromHeight:dockFromWidth))*dpi/192;
        dockReflowInsets=c.CreatePropertySet();
        dockReflowInsets.InsertScalar(L"Reflow",0.f);
        dockReflowInsets.InsertScalar(L"Hover",-dockYieldApplied*dpi/96);
        auto a=c.CreateScalarKeyFrameAnimation();
        auto linear=c.CreateLinearEasingFunction();
        for(int i=0;i<=40;++i){
            float p=i/40.f;
            a.InsertKeyFrame(p,from*(1-NativeInteractionMotion::DockSpring(p)),linear);
        }
        a.Duration(std::chrono::milliseconds(NativeInteractionMotion::DockBodyMs));
        dockReflowInsets.StartAnimation(L"Reflow",a);
        auto sum=c.CreateExpressionAnimation(L"insets.Reflow + insets.Hover");
        sum.SetReferenceParameter(L"insets",dockReflowInsets);
        dockViewportClip.StartAnimation(vertical?L"TopInset":L"LeftInset",sum);
        dockViewportClip.StartAnimation(vertical?L"BottomInset":L"RightInset",sum);
    }
}
