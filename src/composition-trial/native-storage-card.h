#pragma once

namespace NativeStorageCard {
struct Gauge {
    static constexpr float Stroke=2.6f,Gap=7.f,TextSize=8.5f;
    float radius=20.f,center=150.f;
    D2D1_RECT_F TextBounds(float y)const{
        float inner=radius-Stroke/2-2;
        return {center-inner,y-inner,center+inner,y+inner};
    }
    float TextRight()const{return center-radius-Stroke/2-Gap;}
};
inline Gauge GaugeFor(NativePaint &paint){
    // The desktop text floor can enlarge the nominal percentage font. Measure
    // its widest value once so resource updates never resize the gauge.
    auto text=paint.CardTextLayout(L"100%",{0,0,160,64},Gauge::TextSize,600,DWRITE_TEXT_ALIGNMENT_CENTER,1);
    DWRITE_TEXT_METRICS metrics{};check_hresult(text->GetMetrics(&metrics));
    Gauge result;
    result.radius=std::max(20.f,std::hypot(metrics.widthIncludingTrailingWhitespace/2,metrics.height/2)+Gauge::Stroke/2+2);
    result.center=170-result.radius-Gauge::Stroke/2;
    return result;
}
}
