#pragma once
// Exact r2 production recipe, full original header SHA256 156ADAA2BD60F4909E4703F38A7BBFC1673C1E6776AD93B03AFB60C7E619565A.
namespace LegacyHighGlass {
using Recipe=NativeGlassMaterial::Recipe;
inline constexpr Recipe For(NativeMaterial tier,bool dark,NativeTranslucency level=NativeTranslucency::Medium)
{
    if(level==NativeTranslucency::Low)return {dark?0x1e1e22u:0xfafafcu,1.f,0.f,1.f,1.f,0.f};
    if(level==NativeTranslucency::High){
        Recipe high{dark?0x32343cu:0xf8faffu,dark?.32f:.42f,4.f,
            dark?2.15f:2.10f,dark?1.24f:1.10f,dark?.020f:.014f};
        switch(tier){
        case NativeMaterial::Dock: high.opacity=dark?.27f:.075f;break;
        case NativeMaterial::Panel: high.opacity=dark?.30f:.35f;break;
        case NativeMaterial::Card: high.opacity=dark?.32f:.30f;break;
        case NativeMaterial::Bar: high.opacity=dark?.32f:.38f;break;
        default: break;
        }
        return high;
    }
    if(tier==NativeMaterial::Card)
        return {dark?0x202020u:0xffffffu,dark?.50f:.60f,26.f,1.35f,1.f,0.f};

    Recipe value{dark?0x2c2c30u:0xf6f6fau,dark?.56f:.68f,dark?22.f:24.f,
        dark?1.90f:1.85f,dark?1.18f:1.06f,dark?.032f:.022f};
    switch(tier){
    case NativeMaterial::Bar: value.opacity=dark?.56f:.62f;break;
    case NativeMaterial::Panel: value.opacity=dark?.52f:.56f;value.blur=26;break;
    case NativeMaterial::Dock: value.opacity=dark?.48f:.12f;value.blur=18;break;
    default: break;
    }
    return value;
}

}
