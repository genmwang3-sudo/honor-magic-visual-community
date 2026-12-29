#pragma once
#include <algorithm>
#include <cmath>

// Unrounded, backend-independent geometry. Keep Arc as an arc in the native
// path: rounding SVG coordinates to three decimals loses the stated G2 joins.
namespace NativeContinuousCorners {
inline constexpr double DefaultSmoothing=.6;
inline double Smoothing(double value){return std::isfinite(value)?std::clamp(value,0.,1.):DefaultSmoothing;}
struct Point {double x=0,y=0;};
inline Point operator+(Point a,Point b){return {a.x+b.x,a.y+b.y};}
inline Point operator-(Point a,Point b){return {a.x-b.x,a.y-b.y};}
inline Point operator*(Point a,double s){return {a.x*s,a.y*s};}
struct Cubic {
    Point p0,p1,p2,p3;
    Point At(double t)const{double u=1-t;return p0*(u*u*u)+p1*(3*u*u*t)+p2*(3*u*t*t)+p3*(t*t*t);}
    Point Derivative(double t)const{double u=1-t;return (p1-p0)*(3*u*u)+(p2-p1)*(6*u*t)+(p3-p2)*(3*t*t);}
    Point SecondDerivative(double t)const{return (p2-p1*2+p0)*(6*(1-t))+(p3-p2*2+p1)*(6*t);}
    double Curvature(double t)const{auto a=Derivative(t),b=SecondDerivative(t);double speed=std::hypot(a.x,a.y);return speed>0?std::abs(a.x*b.y-a.y*b.x)/(speed*speed*speed):0;}
};
struct Metrics {
    double radius=0,smoothing=0,reach=0,theta=0,intercept=0,control=0,x=0,y=0;
    bool Smooth()const{return radius>0&&smoothing>0;}
    Cubic Shoulder()const{return {{reach,0},{control,0},{intercept,0},{x,y}};}
    double InsetAt(double position)const{
        if(radius<=0||position>=reach)return 0;
        position=std::max(0.,position);
        if(Smooth()&&position<y)return Shoulder().At(std::cbrt(position/y)).x;
        if(Smooth()&&position>x){
            // Reflect the same shoulder, solving its monotone x coordinate.
            // Used only while building a retained AA/shadow mask, never per frame.
            auto curve=Shoulder();double lo=0,hi=1,t=(reach-position)/(reach-x);
            for(int i=0;i<12;i++){
                auto p=curve.At(t);double error=p.x-position;if(std::abs(error)<radius*1e-12)return p.y;
                if(error>0)lo=t;else hi=t;
                double derivative=curve.Derivative(t).x,next=derivative? t-error/derivative:(lo+hi)*.5;
                t=next>lo&&next<hi?next:(lo+hi)*.5;
            }
            return curve.At(t).y;
        }
        return radius-std::sqrt(std::max(0.,2*radius*position-position*position));
    }
    // Distance for a point known to be outside the shape, expressed as its
    // distances from the two nearest rectangle edges. The circular portion is
    // exact; only the short shoulder needs a bracketed closest-point solve.
    double ExteriorDistance(double a,double b)const{
        if(a>=reach)return std::max(0.,-b);
        if(b>=reach)return std::max(0.,-a);
        if(a<b)std::swap(a,b);
        double dx=radius-a,dy=radius-b;
        if(!Smooth()||dx>=(radius-x)/(radius-y)*dy)return std::max(0.,std::hypot(dx,dy)-radius);
        auto curve=Shoulder();double lo=0,hi=1,t=std::clamp((reach-a)/(reach-x),0.,1.);
        for(int i=0;i<12;i++){
            auto p=curve.At(t),v=curve.Derivative(t),acceleration=curve.SecondDerivative(t);p=p-Point{a,b};
            double f=p.x*v.x+p.y*v.y;if(std::abs(f)<1e-11*std::max(1.,radius*radius))return std::hypot(p.x,p.y);
            if(f<0)lo=t;else hi=t;
            double derivative=v.x*v.x+v.y*v.y+p.x*acceleration.x+p.y*acceleration.y;
            double next=derivative>0?t-f/derivative:(lo+hi)*.5;t=next>lo&&next<hi?next:(lo+hi)*.5;
        }
        auto p=curve.At(t)-Point{a,b};return std::hypot(p.x,p.y);
    }
};
inline Metrics Corner(double radius,double smoothing){
    if(!std::isfinite(radius)||radius<=0)return {};
    double s=Smoothing(smoothing);
    if(s<=.001)return {radius,0,radius,0,radius,radius,radius,0};
    double theta=std::acos(-1.)*.25*s,u=std::tan(theta*.5);
    return {radius,s,(1+s)*radius,theta,radius*(1-u),radius*(1-u*.25*(1-3*u*u)),
        radius*(1-std::sin(theta)),radius*(1-std::cos(theta))};
}
inline Metrics Measure(double width,double height,double radius,double smoothing){
    if(!std::isfinite(width)||!std::isfinite(height)||width<=0||height<=0||!std::isfinite(radius)||radius<=0)return {};
    radius=std::min(radius,std::min(width,height)*.5);
    double room=std::max(0.,std::min(width,height)*.5/radius-1);
    return Corner(radius,std::min(Smoothing(smoothing),room));
}
// The first shoulder's vertical coordinate is exactly y*t^3. A closed-form
// inverse keeps pointer hit testing consistent without a sampling/CPU loop.
inline bool Contains(Metrics const &m,double width,double height,double x,double y){
    if(!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(width)||!std::isfinite(height)||width<=0||height<=0||x<0||y<0||x>=width||y>=height)return false;
    if(m.radius<=0)return true;
    double dx=std::min(x,width-x),dy=std::min(y,height-y);
    if(dx>=m.reach||dy>=m.reach)return true;
    if(dx<dy)std::swap(dx,dy);
    double boundary;
    if(m.Smooth()&&dy<m.y)boundary=m.Shoulder().At(std::cbrt(std::max(0.,dy/m.y))).x;
    else boundary=m.radius-std::sqrt(std::max(0.,2*m.radius*dy-dy*dy));
    return dx>=boundary;
}
template<class Sink>void Path(Sink &sink,double left,double top,double width,double height,Metrics const &m){
    double r=m.radius,p=m.reach,right=left+width,bottom=top+height;
    sink.Move({left+p,top});sink.Line({right-p,top});
    sink.Bezier({right-m.control,top},{right-m.intercept,top},{right-m.x,top+m.y});
    sink.Arc({right-m.y,top+m.x},r);
    sink.Bezier({right,top+m.intercept},{right,top+m.control},{right,top+p});
    sink.Line({right,bottom-p});
    sink.Bezier({right,bottom-m.control},{right,bottom-m.intercept},{right-m.y,bottom-m.x});
    sink.Arc({right-m.x,bottom-m.y},r);
    sink.Bezier({right-m.intercept,bottom},{right-m.control,bottom},{right-p,bottom});
    sink.Line({left+p,bottom});
    sink.Bezier({left+m.control,bottom},{left+m.intercept,bottom},{left+m.x,bottom-m.y});
    sink.Arc({left+m.y,bottom-m.x},r);
    sink.Bezier({left,bottom-m.intercept},{left,bottom-m.control},{left,bottom-p});
    sink.Line({left,top+p});
    sink.Bezier({left,top+m.control},{left,top+m.intercept},{left+m.y,top+m.x});
    sink.Arc({left+m.x,top+m.y},r);
    sink.Bezier({left+m.intercept,top},{left+m.control,top},{left+p,top});sink.Close();
}
}
