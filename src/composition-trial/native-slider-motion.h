#pragma once

namespace NativeSlider {
constexpr float Radius=10.f;
constexpr float ThumbRadius=8.25f;

inline float Position(D2D1_RECT_F centers,float fraction){
    return std::lerp(centers.left,centers.right,std::clamp(fraction,0.f,1.f));
}

inline float Fraction(D2D1_RECT_F centers,float x){
    return std::clamp((x-centers.left)/std::max(1.f,centers.right-centers.left),0.f,1.f);
}

inline D2D1_RECT_F Body(D2D1_RECT_F centers,float radius=Radius){
    float cy=(centers.top+centers.bottom)/2;
    return {centers.left-radius,cy-radius,centers.right+radius,cy+radius};
}

inline Windows::UI::Color Color(D2D1_COLOR_F color){
    return {static_cast<BYTE>(std::lround(color.a*255)),static_cast<BYTE>(std::lround(color.r*255)),
        static_cast<BYTE>(std::lround(color.g*255)),static_cast<BYTE>(std::lround(color.b*255))};
}

inline ScalarKeyFrameAnimation StepFollow(Compositor const &c){
    // The settings slider's 380/24 spring, evaluated once into retained keys.
    auto motion=c.CreateScalarKeyFrameAnimation();motion.Duration(std::chrono::milliseconds(340));
    auto linear=c.CreateLinearEasingFunction();motion.InsertExpressionKeyFrame(0,L"this.StartingValue");
    float frequency=std::sqrt(380.f-144.f);
    for(int i=1;i<20;++i){float t=i/20.f,seconds=t*.34f;
        float tail=std::exp(-12.f*seconds)*(std::cos(frequency*seconds)+12.f/frequency*std::sin(frequency*seconds));
        motion.InsertExpressionKeyFrame(t,L"destination + (this.StartingValue - destination) * "+std::to_wstring(tail),linear);
    }
    motion.InsertExpressionKeyFrame(1,L"destination",linear);return motion;
}
inline ScalarKeyFrameAnimation Follow(Compositor const &c,bool dragging){
    auto motion=c.CreateScalarKeyFrameAnimation();
    auto linear=c.CreateLinearEasingFunction();
    const float seconds=dragging?.30f:.48f,rate=dragging?18.f:11.f;
    motion.Duration(std::chrono::milliseconds(dragging?300:480));
    motion.InsertExpressionKeyFrame(0,L"this.StartingValue");
    constexpr int samples=16;
    for(int i=1;i<samples;++i){
        float t=static_cast<float>(i)/samples;
        float tail=std::exp(-rate*seconds*t);
        motion.InsertExpressionKeyFrame(t,L"destination + (this.StartingValue - destination) * "+std::to_wstring(tail),linear);
    }
    motion.InsertExpressionKeyFrame(1,L"destination",linear);
    return motion;
}
}

// Only the progress and inset knob animate. Clips, icon labels and panel
// textures remain retained while input retargets the compositor animation.
struct NativeSliderVisual {
    ShapeVisual root{nullptr};
    CompositionPropertySet state{nullptr};
    CompositionRoundedRectangleGeometry rail{nullptr};
    CompositionColorBrush railBrush{nullptr},stepBrush{nullptr};
    D2D1_COLOR_F stepInk{1,1,1,.55f};
    CompositionColorGradientStop fillTop{nullptr},fillBottom{nullptr};
    InsetClip viewport{nullptr};
    ScalarKeyFrameAnimation drag{nullptr},rest{nullptr};
    float3 layoutOffset{};
    float2 bodyPixels{};
    float clipRadius=0,displayedTarget=0;
    bool held=false,allowMotion=true,stepped=false;

    void Place(ContainerVisual const &parent,float inset=0){
        if(!root||!parent)return;
        if(root.Parent()!=parent){
            if(auto previous=root.Parent())previous.Children().Remove(root);
            parent.Children().InsertAtTop(root);
        }
        root.Offset({layoutOffset.x-inset,layoutOffset.y-inset,0});
    }

