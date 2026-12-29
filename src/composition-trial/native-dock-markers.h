#pragma once

namespace NativeDockMarkers {
inline constexpr std::chrono::milliseconds Duration{180};

inline auto Ease(Compositor const &c) {
    return c.CreateCubicBezierEasingFunction({.22f, .7f}, {.24f, 1.f});
}

inline float2 Size(bool vertical, float length, float scale) {
    return vertical ? float2{3 * scale, length * scale} : float2{length * scale, 3 * scale};
}

struct Style {
    float2 size{};
    Windows::UI::Color color{};
    float opacity = 0;
};

struct Mark {
    SpriteVisual visual{nullptr};
    ContainerVisual hoverLayer{nullptr};
    float3 hoverOffset{};
    ImplicitAnimationCollection hoverEffects{nullptr};
    CompositionColorBrush brush{nullptr};
    Style style{};
    bool animated = false,circular=false;

    static CompositionGeometricClip CircleClip(Compositor const &c,float2 size={}){
        auto ellipse=c.CreateEllipseGeometry();ellipse.Center(size/2);ellipse.Radius(size/2);return c.CreateGeometricClip(ellipse);
    }

    void Attach(Compositor const &c, ContainerVisual const &parent,bool round=false) {
        if (visual) return;
        visual = c.CreateSpriteVisual();circular=round;if(circular)visual.Clip(CircleClip(c));
        visual.AnchorPoint({.5f, .5f});
        visual.Opacity(0);
        brush = c.CreateColorBrush(style.color);
        visual.Brush(brush);
        hoverLayer = c.CreateContainerVisual();
        hoverLayer.Children().InsertAtTop(visual);
        parent.Children().InsertAtTop(hoverLayer);
    }

    void Shift(ImplicitAnimationCollection const &animations,float3 next) {
        if (!hoverLayer) return;
        bool snapped = false;
        if (hoverEffects != animations) {
            hoverLayer.ImplicitAnimations(animations);
            hoverEffects = animations;
            snapped = !animations;
        }
        if (snapped) hoverLayer.StopAnimation(L"Offset");
        if (snapped || hoverOffset != next) hoverLayer.Offset(next);
        hoverOffset = next;
    }

    void SetStyle(Compositor const &c, Style next, bool motion) {
        // An ordinary shell snapshot must not restart or snap an in-flight animation.
        bool settle = animated && !motion;
        if (settle || style.size != next.size) {
            if(circular){
                auto ellipse=visual.Clip().as<CompositionGeometricClip>().Geometry().as<CompositionEllipseGeometry>();
                for(auto property:{L"Center",L"Radius"}){
                    if(motion){auto radius=c.CreateVector2KeyFrameAnimation();radius.InsertExpressionKeyFrame(0,L"this.StartingValue");radius.InsertKeyFrame(1,next.size/2,Ease(c));radius.Duration(Duration);radius.StopBehavior(AnimationStopBehavior::SetToFinalValue);ellipse.StartAnimation(property,radius);}
                    else{ellipse.StopAnimation(property);if(std::wstring_view(property)==L"Center")ellipse.Center(next.size/2);else ellipse.Radius(next.size/2);}
                }
            }
            if (motion) {
                auto size = c.CreateVector2KeyFrameAnimation();
                size.InsertExpressionKeyFrame(0, L"this.StartingValue");
                size.InsertKeyFrame(1, next.size, Ease(c));
                size.Duration(Duration);
                size.StopBehavior(AnimationStopBehavior::SetToFinalValue);
                visual.StartAnimation(L"Size", size);
            } else {
                visual.StopAnimation(L"Size");
                visual.Size(next.size);
            }
        }
        if (settle || style.color != next.color) {
            if (motion) {
                auto color = c.CreateColorKeyFrameAnimation();
                color.InsertExpressionKeyFrame(0, L"this.StartingValue");
                color.InsertKeyFrame(1, next.color, Ease(c));
                color.Duration(Duration);
                color.StopBehavior(AnimationStopBehavior::SetToFinalValue);
                brush.StartAnimation(L"Color", color);
            } else {
                brush.StopAnimation(L"Color");
                brush.Color(next.color);
            }
        }
        if (settle || style.opacity != next.opacity) {
            if (motion) {
                auto alpha = c.CreateScalarKeyFrameAnimation();
                alpha.InsertExpressionKeyFrame(0, L"this.StartingValue");
                alpha.InsertKeyFrame(1, next.opacity, Ease(c));
                alpha.Duration(Duration);
                alpha.StopBehavior(AnimationStopBehavior::SetToFinalValue);
                visual.StartAnimation(L"Opacity", alpha);
            } else {
                visual.StopAnimation(L"Opacity");
                visual.Opacity(next.opacity);
            }
        }
        style = next;
        animated = motion;
    }
};

enum class ProgressState { Normal, Paused, Error, Indeterminate };

struct ProgressValue {
    double position=0, duration=1, updated=0, rate=0;
    ProgressState state=ProgressState::Normal;
    bool operator==(ProgressValue const &) const = default;

