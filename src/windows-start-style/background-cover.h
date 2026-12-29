#pragma once
#include <windows.h>
#ifdef GetCurrentTime
#undef GetCurrentTime
#endif
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.UI.Core.h>
#include <winrt/Windows.UI.Xaml.h>
#include <winrt/Windows.UI.Xaml.Controls.h>
#include <winrt/Windows.UI.Xaml.Data.h>
#include <winrt/Windows.UI.Xaml.Media.h>
#include <winrt/Windows.UI.Xaml.Media.Animation.h>
#include <cmath>
#include <string>
#include <utility>
#include "protocol.h"

namespace MagicWindowsStartStyle {
// UI-thread-only, one finite animation layer owned by this lease. No local
// SetValue/ClearValue, shared Brush mutation, VSM change, or system-wide theme.
class BackgroundCover {
    using Border=winrt::Windows::UI::Xaml::Controls::Border;
    using Brush=winrt::Windows::UI::Xaml::Media::Brush;
    using Storyboard=winrt::Windows::UI::Xaml::Media::Animation::Storyboard;
    Border target{nullptr};Brush owned{nullptr};Storyboard story{nullptr};DWORD thread=0;double desiredOpacity=1;winrt::Windows::UI::Color desiredTint{};
    void CheckThread()const{if(thread&&thread!=GetCurrentThreadId())winrt::throw_hresult(RPC_E_WRONG_THREAD);}
    static bool PermittedBinding(Border const& value){
        auto expression=value.GetBindingExpression(Border::BackgroundProperty());
        // TwoWay demonstrably writes our animated Brush to the source. Ordinary
        // OneWay is not accepted until its changing base can be observed without
        // polling. TemplateBinding is independently tested, not treated as OneWay.
        return !expression;
    }
    static bool Identity(winrt::Windows::UI::Xaml::Media::Transform const& transform){
        if(!transform)return true;
        for(auto point:{winrt::Windows::Foundation::Point{0,0},winrt::Windows::Foundation::Point{1,0},winrt::Windows::Foundation::Point{0,1}}){auto actual=transform.TransformPoint(point);if(!std::isfinite(actual.X)||!std::isfinite(actual.Y)||std::abs(actual.X-point.X)>1e-6||std::abs(actual.Y-point.Y)>1e-6)return false;}return true;
    }    static Brush Recipe(Border const& value,Brush const& base,Level level,double opacity){
        using namespace winrt::Windows::UI;
        using namespace winrt::Windows::UI::Xaml;
        using namespace winrt::Windows::UI::Xaml::Media;
                if(auto solid=base.try_as<SolidColorBrush>()){
            if(!Identity(solid.Transform())||!Identity(solid.RelativeTransform()))throw winrt::hresult_error(E_NOTIMPL,L"acrylic-cannot-preserve-source-transform");
        }else if(!base.try_as<AcrylicBrush>())return nullptr;
        // XamlCompositionBrushBase explicitly rejects Transform and
        // RelativeTransform, including assigning null/identity. Never call its
        // restricted getters or setters. A nonidentity solid source is rejected.
        bool dark=value.ActualTheme()==ElementTheme::Dark;
        Color tint=level==Level::High?(dark?Color{255,50,52,60}:Color{255,248,250,255}):(dark?Color{255,32,32,32}:Color{255,255,255,255});
        AcrylicBrush result;result.TintColor(tint);result.FallbackColor(tint);result.TintOpacity(.8);result.BackgroundSource(AcrylicBackgroundSource::HostBackdrop);
        result.Opacity(opacity);return result;
    }
public:
    BackgroundCover()=default;
    BackgroundCover(BackgroundCover const&)=delete;BackgroundCover& operator=(BackgroundCover const&)=delete;
    ~BackgroundCover(){try{Stop();}catch(...){}}
    bool Active()const noexcept{return story!=nullptr;}
    auto ClockState()const{CheckThread();return story?story.GetCurrentState():winrt::Windows::UI::Xaml::Media::Animation::ClockState::Stopped;}
    Brush Owned()const{CheckThread();return owned;}
    Brush Base()const{CheckThread();return target?target.GetAnimationBaseValue(Border::BackgroundProperty()).try_as<Brush>():nullptr;}
    bool Verified()const{
        CheckThread();if(!target||!owned||!story||target.Background()!=owned)return false;
                auto actual=owned.Opacity();auto acrylic=owned.try_as<winrt::Windows::UI::Xaml::Media::AcrylicBrush>();if(!acrylic)return false;auto tint=acrylic.TintColor(),fallback=acrylic.FallbackColor();
        bool colors=tint.A==desiredTint.A&&tint.R==desiredTint.R&&tint.G==desiredTint.G&&tint.B==desiredTint.B&&fallback.A==tint.A&&fallback.R==tint.R&&fallback.G==tint.G&&fallback.B==tint.B;
        return colors&&std::abs(acrylic.TintOpacity()-.8)<=1e-6&&acrylic.BackgroundSource()==winrt::Windows::UI::Xaml::Media::AcrylicBackgroundSource::HostBackdrop&&std::isfinite(actual)&&actual>=0&&actual<=1&&std::abs(actual-desiredOpacity)<=1e-6;
    }
    bool Begin(Border const& next,double opacity,std::wstring& reason,Level level=Level::Medium){
        using namespace winrt::Windows::UI::Xaml;
        using namespace winrt::Windows::UI::Xaml::Media::Animation;
        using namespace winrt::Windows::Foundation;
        CheckThread();
        if(!next||!std::isfinite(opacity)||opacity<0||opacity>1){reason=L"invalid-background-opacity";return false;}
        if(!next.Dispatcher().HasThreadAccess()){reason=L"wrong-ui-thread";return false;}
        if(!PermittedBinding(next)){reason=L"binding-source-unsupported";return false;} // Before first write.
        if(story&&(target!=next||next.Background()!=owned)){reason=L"external-animation-won";return false;}
        // Windows.UI.Xaml can defer ThemeResource evaluation while this property
        // is animated: even GetAnimationBaseValue may still be the old theme.
        // Stop only our layer and require its readback before refreshing the base.
        // This entire replacement stays in one UI call, with no message pump.
        if(story&&!Stop()){reason=L"background-restore-pending";return false;}
        auto base=next.GetAnimationBaseValue(Border::BackgroundProperty()).try_as<Brush>();
        if(!base){reason=L"background-base-unsupported";return false;}
        if(next.Background()!=base){reason=L"external-animation-active";return false;}
        auto image=Recipe(next,base,level,opacity);if(!image){reason=L"brush-type-unsupported";return false;}
        ObjectAnimationUsingKeyFrames animation;animation.Duration(DurationHelper::FromTimeSpan(TimeSpan{10000}));
        DiscreteObjectKeyFrame frame;frame.KeyTime(KeyTimeHelper::FromTimeSpan(TimeSpan{0}));frame.Value(image);animation.KeyFrames().Append(frame);
        Storyboard::SetTarget(animation,next);Storyboard::SetTargetProperty(animation,L"Background");
        Storyboard replacement;replacement.Duration(DurationHelper::FromTimeSpan(TimeSpan{10000}));replacement.FillBehavior(FillBehavior::HoldEnd);
        replacement.RepeatBehavior(RepeatBehaviorHelper::FromCount(1));replacement.Children().Append(animation);
        target=next;owned=image;story=replacement;thread=GetCurrentThreadId();desiredOpacity=opacity;desiredTint=image.as<winrt::Windows::UI::Xaml::Media::AcrylicBrush>().TintColor();
        try{story.Begin();}catch(...){story=nullptr;owned=nullptr;target=nullptr;thread=0;throw;}
        reason=L"awaiting-background-readback";return true;
    }
    // Stop only our own layer. A newer local value, binding, theme resource or
    // another animation remains authoritative. No old effective value is written.
    bool Stop(){
        CheckThread();if(!story){owned=nullptr;target=nullptr;thread=0;return true;}
        story.Stop();bool released=target.Background()!=owned;
        if(!released)return false; // Keep responsibility until an actual readback.
        story=nullptr;owned=nullptr;target=nullptr;thread=0;return true;
    }
};
// Only for the explicitly matched, childless decorative AcrylicOverlay Border.
// Its background can be null. Opacity=0 hides that decoration without changing
// the main content, hit-testing, layout, or a window's transparency.
class OverlayCover {
    using Border=winrt::Windows::UI::Xaml::Controls::Border;
    using Storyboard=winrt::Windows::UI::Xaml::Media::Animation::Storyboard;
    Border target{nullptr};Storyboard story{nullptr};DWORD thread=0;
    void CheckThread()const{if(thread&&thread!=GetCurrentThreadId())winrt::throw_hresult(RPC_E_WRONG_THREAD);}
public:
    OverlayCover()=default;OverlayCover(OverlayCover const&)=delete;OverlayCover& operator=(OverlayCover const&)=delete;
    ~OverlayCover(){try{Stop();}catch(...){}}
    bool Active()const noexcept{return story!=nullptr;}
    auto ClockState()const{CheckThread();return story?story.GetCurrentState():winrt::Windows::UI::Xaml::Media::Animation::ClockState::Stopped;}
    bool Verified()const{CheckThread();return target&&story&&std::isfinite(target.Opacity())&&std::abs(target.Opacity())<=1e-6;}
    bool Begin(Border const& next,std::wstring& reason){
        using namespace winrt::Windows::UI::Xaml;
        using namespace winrt::Windows::UI::Xaml::Media::Animation;
        using namespace winrt::Windows::Foundation;
        CheckThread();if(!next||!next.Dispatcher().HasThreadAccess()){reason=L"wrong-ui-thread";return false;}
        if(next.Child()){reason=L"overlay-has-content";return false;}
        if(next.GetBindingExpression(UIElement::OpacityProperty())){reason=L"overlay-binding-unsupported";return false;}
        if(story){reason=L"overlay-already-owned";return Verified();}
        auto base=winrt::unbox_value<double>(next.GetAnimationBaseValue(UIElement::OpacityProperty()));
        if(!std::isfinite(base)||std::abs(next.Opacity()-base)>1e-6){reason=L"overlay-external-animation";return false;}
        DoubleAnimation animation;animation.To(0.0);animation.Duration(DurationHelper::FromTimeSpan(TimeSpan{10000}));animation.EnableDependentAnimation(true);
        Storyboard::SetTarget(animation,next);Storyboard::SetTargetProperty(animation,L"Opacity");
        Storyboard replacement;replacement.Duration(DurationHelper::FromTimeSpan(TimeSpan{10000}));replacement.FillBehavior(FillBehavior::HoldEnd);replacement.RepeatBehavior(RepeatBehaviorHelper::FromCount(1));replacement.Children().Append(animation);
        target=next;story=replacement;thread=GetCurrentThreadId();try{story.Begin();}catch(...){target=nullptr;story=nullptr;thread=0;throw;}reason=L"awaiting-overlay-readback";return true;
    }
    bool Stop(){CheckThread();if(!story){target=nullptr;thread=0;return true;}story.Stop();if(story.GetCurrentState()!=winrt::Windows::UI::Xaml::Media::Animation::ClockState::Stopped)return false;story=nullptr;target=nullptr;thread=0;return true;}
};
}