#pragma once

namespace NativeDesktopPlacement {
inline D2D1_RECT_F Cell(Board const &board,Place const &slot){
    return {board.originX+slot.x*board.stepX,board.originY+slot.y*board.stepY,
        board.originX+static_cast<float>(static_cast<double>(slot.x)+slot.w)*board.stepX-8*board.stepX/96,
        board.originY+static_cast<float>(static_cast<double>(slot.y)+slot.h)*board.stepY-8*board.stepY/96};
}

inline float GridRadius(D2D1_RECT_F rect){
    return std::clamp(std::min(rect.right-rect.left,rect.bottom-rect.top)*(22.f/170),0.f,22.f);
}

inline constexpr float GuideStroke=1.5f;
inline Windows::UI::Color GuideBorder(bool saver){return {static_cast<BYTE>(saver?255:199),255,255,255};}

struct Pointer {
    float2 point{},velocity{};
    ULONGLONG moved=0;
    std::wstring page;
    std::optional<POINT> target;

    void Track(float x,float y,ULONGLONG now,std::wstring const &currentPage){
        if(!moved||page!=currentPage){
            point={x,y};velocity={};moved=now;page=currentPage;target.reset();return;
        }
        if(point.x==x&&point.y==y)return;
        float seconds=std::max(.004f,(now-moved)*.001f);
        velocity=Velocity(now)*.65f+float2{(x-point.x)/seconds,(y-point.y)/seconds}*.35f;
        point={x,y};moved=now;
    }
    float2 Velocity(ULONGLONG now) const {
        if(!moved||now<=moved+45)return velocity;
        return velocity*std::pow(.0005f,(now-moved-45)*.001f);
    }
    static int Slot(double value,std::optional<LONG> previous,int max){
        if(std::isnan(value))value=0;
        if(previous&&std::abs(value-*previous)<=.58)return std::clamp(static_cast<int>(*previous),0,max);
        return static_cast<int>(std::round(std::clamp(static_cast<double>(value),0.,static_cast<double>(max))));
    }
    POINT Predict(float2 origin,Board const &board,Place const &group,ULONGLONG now,bool forecast) const {
        auto speed=forecast?Velocity(now):float2{};
        auto axis=[](float position,float step,float v){return position/step+std::clamp(v*.055f/step,-.36f,.36f);};
        auto previous=[&](bool y)->std::optional<LONG>{return target?std::optional(y?target->y:target->x):std::nullopt;};
        return {
            Slot(axis(origin.x-board.originX,board.stepX,speed.x),previous(false),std::max(0,board.gridColumns-group.w)),
            Slot(axis(origin.y-board.originY,board.stepY,speed.y),previous(true),std::max(0,board.gridRows-group.h))
        };
    }
};

// Keep containing-cell floor semantics and clamp before narrowing subpixel
// coordinates, including the screen area outside the projected grid.
inline int ContainingCell(double clientPixels,double dpi,double origin,double step,int count){
    double value=step>0&&dpi>0?std::floor((clientPixels*96./dpi-origin)/step):0.;
    return Pointer::Slot(value,{},count>1?count-1:0);
}

inline constexpr int TravelMs=320,SettleMs=340,FadeMs=150,GuideScaleMs=180;
inline constexpr float HiddenGuideScale=.975f;
inline constexpr UINT_PTR GuideIdleTimer=131,GuideHideTimer=132,SettleTimer=133;
struct Spring {
    float damping,frequency;
    Spring(float stiffness,float drag):damping(drag/2),frequency(std::sqrt(stiffness-damping*damping)){}
    float Position(float displacement,float velocity,float seconds) const {
        return std::exp(-damping*seconds)*(displacement*std::cos(frequency*seconds)+
            ((velocity+damping*displacement)/frequency)*std::sin(frequency*seconds));
    }
};
}