    double PositionAt(double now) const {
        const auto elapsed=updated>0?std::max(0.,now-updated):0.;
        return std::min(duration,position+elapsed*rate);
    }
};

struct Progress {
    ShapeVisual visual{nullptr};
    CompositionRoundedRectangleGeometry groove{nullptr},fill{nullptr};
    CompositionColorBrush grooveBrush{nullptr},fillBrush{nullptr};
    std::optional<ProgressValue> previous;
    float length=0,thickness=0;
    bool vertical=false;

    void Sync(Compositor const &c,ContainerVisual const &layer,float3 center,float extent,float depth,bool rotate,
              Windows::UI::Color color,std::optional<ProgressValue> const &next) {
        if(!next){
            if(previous&&visual){fill.StopAnimation(L"Size");visual.IsVisible(false);}
            previous.reset();
            return;
        }
        if(!visual){
            visual=c.CreateShapeVisual();
            groove=c.CreateRoundedRectangleGeometry();
            fill=c.CreateRoundedRectangleGeometry();
            auto trackShape=c.CreateSpriteShape(groove),fillShape=c.CreateSpriteShape(fill);
            grooveBrush=c.CreateColorBrush();fillBrush=c.CreateColorBrush();
            trackShape.FillBrush(grooveBrush);fillShape.FillBrush(fillBrush);
            visual.Shapes().Append(trackShape);visual.Shapes().Append(fillShape);
            layer.Children().InsertAtTop(visual);
        }
        grooveBrush.Color({74,color.R,color.G,color.B});
        fillBrush.Color(color);
        visual.Offset({center.x-(rotate?depth:extent)/2,center.y-(rotate?extent:depth)/2,0});
        visual.IsVisible(true);

        if(previous==next&&length==extent&&thickness==depth&&vertical==rotate)return;
        previous=next;length=extent;thickness=depth;vertical=rotate;
        const auto size=[&](float fillLength){return rotate?float2{depth,fillLength}:float2{fillLength,depth};};
        const auto radius=float2{depth/2,depth/2};
        visual.Size(size(extent));groove.Size(size(extent));groove.CornerRadius(radius);
        const bool busy=next->state==ProgressState::Indeterminate;
        const auto now=std::chrono::duration<double,std::milli>(std::chrono::system_clock::now().time_since_epoch()).count();
        const auto position=next->PositionAt(now);
        const auto filled=busy?extent/3:static_cast<float>(position/next->duration)*extent;
        const auto offset=busy?(extent-filled)/2:0.f;
        fill.StopAnimation(L"Size");
        fill.Offset(rotate?float2{0,offset}:float2{offset,0});
        fill.CornerRadius(radius);fill.Size(size(filled));
        if(next->rate>0&&!busy&&filled<extent){
            auto remaining=(next->duration-position)/next->rate;
            if(remaining>=1.&&remaining<=86400000.){
                auto advance=c.CreateVector2KeyFrameAnimation();
                advance.InsertKeyFrame(0,size(filled));
                int pixels=std::clamp(static_cast<int>(extent-filled),1,128);
                advance.InsertKeyFrame(1,size(extent),c.CreateStepEasingFunction(pixels));
                advance.Duration(std::chrono::milliseconds(static_cast<int64_t>(remaining)));
                advance.StopBehavior(AnimationStopBehavior::SetToFinalValue);
                fill.StartAnimation(L"Size",advance);
            }
        }
    }
};

struct Anchor {
    std::wstring_view id;
    float3 point;
    Windows::UI::Color dotColor;
    bool running;
    float opacity;
};

struct Frame {
    double foregroundHwnd = 0;
    bool show = false;
    bool motion = false;
    std::optional<Anchor> active, previous;
};

struct Foreground {
    Mark line;
    std::wstring owner, side;
    float dpi = 0;
    float3 point{};
    bool sliding = false;
};
}
