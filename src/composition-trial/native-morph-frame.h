#pragma once
#include "native-contour.h"
// Retained rounded frame: geometry changes, raster text/icons never stretch.
struct NativeMorphFrame {
    ContainerVisual root{nullptr},content{nullptr};ShapeVisual rim{nullptr};SpriteVisual backdrop{nullptr};
    NativeCornerGeometry::Shape clip{nullptr},outer{nullptr},fringe{nullptr};
    float unit=1;
    CompositionColorBrush fill{nullptr},edge{nullptr},rimBrush{nullptr};
    NativePanelShadowVisual shadow;
    static Windows::UI::Color Color(D2D1_COLOR_F c){return {static_cast<BYTE>(c.a*255),static_cast<BYTE>(c.r*255),static_cast<BYTE>(c.g*255),static_cast<BYTE>(c.b*255)};}
    void Release(){shadow.Release();if(root&&root.Parent())root.Parent().Children().Remove(root);root=nullptr;content=nullptr;rim=nullptr;backdrop=nullptr;clip=nullptr;outer=nullptr;fringe=nullptr;fill=nullptr;edge=nullptr;rimBrush=nullptr;}
    void Create(Graphics &g,ContainerVisual const &parent,float2 maximum,float2 size,float radius,D2D1_COLOR_F tint,bool dark,CompositionBrush const &blur,float pixelScale=1,bool visible=true,
        float borderWidth=0,D2D1_COLOR_F borderInk={}){
        unit=(borderWidth>0?borderWidth:pixelScale)*.5f;
        auto c=g.compositor;root=c.CreateContainerVisual();root.Size(maximum);root.IsVisible(visible);parent.Children().InsertAtTop(root);
        clip=NativeCornerGeometry::Shape{c};clip.Size(size);clip.CornerRadius({radius,radius});
        // Clip the backdrop only. Clipping the already-antialiased outline at
        // the same edge multiplies its corner coverage for a second time.
        if(blur){backdrop=c.CreateSpriteVisual();backdrop.BorderMode(CompositionBorderMode::Soft);backdrop.Size(maximum);backdrop.Brush(blur);backdrop.Clip(c.CreateGeometricClip(clip));root.Children().InsertAtBottom(backdrop);}
        rim=c.CreateShapeVisual();rim.Size(maximum);root.Children().InsertAtTop(rim);
        edge=c.CreateColorBrush(Color(borderWidth>0?borderInk:NativeContour::Band(NativeContour::Kind::Surface,dark)));
        fill=c.CreateColorBrush(Color(tint));
        auto body=c.CreateSpriteShape(clip);body.FillBrush(fill);rim.Shapes().Append(body);
        if(borderWidth<=0){
            rimBrush=c.CreateColorBrush(Color(NativeContour::Colors(NativeContour::Kind::Surface,dark).rim));
            fringe=NativeCornerGeometry::Shape{c};fringe.Offset({-.5f*unit,-.5f*unit});fringe.Size({size.x+unit,size.y+unit});fringe.CornerRadius({radius+.5f*unit,radius+.5f*unit});
            auto outside=c.CreateSpriteShape(fringe);outside.StrokeBrush(rimBrush);outside.StrokeThickness(unit);rim.Shapes().Append(outside);
        }
        outer=NativeCornerGeometry::Shape{c};outer.Offset({unit,unit});outer.Size({std::max(0.f,size.x-2*unit),std::max(0.f,size.y-2*unit)});outer.CornerRadius({std::max(0.f,radius-unit),std::max(0.f,radius-unit)});
        auto shape=c.CreateSpriteShape(outer);shape.StrokeBrush(edge);shape.StrokeThickness(unit*2);rim.Shapes().Append(shape);
        // Foreground snapshots and live controls still follow the animated
        // rounded crop, independently of the antialiased perimeter.
        content=c.CreateContainerVisual();content.BorderMode(CompositionBorderMode::Soft);content.Size(maximum);content.Clip(c.CreateGeometricClip(clip));root.Children().InsertAtTop(content);
    }
    template<class Target>static void Vector2(Compositor const &c,Target const &object,wchar_t const *key,float2 end,int ms){auto a=c.CreateVector2KeyFrameAnimation();a.InsertExpressionKeyFrame(0,L"this.StartingValue");a.InsertKeyFrame(1,end,NativeInteractionMotion::Ease(c));a.Duration(std::chrono::milliseconds(ms));object.StartAnimation(key,a);}
    void SetSize(float2 size,float radius){
        auto set=[](auto &geometry,float2 end,float r){
            geometry.Stop();geometry.Set(end,r);
        };
        set(clip,size,radius);
        set(outer,{std::max(0.f,size.x-2*unit),std::max(0.f,size.y-2*unit)},std::max(0.f,radius-unit));
        if(fringe)set(fringe,{size.x+unit,size.y+unit},radius+.5f*unit);
        if(shadow.visual){
            shadow.visual.StopAnimation(L"Size");shadow.visual.Size(shadow.Bounds(size));
        }
    }
    void Animate(Compositor const &c,float2 end,float radius,D2D1_COLOR_F tint,int ms){
        clip.Animate(end,radius,ms,NativeInteractionMotion::Ease(c));
        if(shadow.visual)Vector2(c,shadow.visual,L"Size",shadow.Bounds(end),ms);
        outer.Animate({std::max(0.f,end.x-2*unit),std::max(0.f,end.y-2*unit)},std::max(0.f,radius-unit),ms,NativeInteractionMotion::Ease(c));
        if(fringe)fringe.Animate({end.x+unit,end.y+unit},radius+.5f*unit,ms,NativeInteractionMotion::Ease(c));
        auto color=c.CreateColorKeyFrameAnimation();color.InsertExpressionKeyFrame(0,L"this.StartingValue");color.InsertKeyFrame(1,Color(tint),NativeInteractionMotion::Ease(c));color.Duration(std::chrono::milliseconds(ms));fill.StartAnimation(L"Color",color);
    }
};
