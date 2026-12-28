#pragma once
// A finite refresh of the transparent desktop content. Composition owns all
// interpolation; the one cleanup timer exists only for the active 180ms pulse.
namespace NativeDesktopRefresh {
enum class Style { Items, LegacyVeil };
inline Style ReadStyle(std::wstring_view configured){return configured==L"legacy-veil"?Style::LegacyVeil:Style::Items;}
inline constexpr int DurationMs=180, CleanupSlackMs=32;
inline constexpr UINT_PTR CleanupTimer=0x5246;
struct Motion {
    Visual target{nullptr};HWND receiver=nullptr;ULONGLONG until=0;float restored=1;
    Motion()=default;Motion(Motion const &)=delete;Motion &operator=(Motion const &)=delete;
    ~Motion(){Reset();}
    bool Active()const{return bool(target);}
    bool Begin(HWND owner,Visual const &visual,float finalValue){
        if(!owner||!visual){Reset();return false;}
        // Replacing the same animated property preserves its compositor-side
        // StartingValue. Switching owners restores the previous target first.
        if(target&&(target!=visual||receiver!=owner))Reset();
        if(!SetTimer(owner,CleanupTimer,DurationMs+CleanupSlackMs,nullptr)){Reset();return false;}
        target=visual;receiver=owner;restored=finalValue;until=GetTickCount64()+DurationMs+CleanupSlackMs;
        return true;
    }
    void Reset()noexcept{
        auto old=std::exchange(target,Visual{nullptr});auto owner=std::exchange(receiver,nullptr);until=0;
        if(owner)KillTimer(owner,CleanupTimer);
        if(old)try{old.StopAnimation(L"Opacity");old.Opacity(restored);}catch(...){}
    }
    bool Tick(){if(!target||GetTickCount64()<until)return false;Reset();return true;}
};
inline void Items(Compositor const &compositor,Visual const &visual){
    auto flash=compositor.CreateScalarKeyFrameAnimation();
    flash.Duration(std::chrono::milliseconds(DurationMs));
    flash.InsertExpressionKeyFrame(0,L"this.StartingValue");
    flash.InsertKeyFrame(.12f,0);flash.InsertKeyFrame(.35f,0);flash.InsertKeyFrame(1,1);
    visual.StartAnimation(L"Opacity",flash);
}
}
