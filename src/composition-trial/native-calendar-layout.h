#pragma once
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <string>

namespace NativeCalendarLayout {
inline constexpr float BaseHeight=494,Header=96,Footer=54;
struct Plan {
    float width,height,scale,dayHeight,gridTop,gridBottom;
    Plan(float w,float h,float lapExtra=0):width(w),height(h),scale(std::clamp((std::min(h,BaseHeight)-152-(lapExtra>0&&h<BaseHeight+28?56.f:0.f))/342,.20f,1.f)),
        dayHeight(std::max(28.f,44*scale)),gridTop(Y(160)),gridBottom(h-70){}
    float Y(float y)const{return Header+(y-Header)*scale;}
    float Column(int i)const{return 18+i*(width-36)/7;}
    D2D1_RECT_F Day(int index,float offset=0)const {
        auto x=Column(index%7),y=gridTop+index/7*dayHeight-offset;
        return {x,y,Column(index%7+1)-2,y+dayHeight-2};
    }
    D2D1_RECT_F Week(int i)const{return {Column(i),Y(134),Column(i+1)-2,Y(156)};}
    D2D1_RECT_F Tab(int i)const {
        float slot=(width-36-44-24)/3;
        float x=i<3?18+i*(slot+8):width-62;
        return {x,height-Footer,i<3?x+slot:width-18,height-16};
    }
    D2D1_RECT_F Field(bool hours)const {
        float cell=std::min(90.f,(width-92)/2),middle=width/2;
        return hours?D2D1_RECT_F{middle-cell-22,Y(180),middle-22,Y(250)}:
                     D2D1_RECT_F{middle+12,Y(180),middle+12+cell,Y(250)};
    }
};
inline int Days(int y,int m){
    using namespace std::chrono;
    if(y<1601||y>9998||m<1||m>12)return 0;
    return static_cast<unsigned>((year{y}/month{static_cast<unsigned>(m)}/last).day());
}
inline int Lead(int y,int m,int first){
    using namespace std::chrono;
    return (static_cast<int>(weekday{sys_days{year{y}/month{static_cast<unsigned>(m)}/1}}.c_encoding())-std::clamp(first,0,6)+7)%7;
}
inline void MoveMonth(int& y,int& m,int delta){
    auto value=std::clamp<long long>(static_cast<long long>(y)*12+m-1+delta,1601*12,9998*12+11);
    y=static_cast<int>(value/12);m=static_cast<int>(value%12+1);
}
inline double Elapsed(double sample,double frequency,double now){
    if(!std::isfinite(sample)||!std::isfinite(now)||!std::isfinite(frequency)||frequency<=0||now<=sample)return 0;
    return std::clamp((now-sample)*1000/frequency,0.,315360000000.);
}
inline double Remaining(double ms,bool running,double sample,double frequency,double now){
    return std::max(0.,ms-(running?Elapsed(sample,frequency,now):0));
}
inline double StopwatchValue(double ms,bool running,double sample,double frequency,double now){
    return std::max(0.,ms+(running?Elapsed(sample,frequency,now):0));
}
inline std::wstring Two(uint64_t n){return (n<10?L"0":L"")+std::to_wstring(n);}
inline std::wstring Countdown(double ms){
    auto s=static_cast<uint64_t>(std::ceil(std::clamp(ms,0.,359940000.)/1000));
    return (s>=3600?std::to_wstring(s/3600)+L":":L"")+Two(s/60%60)+L":"+Two(s%60);
}
inline std::wstring Stopwatch(double ms){
    auto cs=static_cast<uint64_t>(std::floor(std::clamp(ms,0.,315360000000.)/10));
    return (cs>=360000?std::to_wstring(cs/360000)+L":":L"")+Two(cs/6000%60)+L":"+Two(cs/100%60)+L"."+Two(cs%100);
}
inline unsigned Delay(bool visible,bool seconds,bool stopwatch,bool countdown,double left,unsigned millisecond,unsigned second){
    if(!visible)return 0;
    unsigned delay=seconds?1000-std::min(millisecond,999u):60000-std::min(second,59u)*1000-std::min(millisecond,999u);
    if(stopwatch)delay=std::min(delay,50u);
    if(countdown&&left>0)delay=std::min(delay,static_cast<unsigned>(std::clamp(std::fmod(std::max(0.,left-1),1000.)+1,1.,1000.)));
    return std::max(1u,delay);
}
}