    void Release(){
        if(root)if(auto parent=root.Parent())parent.Children().Remove(root);
        *this={};
    }

    void Mount(Compositor const &c,float value){
        using namespace NativeSlider;
        root=c.CreateShapeVisual();
        root.BorderMode(CompositionBorderMode::Soft);
        state=c.CreatePropertySet();
        state.InsertScalar(L"Progress",value);
        state.InsertScalar(L"KnobScale",1);
        state.InsertScalar(L"RailHeight",2*Radius);
        state.InsertScalar(L"Travel",1);
        state.InsertScalar(L"KnobRadius",ThumbRadius);

        rail=c.CreateRoundedRectangleGeometry();
        auto fill=c.CreateRoundedRectangleGeometry();
        auto shadow=c.CreateEllipseGeometry();
        auto knob=c.CreateEllipseGeometry();
        auto bind=[&](CompositionObject const &owner,wchar_t const *property,wchar_t const *expression){
            auto animation=c.CreateExpressionAnimation(expression);
            animation.SetReferenceParameter(L"g",state);
            owner.StartAnimation(property,animation);
        };
        bind(rail,L"CornerRadius",L"Vector2(g.RailHeight / 2, g.RailHeight / 2)");
        bind(fill,L"CornerRadius",L"Vector2(g.RailHeight / 2, g.RailHeight / 2)");
        bind(fill,L"Size",L"Vector2(g.RailHeight + g.Travel * Clamp(g.Progress, 0, 1), g.RailHeight)");
        bind(shadow,L"Center",L"Vector2(g.RailHeight / 2 + g.Travel * Clamp(g.Progress, 0, 1), g.RailHeight * 0.54)");
        bind(knob,L"Center",L"Vector2(g.RailHeight / 2 + g.Travel * Clamp(g.Progress, 0, 1), g.RailHeight / 2)");
        bind(shadow,L"Radius",L"Vector2(g.KnobRadius * g.KnobScale + g.RailHeight * 0.015, g.KnobRadius * g.KnobScale + g.RailHeight * 0.015)");
        bind(knob,L"Radius",L"Vector2(g.KnobRadius * g.KnobScale, g.KnobRadius * g.KnobScale)");

        auto add=[&](CompositionGeometry const &geometry,CompositionBrush const &brush){
            auto shape=c.CreateSpriteShape(geometry);
            shape.FillBrush(brush);
            root.Shapes().Append(shape);
        };
        railBrush=c.CreateColorBrush();
        auto filled=c.CreateLinearGradientBrush();
        filled.StartPoint({0,0});filled.EndPoint({0,1});
        fillTop=c.CreateColorGradientStop(0,{});
        fillBottom=c.CreateColorGradientStop(1,{});
        filled.ColorStops().Append(fillTop);
        filled.ColorStops().Append(fillBottom);
        add(rail,railBrush);
        add(fill,filled);
        if(stepped){
            stepBrush=c.CreateColorBrush(Color(stepInk));
            for(int i=0;i<8;++i){auto dot=c.CreateEllipseGeometry();
                auto center=L"Vector2(g.RailHeight / 2 + g.Travel * "+std::to_wstring(i/7.f)+L", g.RailHeight / 2)";
                bind(dot,L"Center",center.c_str());bind(dot,L"Radius",L"Vector2(g.RailHeight * 0.07, g.RailHeight * 0.07)");add(dot,stepBrush);
            }
        }
        add(shadow,c.CreateColorBrush(Color(D2D1::ColorF(0,0,0,.18f))));
        add(knob,c.CreateColorBrush(Color(D2D1::ColorF(0xffffff))));
        viewport=c.CreateInsetClip();
        root.Clip(viewport);
        displayedTarget=value;
    }

