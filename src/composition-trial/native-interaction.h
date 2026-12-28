#pragma once
#include "native-contour.h"
// One layout-derived region feeds hit testing, selection and the glass treatment.
// Coordinates are DIPs; a viewport clips scrollable regions before all uses.
struct NativeInteractionRegion {
    D2D1_RECT_F bounds{},viewport{};float radius=NativeMetrics::ControlRadius;bool enabled=true;
    bool rounded=false,constrained=false;D2D1_ROUNDED_RECT parentMask{};
    D2D1_RECT_F Visible()const{return {std::max(bounds.left,viewport.left),std::max(bounds.top,viewport.top),std::min(bounds.right,viewport.right),std::min(bounds.bottom,viewport.bottom)};}
    bool Valid()const{auto r=Visible();return enabled&&r.right>r.left&&r.bottom>r.top;}
    bool Contains(float x,float y)const{auto r=Visible();return Valid()&&Inside(r,x,y)&&(!rounded||NativeContour::RoundedContains(bounds,radius,x,y))&&(!constrained||NativeContour::RoundedContains(parentMask.rect,parentMask.radiusX,x,y));}
};
inline NativeInteractionRegion NativeRegion(D2D1_RECT_F bounds,D2D1_RECT_F viewport,float radius=NativeMetrics::ControlRadius,bool enabled=true){
    radius=std::max(0.f,std::min({radius,(bounds.right-bounds.left)/2,(bounds.bottom-bounds.top)/2}));return {bounds,viewport,radius,enabled,radius>0};
}
// Use one semantic mask for all D2D fills, borders and contents, including
// scroll clipping. The viewport never replaces/re-rounds a partly visible row.
struct NativeInteractionClip {
    ID2D1DeviceContext *dc;
    std::optional<NativeContour::RoundedLayer> parent,shape;
    NativeInteractionClip(Graphics &g,ID2D1DeviceContext *c,NativeInteractionRegion const &region):dc(c){
        if(region.constrained)parent.emplace(g,c,region.parentMask.rect,region.parentMask.radiusX);
        c->PushAxisAlignedClip(region.Visible(),D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        try{if(region.rounded)shape.emplace(g,c,region.bounds,region.radius);}
        catch(...){c->PopAxisAlignedClip();throw;}
    }
    ~NativeInteractionClip(){shape.reset();dc->PopAxisAlignedClip();parent.reset();}
    NativeInteractionClip(NativeInteractionClip const&)=delete;
    NativeInteractionClip&operator=(NativeInteractionClip const&)=delete;
};
// Two compositor brushes, no bitmap or CPU frame loop. The light is SDR and
// clipped to the same semantic target as hit testing; it never changes layout.
struct NativeHoverVisual {
    ContainerVisual root{nullptr};SpriteVisual film{nullptr},light{nullptr};ShapeVisual rim{nullptr};
    NativeCornerGeometry::Shape geometry{nullptr},edgeGeometry{nullptr};CompositionRadialGradientBrush radial{nullptr};
    ContainerVisual maskRoot{nullptr},viewportRoot{nullptr};NativeCornerGeometry::Shape parentGeometry{nullptr};InsetClip viewportClip{nullptr};
    D2D1_RECT_F last{};bool active=false;float lastDpi=0,lastRadius=-1;bool lastDark=false,lastMotion=false,lastMenu=false;CompositionColorBrush menuBrush{nullptr};D2D1_COLOR_F lastMenuTint{};D2D1_POINT_2F lastLight{};ULONGLONG lastLightAt=0;
    // The attached child is the outer clip/mask, not the hover leaf. Use the
    // same node for ownership checks and detachment before its parent retires.
    ContainerVisual Host()const{return maskRoot?maskRoot:viewportRoot?viewportRoot:root;}
    void Release(ContainerVisual const &){auto owner=Host();if(owner&&owner.Parent())owner.Parent().Children().Remove(owner);maskRoot=nullptr;viewportRoot=nullptr;viewportClip=nullptr;parentGeometry=nullptr;root=nullptr;film=nullptr;light=nullptr;rim=nullptr;geometry=nullptr;edgeGeometry=nullptr;radial=nullptr;menuBrush=nullptr;active=false;lastDpi=0;}
    void Sync(Compositor const &c,ContainerVisual const &parent,NativeInteractionRegion region,D2D1_POINT_2F point,float scale,bool motion,bool dark,bool menu=false,D2D1_COLOR_F menuTint={0,0,0,0},int opacityMs=140){
        if(!parent)return;
        if(!region.Valid()){if(root&&active){if(motion)NativeInteractionMotion::Opacity(c,root,0,opacityMs);else{root.StopAnimation(L"Opacity");root.Opacity(0);}}active=false;return;}
        auto color=[](BYTE a,BYTE r=255,BYTE g=255,BYTE b=255){return Windows::UI::Color{a,r,g,b};};
        if(root&&((maskRoot?maskRoot.Parent():viewportRoot.Parent())!=parent||bool(maskRoot)!=region.constrained||lastDpi!=scale||lastDark!=dark||lastMenu!=menu))Release(parent);
        bool fresh=!root;bool wasActive=active;
        if(fresh){root=c.CreateContainerVisual();film=c.CreateSpriteVisual();light=c.CreateSpriteVisual();geometry=NativeCornerGeometry::Shape{c};
            auto gradient=c.CreateLinearGradientBrush();gradient.StartPoint({0,0});gradient.EndPoint({0,1});
            gradient.ColorStops().Append(c.CreateColorGradientStop(0,color(dark?53:100)));
            gradient.ColorStops().Append(c.CreateColorGradientStop(.42f,color(dark?16:28)));
            gradient.ColorStops().Append(c.CreateColorGradientStop(1,color(dark?23:40,255,238,220)));film.Brush(gradient);
            radial=c.CreateRadialGradientBrush();radial.ColorStops().Append(c.CreateColorGradientStop(0,color(dark?40:25,255,239,218)));radial.ColorStops().Append(c.CreateColorGradientStop(.6f,color(dark?12:8,255,239,218)));radial.ColorStops().Append(c.CreateColorGradientStop(1,color(0)));
            radial.MappingMode(CompositionMappingMode::Absolute);radial.EllipseRadius({120*scale,120*scale});light.Brush(radial);
            film.Clip(c.CreateGeometricClip(geometry));light.Clip(c.CreateGeometricClip(geometry));root.Children().InsertAtBottom(film);root.Children().InsertAtTop(light);rim=c.CreateShapeVisual();edgeGeometry=NativeCornerGeometry::Shape{c};edgeGeometry.Offset({.5f*scale,.5f*scale});
            auto edge=c.CreateSpriteShape(edgeGeometry);edge.StrokeBrush(c.CreateColorBrush(color(static_cast<BYTE>(NativeContour::Band(NativeContour::Kind::Selection).a*255))));edge.StrokeThickness(scale);rim.Shapes().Append(edge);
            root.Children().InsertAtTop(rim);
            viewportRoot=c.CreateContainerVisual();viewportClip=c.CreateInsetClip();viewportRoot.Clip(viewportClip);viewportRoot.Children().InsertAtTop(root);
            if(region.constrained){maskRoot=c.CreateContainerVisual();parentGeometry=NativeCornerGeometry::Shape{c};maskRoot.Clip(c.CreateGeometricClip(parentGeometry));maskRoot.Children().InsertAtTop(viewportRoot);parent.Children().InsertAtTop(maskRoot);}
            else parent.Children().InsertAtTop(viewportRoot);lastDpi=scale;lastDark=dark;lastMenu=menu;
            if(menu){menuBrush=c.CreateColorBrush(color(0));film.Brush(menuBrush);light.IsVisible(false);rim.IsVisible(false);}
        }
        if(parentGeometry){auto const &mask=region.parentMask;parentGeometry.Offset({mask.rect.left*scale,mask.rect.top*scale});parentGeometry.Set({(mask.rect.right-mask.rect.left)*scale,(mask.rect.bottom-mask.rect.top)*scale},mask.radiusX*scale);maskRoot.Size({std::max(0.f,mask.rect.right*scale),std::max(0.f,mask.rect.bottom*scale)});}
        auto extent=float2{std::max({0.f,region.bounds.right,region.viewport.right})*scale,std::max({0.f,region.bounds.bottom,region.viewport.bottom})*scale};
        viewportRoot.Size(extent);viewportClip.LeftInset(std::max(0.f,region.viewport.left*scale));viewportClip.TopInset(std::max(0.f,region.viewport.top*scale));viewportClip.RightInset(std::max(0.f,extent.x-region.viewport.right*scale));viewportClip.BottomInset(std::max(0.f,extent.y-region.viewport.bottom*scale));
        if(menu&&menuBrush&&(fresh||memcmp(&menuTint,&lastMenuTint,sizeof(menuTint))!=0)){menuBrush.Color(color(static_cast<BYTE>(menuTint.a*255),static_cast<BYTE>(menuTint.r*255),static_cast<BYTE>(menuTint.g*255),static_cast<BYTE>(menuTint.b*255)));lastMenuTint=menuTint;}
        auto r=region.bounds;float w=(r.right-r.left)*scale,h=(r.bottom-r.top)*scale;
        bool motionChanged=lastMotion!=motion;bool boundsChanged=fresh||!wasActive||motionChanged||lastRadius!=region.radius||geometry.generation!=NativeCornerPolicy::Generation()||memcmp(&r,&last,sizeof(r))!=0;
        if(boundsChanged&&!fresh&&motion){NativeInteractionMotion::Vector(c,root,L"Offset",{r.left*scale,r.top*scale,0},120);
            geometry.Animate({w,h},region.radius*scale,120,NativeInteractionMotion::Ease(c));
            edgeGeometry.Animate({std::max(0.f,w-scale),std::max(0.f,h-scale)},std::max(0.f,region.radius-.5f)*scale,120,NativeInteractionMotion::Ease(c));
        }else if(boundsChanged){root.StopAnimation(L"Offset");root.Offset({r.left*scale,r.top*scale,0});geometry.Stop();edgeGeometry.Stop();geometry.Set({w,h},region.radius*scale);edgeGeometry.Set({std::max(0.f,w-scale),std::max(0.f,h-scale)},std::max(0.f,region.radius-.5f)*scale);}
        root.Size({w,h});
        // Keep the film large enough while the shared clip interpolates, including
        // brief gaps between rows. Re-entry retargets the existing visual.
        float fw=std::max(w,(last.right-last.left)*scale),fh=std::max(h,(last.bottom-last.top)*scale);
        film.Size({fw,fh});light.Size({fw,fh});rim.Size({fw,fh});
        // Animate the light, rather than repainting every row at pointer rate.
        float2 center=motion?float2{(point.x-r.left)*scale,(point.y-r.top)*scale}:float2{w/2,h/2};
        auto now=GetTickCount64();bool moveLight=fresh||!wasActive||motionChanged||boundsChanged||(motion&&now-lastLightAt>=16&&std::hypot(point.x-lastLight.x,point.y-lastLight.y)>.75f);
        if(moveLight&&motion&&wasActive){auto a=c.CreateVector2KeyFrameAnimation();a.InsertExpressionKeyFrame(0,L"this.StartingValue");a.InsertKeyFrame(1,center,NativeInteractionMotion::Ease(c));a.Duration(std::chrono::milliseconds(180));radial.StartAnimation(L"EllipseCenter",a);}
        else if(moveLight){radial.StopAnimation(L"EllipseCenter");radial.EllipseCenter(center);}
        if(moveLight){lastLight=point;lastLightAt=now;}
        if(!active&&motion){if(fresh)root.Opacity(0);NativeInteractionMotion::Opacity(c,root,1,opacityMs);}else if(!motion||fresh){root.StopAnimation(L"Opacity");root.Opacity(1);}
        active=true;last=r;lastRadius=region.radius;lastMotion=motion;
    }
};
