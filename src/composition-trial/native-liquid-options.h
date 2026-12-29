#pragma once
#include <type_traits>
#include "../shared/liquid-glass-availability.h"
// Stored under preferences.liquidGlass. Missing or inactive options do not
// change the old material, allocate a map or keep a compositor brush alive.
struct NativeLiquidOptions {
    bool enabled=false;
    int refraction=45;
    float edgeWidth=18,blur=12;
    int highlight=55;
    bool operator==(NativeLiquidOptions const &) const=default;

    static NativeLiquidOptions Read(JsonObject const &preferences) {
        auto v=preferences?preferences.TryLookup(L"liquidGlass"):nullptr;
        if(!v||v.ValueType()!=JsonValueType::Object)return {};
        auto obj=v.GetObject();
        auto read=[&]<typename T>(wchar_t const *key,T fallback,int lo,int hi){
            double n=Num(obj,key,fallback);
            if(!std::isfinite(n))return fallback;
            if constexpr(std::is_integral_v<T>)if(std::trunc(n)!=n)return fallback;
            return static_cast<T>(std::clamp(n,double(lo),double(hi)));
        };
        return {MagicLiquidGlassAvailable && Bool(obj,L"enabled"),read(L"refraction",45,0,100),read(L"edgeWidth",18.f,1,40),
                read(L"blur",12.f,0,40),read(L"highlight",55,0,100)};
    }

    // The host also sends an appearance update outside a board snapshot.
    // Merge only material keys. Never advance the layout revision or replace
    // unrelated preferences with a partial packet.
    static bool ApplyAppearance(JsonObject const &preferences,JsonObject const &incoming){
        if(!preferences||!incoming)return false;
        bool changed=false;
        if(auto level=incoming.TryLookup(L"translucency");level&&level.ValueType()==JsonValueType::Number){
            double n=level.GetNumber();
            if((n==0||n==1||n==2)&&n!=Num(preferences,L"translucency",1)){
                preferences.Insert(L"translucency",level);changed=true;
            }
        }
        if(auto glass=incoming.TryLookup(L"liquidGlass");glass&&glass.ValueType()==JsonValueType::Object){
            auto before=Read(preferences),after=Read(incoming);
            if(before!=after){
                preferences.Insert(L"liquidGlass",glass);
                changed|=before.enabled||after.enabled;
            }
        }
        return changed;
    }
};