    void Target(float value,bool pressing,bool motion){
        if(!root)return;
        value=std::clamp(value,0.f,1.f);
        if(value==displayedTarget&&pressing==held&&motion==allowMotion)return;
        allowMotion=motion;
        if(!motion){
            state.StopAnimation(L"Progress");
            state.StopAnimation(L"KnobScale");
            state.InsertScalar(L"Progress",value);
            state.InsertScalar(L"KnobScale",1);
        }else{
            auto c=root.Compositor();
            if(value!=displayedTarget||pressing!=held){
                auto &curve=pressing?drag:rest;
                if(!curve)curve=stepped&&!pressing?NativeSlider::StepFollow(c):NativeSlider::Follow(c,pressing);
                curve.SetScalarParameter(L"destination",value);
                state.StartAnimation(L"Progress",curve);
            }
            if(pressing!=held){
                auto press=c.CreateScalarKeyFrameAnimation();
                press.Duration(std::chrono::milliseconds(180));
                press.InsertExpressionKeyFrame(0,L"this.StartingValue");
                auto ease=c.CreateCubicBezierEasingFunction({.22f,1},{.36f,1});
                if(stepped&&!pressing){press.Duration(std::chrono::milliseconds(280));press.InsertKeyFrame(.45f,1.07f,ease);}
                press.InsertKeyFrame(1,pressing?.92f:1.f,ease);
                state.StartAnimation(L"KnobScale",press);
            }
        }
        held=pressing;
        displayedTarget=value;
    }

    void Sync(Compositor const &c,ContainerVisual const &parent,D2D1_RECT_F centers,D2D1_RECT_F clip,float scale,
              float value,bool enabled,bool pressing,bool motion,D2D1_COLOR_F track,D2D1_COLOR_F accent,
              float radius=NativeSlider::Radius){
        auto body=NativeSlider::Body(centers,radius);
        if(centers.right<=centers.left||body.left>=clip.right||body.right<=clip.left||
            body.top>=clip.bottom||body.bottom<=clip.top){
            if(root)root.IsVisible(false);
            return;
        }
        if(!root)Mount(c,value);
        layoutOffset={body.left*scale,body.top*scale,0};
        Place(parent);
        if(!root.IsVisible())root.IsVisible(true);
        auto pixels=float2{(body.right-body.left)*scale,2*radius*scale};
        if(bodyPixels!=pixels||clipRadius!=radius){
            root.Size(pixels);
            rail.Size(pixels);
            state.InsertScalar(L"RailHeight",pixels.y);
            state.InsertScalar(L"Travel",pixels.x-pixels.y);
            state.InsertScalar(L"KnobRadius",NativeSlider::ThumbRadius/NativeSlider::Radius*radius*scale);
            bodyPixels=pixels;clipRadius=radius;
        }
        viewport.LeftInset(std::max(0.f,clip.left-body.left)*scale);
        viewport.TopInset(std::max(0.f,clip.top-body.top)*scale);
        viewport.RightInset(std::max(0.f,body.right-clip.right)*scale);
        viewport.BottomInset(std::max(0.f,body.bottom-clip.bottom)*scale);
        railBrush.Color(NativeSlider::Color(track));
        if(stepBrush&&stepBrush.Color()!=NativeSlider::Color(stepInk))stepBrush.Color(NativeSlider::Color(stepInk));
        auto top=NativeSlider::Color(D2D1::ColorF(std::lerp(accent.r,1.f,.04f),std::lerp(accent.g,1.f,.04f),std::lerp(accent.b,1.f,.04f)));
        auto bottom=NativeSlider::Color(accent);
        if(fillTop.Color()!=top)fillTop.Color(top);
        if(fillBottom.Color()!=bottom)fillBottom.Color(bottom);
        root.Opacity(enabled?1.f:.48f);
        Target(value,pressing&&enabled,motion&&enabled);
    }
};
