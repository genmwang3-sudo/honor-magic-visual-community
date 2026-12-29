#pragma once
#include "native-corner-policy.h"
#include <windows.graphics.interop.h>
#include <winrt/Windows.Graphics.h>

// One immutable path description feeds D2D paint and Composition masks. Entries
// contain commands, never panel-sized pixels. No render callback or frame timer.
namespace NativeCornerGeometry {
inline constexpr size_t EntryLimit=96,NominalEntryBytes=1024,CommandBudget=EntryLimit*NominalEntryBytes;
struct Sink {
    ID2D1GeometrySink *sink;D2D1_POINT_2F current{},start{};D2D1_BEZIER_SEGMENT pending{};bool buffered=false;
    static D2D1_POINT_2F Point(NativeContinuousCorners::Point p){return {float(p.x),float(p.y)};}
    static D2D1_POINT_2F Mid(D2D1_POINT_2F a,D2D1_POINT_2F b){return {(a.x+b.x)*.5f,(a.y+b.y)*.5f};}
    void Flush(){if(buffered){sink->AddBezier(pending);buffered=false;}}
    void Move(NativeContinuousCorners::Point p){Flush();current=Point(p);sink->BeginFigure(current,D2D1_FIGURE_BEGIN_FILLED);}
    void Line(NativeContinuousCorners::Point p){Flush();current=Point(p);sink->AddLine(current);}
    void Bezier(NativeContinuousCorners::Point a,NativeContinuousCorners::Point b,NativeContinuousCorners::Point c){Flush();start=current;pending={Point(a),Point(b),Point(c)};current=pending.point3;buffered=true;}
    void Arc(NativeContinuousCorners::Point p,double radius){
        auto end=Point(p);bool empty=end.x==current.x&&end.y==current.y;
        bool shoulder=buffered&&(pending.point1.x!=start.x||pending.point1.y!=start.y||pending.point2.x!=start.x||pending.point2.y!=start.y||current.x!=start.x||current.y!=start.y);
        if(empty&&shoulder){
            // A 100% corner has two shoulders and no central arc. D2D drops
            // that arc, and WUC also mishandles a placeholder zero cubic at
            // the closed seam. Split the preceding shoulder exactly at t=.5:
            // three real cubics per corner, the identical contour and G2 joins.
            auto a=Mid(start,pending.point1),b=Mid(pending.point1,pending.point2),c=Mid(pending.point2,current),d=Mid(a,b),e=Mid(b,c),f=Mid(d,e);
            sink->AddBezier({a,d,f});sink->AddBezier({e,c,current});buffered=false;
        }else{
            Flush();if(empty)sink->AddBezier({current,current,end});
            else sink->AddArc({end,{float(radius),float(radius)},0,D2D1_SWEEP_DIRECTION_CLOCKWISE,D2D1_ARC_SIZE_SMALL});
        }
        current=end;
    }
    void Close(){Flush();sink->EndFigure(D2D1_FIGURE_END_CLOSED);}
};
inline com_ptr<ID2D1PathGeometry> Build(ID2D1Factory *factory,D2D1_RECT_F r,float radius,double smoothing){
    com_ptr<ID2D1PathGeometry> path;check_hresult(factory->CreatePathGeometry(path.put()));
    com_ptr<ID2D1GeometrySink> sink;check_hresult(path->Open(sink.put()));sink->SetFillMode(D2D1_FILL_MODE_WINDING);
    auto m=NativeContinuousCorners::Measure(r.right-r.left,r.bottom-r.top,radius,smoothing);
    Sink writer{sink.get()};NativeContinuousCorners::Path(writer,r.left,r.top,std::max(0.f,r.right-r.left),std::max(0.f,r.bottom-r.top),m);
    check_hresult(sink->Close());return path;
}
using Key=std::tuple<uintptr_t,float,float,float,float,float,double>;
struct Entry {com_ptr<ID2D1PathGeometry> path;uint64_t age=0;};
inline thread_local std::map<Key,Entry> paths;
inline thread_local uint64_t age=0;
inline void Clear(){paths.clear();}
inline com_ptr<ID2D1PathGeometry> Path(ID2D1Factory *factory,D2D1_RECT_F r,float radius,double smoothing=NativeCornerPolicy::Smoothing()){
    if(!std::isfinite(r.left)||!std::isfinite(r.top)||!std::isfinite(r.right)||!std::isfinite(r.bottom))r={};
    if(!std::isfinite(radius))radius=0;
    radius=float(NativeContinuousCorners::Measure(r.right-r.left,r.bottom-r.top,radius,smoothing).radius);smoothing=NativeContinuousCorners::Smoothing(smoothing);
    Key key{reinterpret_cast<uintptr_t>(factory),r.left,r.top,r.right,r.bottom,radius,smoothing};
    if(auto found=paths.find(key);found!=paths.end()){found->second.age=++age;return found->second.path;}
    auto path=Build(factory,r,radius,smoothing);
    while(paths.size()>=EntryLimit){auto oldest=std::min_element(paths.begin(),paths.end(),[](auto const&a,auto const&b){return a.second.age<b.second.age;});paths.erase(oldest);}
    paths.emplace(key,Entry{path,++age});return path;
}
inline com_ptr<ID2D1PathGeometry> Path(ID2D1DeviceContext *dc,D2D1_RECT_F r,float radius){com_ptr<ID2D1Factory> f;dc->GetFactory(f.put());return Path(f.get(),r,radius);}
inline void Fill(ID2D1DeviceContext *dc,D2D1_RECT_F r,float radius,ID2D1Brush *brush){if(r.right>r.left&&r.bottom>r.top)dc->FillGeometry(Path(dc,r,radius).get(),brush);}
inline void Stroke(ID2D1DeviceContext *dc,D2D1_RECT_F r,float radius,ID2D1Brush *brush,float width=1,ID2D1StrokeStyle *style=nullptr){if(r.right>r.left&&r.bottom>r.top&&width>0)dc->DrawGeometry(Path(dc,r,radius).get(),brush,width,style);}
inline void FillRounded(ID2D1DeviceContext *dc,D2D1_ROUNDED_RECT const&r,ID2D1Brush *brush){if(NativeCornerPolicy::Asset())dc->FillRoundedRectangle(r,brush);else Fill(dc,r.rect,std::min(r.radiusX,r.radiusY),brush);}
inline void StrokeRounded(ID2D1DeviceContext *dc,D2D1_ROUNDED_RECT const&r,ID2D1Brush *brush,float width=1,ID2D1StrokeStyle *style=nullptr){if(NativeCornerPolicy::Asset())dc->DrawRoundedRectangle(r,brush,width,style);else Stroke(dc,r.rect,std::min(r.radiusX,r.radiusY),brush,width,style);}
inline HRGN GuardedRegion(int left,int top,int right,int bottom,int diameterX,int diameterY){
    // HRGN is a binary input envelope, not a visual AA mask. Every smooth
    // shoulder lies inside the original circular corner; preserve a three
    // physical pixel guard for shared arc AA and fractional translations.
    constexpr int guard=3;
    return CreateRoundRectRgn(left-guard,top-guard,right+guard,bottom+guard,diameterX+2*guard,diameterY+2*guard);
}

// The public Microsoft Win32 Composition sample uses this exact interop pair.
// The geometry stays immutable while the compositor holds it. Another factory
// is explicitly unsupported rather than returning a resource from the wrong one.
struct Source:implements<Source,Windows::Graphics::IGeometrySource2D,ABI::Windows::Graphics::IGeometrySource2DInterop>{
    com_ptr<ID2D1Geometry> geometry;
    inline static std::atomic<size_t> live=0;
    explicit Source(com_ptr<ID2D1Geometry> const&value):geometry(value){++live;}
    ~Source(){--live;}
    HRESULT __stdcall GetGeometry(ID2D1Geometry **value)noexcept final{if(!value)return E_POINTER;geometry.copy_to(value);return S_OK;}
    HRESULT __stdcall TryGetGeometryUsingFactory(ID2D1Factory*,ID2D1Geometry **value)noexcept final{if(!value)return E_POINTER;*value=nullptr;return E_NOTIMPL;}
};
inline thread_local com_ptr<ID2D1Factory> compositionFactory;
inline CompositionPath Composition(float2 size,float radius,float2 offset={}){
    if(!compositionFactory)check_hresult(D2D1CreateFactory(D2D1_FACTORY_TYPE_MULTI_THREADED,compositionFactory.put()));
    auto path=Path(compositionFactory.get(),{offset.x,offset.y,offset.x+size.x,offset.y+size.y},radius);
    // WUC interpolation needs matching command types as well as counts. Keep
    // D2D's exact arc contour for paint/input, but normalize the retained path
    // with D2D's own arc-to-cubic conversion before mixing it with shoulders.
    com_ptr<ID2D1PathGeometry> canonical;check_hresult(compositionFactory->CreatePathGeometry(canonical.put()));
    com_ptr<ID2D1GeometrySink> sink;check_hresult(canonical->Open(sink.put()));
    check_hresult(path->Simplify(D2D1_GEOMETRY_SIMPLIFICATION_OPTION_CUBICS_AND_LINES,nullptr,.0001f,sink.get()));check_hresult(sink->Close());
    return CompositionPath(make<Source>(canonical.as<ID2D1Geometry>()));
}
inline bool SystemSupportsPaths(){
    // Path animation has a documented OS defect on Win10 20H2 and below. Keep
    // the pre-existing round geometry/animation path on systems before Win11.
    static bool supported=[]{OSVERSIONINFOW info{sizeof(info)};auto version=reinterpret_cast<LONG(WINAPI*)(OSVERSIONINFOW*)>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"RtlGetVersion"));return version&&version(&info)>=0&&info.dwBuildNumber>=22000;}();
    return supported;
}
inline bool CanMorph(){return NativeCornerPolicy::PathsSupported();}
struct Shape {
    CompositionPathGeometry path{nullptr};CompositionRoundedRectangleGeometry legacy{nullptr};
    float2 size{},radius{},offset{};float requestedRadius=0;uint64_t generation=0;
    Shape(std::nullptr_t=nullptr){}
    explicit Shape(Compositor const&c){if(CanMorph())path=c.CreatePathGeometry();else legacy=c.CreateRoundedRectangleGeometry();}
    static Shape From(CompositionGeometry const&value){
        Shape result;if(auto curve=value.try_as<CompositionPathGeometry>()){
            result.path=curve;auto values=curve.Properties();values.TryGetVector2(L"MagicCornerSize",result.size);values.TryGetVector2(L"MagicCornerRadius",result.radius);values.TryGetVector2(L"MagicCornerOffset",result.offset);values.TryGetScalar(L"MagicCornerRequestedRadius",result.requestedRadius);
            float version=-1;values.TryGetScalar(L"MagicCornerGeneration",version);if(version>=0&&version<16777216&&version==float(NativeCornerPolicy::Generation()))result.generation=NativeCornerPolicy::Generation();
        }
        else {result.legacy=value.as<CompositionRoundedRectangleGeometry>();result.size=result.legacy.Size();result.radius=result.legacy.CornerRadius();result.requestedRadius=std::min(result.radius.x,result.radius.y);result.offset=result.legacy.Offset();}
        return result;
    }
    explicit operator bool()const{return bool(path)||bool(legacy);}
    operator CompositionGeometry()const{return path?path.as<CompositionGeometry>():legacy.as<CompositionGeometry>();}
    Shape&operator=(std::nullptr_t){path=nullptr;legacy=nullptr;size={};radius={};offset={};requestedRadius=0;generation=0;return *this;}
    CompositionGeometry Geometry()const{return static_cast<CompositionGeometry>(*this);}
    void Remember(){if(path){auto values=path.Properties();values.InsertVector2(L"MagicCornerSize",size);values.InsertVector2(L"MagicCornerRadius",radius);values.InsertVector2(L"MagicCornerOffset",offset);values.InsertScalar(L"MagicCornerRequestedRadius",requestedRadius);values.InsertScalar(L"MagicCornerGeneration",float(generation));}}
    void Refresh(){
        if(path){path.Path(Composition(size,std::min(radius.x,radius.y),offset));generation=NativeCornerPolicy::Generation();}
        else if(legacy){legacy.Offset(offset);legacy.Size(size);legacy.CornerRadius(radius);generation=NativeCornerPolicy::Generation();}
        Remember();
    }
    void Set(float2 value,float r){
        value={std::max(0.f,value.x),std::max(0.f,value.y)};float previousRequested=requestedRadius;requestedRadius=std::isfinite(r)?std::max(0.f,r):0;
        r=std::min({requestedRadius,value.x/2,value.y/2});float2 corners{r,r};
        if(value==size&&corners==radius&&generation==NativeCornerPolicy::Generation()){if(previousRequested!=requestedRadius)Remember();return;}
        size=value;radius=corners;Refresh();
    }
    float2 Size()const{return size;}
    void Size(float2 value){Set(value,requestedRadius);}
    float2 CornerRadius()const{return radius;}
    void CornerRadius(float2 value){Set(size,std::min(value.x,value.y));}
    float2 Offset()const{return offset;}
    void Offset(float2 value){if(value==offset&&generation==NativeCornerPolicy::Generation())return;offset=value;Refresh();}
    void Stop(){if(path)path.StopAnimation(L"Path");else if(legacy){legacy.StopAnimation(L"Size");legacy.StopAnimation(L"CornerRadius");}}
    AnimationController TryGetAnimationController(wchar_t const*property)const{return path?path.TryGetAnimationController(L"Path"):legacy.TryGetAnimationController(property);}
    void Animate(float2 end,float r,int ms,CompositionEasingFunction const&ease){
        if(ms<=0){Stop();Set(end,r);return;}
        requestedRadius=std::max(0.f,r);r=std::min({requestedRadius,end.x/2,end.y/2});
        if(path){
            auto a=path.Compositor().CreatePathKeyFrameAnimation();a.InsertExpressionKeyFrame(0,L"this.StartingValue");
            a.InsertKeyFrame(1,Composition(end,r,offset),ease);a.Duration(std::chrono::milliseconds(ms));
            path.StartAnimation(L"Path",a);size=end;radius={r,r};generation=NativeCornerPolicy::Generation();Remember();
        }else{
            auto c=legacy.Compositor();auto a=c.CreateVector2KeyFrameAnimation();a.InsertExpressionKeyFrame(0,L"this.StartingValue");a.InsertKeyFrame(1,end,ease);a.Duration(std::chrono::milliseconds(ms));legacy.StartAnimation(L"Size",a);
            auto b=c.CreateVector2KeyFrameAnimation();b.InsertExpressionKeyFrame(0,L"this.StartingValue");b.InsertKeyFrame(1,{r,r},ease);b.Duration(std::chrono::milliseconds(ms));legacy.StartAnimation(L"CornerRadius",b);size=end;radius={r,r};generation=NativeCornerPolicy::Generation();
        }
    }
};
}
