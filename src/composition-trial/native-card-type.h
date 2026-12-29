#pragma once
#include "native-panel-type.h"
#include <algorithm>
#include <cmath>
// Card-local semantic prose sizes. The existing grid readability floor and
// uniform content transform still apply; DPI is applied only by the renderer.
namespace NativeCardType {
inline constexpr float Title=NativePanelType::Title,Body=NativePanelType::Body,Caption=NativePanelType::Caption;
inline constexpr float Metric=NativePanelType::Metric,Hero=NativePanelType::Hero;
inline constexpr int TitleWeight=600,BodyWeight=400,EmphasisWeight=500;
inline float ReadabilityFloor(float gridUnit){return std::max(8.5f,12.f*gridUnit);}
// Compatibility for built-in prose that still supplies a nominal numeric size.
// Large metrics, explicit custom-card sizes and fit-to-width values are exempt.
inline float Prose(float size){return size<=11.f?Caption:size<=14.f?Body:size<19.f?Title:size;}
inline float Font(float nominal,float floor,float scale,bool prose=true){
    float value=prose?Prose(nominal):nominal;
    return floor>0?std::max(value,floor/std::max(.01f,scale)):value;
}
}
