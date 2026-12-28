#pragma once
#include <dwmapi.h>
#include <numbers>

// A finite, non-activating Composition scene for a verified Dock window.
// Both directions use the same animation geometry and one captured texture.
namespace NativeWindowMotion {
inline constexpr size_t SnapshotLimit=3*1024*1024;
inline constexpr size_t MaxScenes=3, RetainedLimit=3;
inline constexpr unsigned RetainMs=5*60*1000;
inline constexpr DWORD RestoreFrameSettleMs=64;
inline constexpr int FunnelStrips=150;
inline constexpr wchar_t ShellBarClass[]=L"MagicCompositionNativeBar";

enum class Edge { Bottom, Top, Left, Right };
enum class Style { System, Scale, Funnel };
struct Profile {
    Style style=Style::System;
    unsigned milliseconds=0;
    explicit operator bool()const{return style!=Style::System;}
};
struct EffectTiming {
    std::wstring_view id;
    Style style;
    unsigned minimizeMs,restoreMs;
};
inline constexpr EffectTiming Effects[]{
    {L"scale",Style::Scale,245,0},
    {L"expand",Style::Scale,0,185},
    {L"genie",Style::Funnel,520,520}
};

inline Profile ReadProfile(JsonObject const &preferences,bool restore){
    if(!preferences)return {};
    auto value=preferences.TryLookup(L"windowMotion");
    auto motion=value&&value.ValueType()==JsonValueType::Object?value.GetObject():JsonObject{};
    auto id=Str(motion,restore?L"restore":L"minimize");
    // Missing properties use the approved preset. Unknown choices from a
    // newer app fall back to Windows instead of selecting an unrelated effect.
    if(id.empty())id=restore?L"expand":L"scale";
    double speed=Num(motion,L"playbackPercent",100);
    unsigned percent=speed==25||speed==50||speed==110||speed==120||speed==130||speed==140||speed==150?static_cast<unsigned>(speed):100;
    for(auto const &effect:Effects)if(effect.id==id){
        unsigned duration=restore?effect.restoreMs:effect.minimizeMs;
        return duration?Profile{effect.style,duration*100/percent}:Profile{};
    }
    return {};
}
inline Edge DockEdge(std::wstring_view side){
    if(side==L"Top")return Edge::Top;
    if(side==L"Left")return Edge::Left;
    if(side==L"Right")return Edge::Right;
    return Edge::Bottom;
}
struct DockPoint {
    float x=0,y=0,icon=0;
    Edge edge=Edge::Bottom;
    HMONITOR display=nullptr;
    float dpiScale=1;
    explicit operator bool()const{return display&&icon>=8;}
};
struct WindowIdentity {
    HWND hwnd=nullptr;
    DWORD pid=0,thread=0;
    static WindowIdentity Read(HWND hwnd){
        WindowIdentity result{hwnd};
        result.thread=GetWindowThreadProcessId(hwnd,&result.pid);
        return result;
    }
    bool Live()const{
        DWORD current=0;
        return hwnd&&pid&&thread&&GetWindowThreadProcessId(hwnd,&current)==thread&&current==pid;
    }
};
inline bool TopLevelCandidate(HWND hwnd,bool restoring=false,bool allowLayered=false){
    if(!hwnd||!IsWindow(hwnd)||GetAncestor(hwnd,GA_ROOT)!=hwnd||GetWindow(hwnd,GW_OWNER))return false;
    auto style=GetWindowLongPtrW(hwnd,GWL_EXSTYLE);
    if(style&(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW|WS_EX_TOPMOST|WS_EX_TRANSPARENT))return false;
    if(!allowLayered&&(style&WS_EX_LAYERED)){
        // Only documented constant-alpha opacity is provable here. Per-pixel,
        // color-keyed, unknown and partly transparent surfaces retain fallback.
        COLORREF key=0;BYTE alpha=0;DWORD attributes=0;
        if(!GetLayeredWindowAttributes(hwnd,&key,&alpha,&attributes)||attributes!=LWA_ALPHA||alpha!=255)return false;
    }
    DWORD pid=0;
    GetWindowThreadProcessId(hwnd,&pid);
    if(!pid||pid==GetCurrentProcessId())return false;
    DWORD cloak=0,affinity=0;
    // A minimized window may be app-cloaked. A restore can use its existing
    // verified texture, while shell/inherited cloaking still excludes it.
    if(SUCCEEDED(DwmGetWindowAttribute(hwnd,DWMWA_CLOAKED,&cloak,sizeof(cloak)))&&cloak&&
       !(restoring&&IsIconic(hwnd)&&cloak==DWM_CLOAKED_APP))return false;
    return !(GetWindowDisplayAffinity(hwnd,&affinity)&&affinity!=WDA_NONE);
}
inline bool VisualRect(HWND hwnd,RECT &rect){
    if(FAILED(DwmGetWindowAttribute(hwnd,DWMWA_EXTENDED_FRAME_BOUNDS,&rect,sizeof(rect)))&&!GetWindowRect(hwnd,&rect))return false;
    return rect.right>rect.left&&rect.bottom>rect.top;
}
inline RECT MaximizedFrame(RECT rect,RECT const &work,LONG borderX,LONG borderY){
    // Some apps expose their padded Win32 rectangle through DWM. Trim only a
    // maximized window whose excess fits inside the resize border on every edge.
    if(rect.left<=work.left&&rect.right>=work.right&&rect.top<=work.top&&rect.bottom>=work.bottom&&
       work.left-rect.left<=borderX&&rect.right-work.right<=borderX&&
       work.top-rect.top<=borderY&&rect.bottom-work.bottom<=borderY)return work;
    return rect;
}
inline bool MotionRect(HWND hwnd,RECT &rect){
    if(!VisualRect(hwnd,rect))return false;
    if(IsZoomed(hwnd)){
        MONITORINFO display{sizeof(display)};
        auto monitor=MonitorFromWindow(hwnd,MONITOR_DEFAULTTONULL);
        UINT dpi=GetDpiForWindow(hwnd);
        if(dpi&&monitor&&GetMonitorInfoW(monitor,&display)){
            LONG padding=GetSystemMetricsForDpi(SM_CXPADDEDBORDER,dpi);
            rect=MaximizedFrame(rect,display.rcWork,GetSystemMetricsForDpi(SM_CXSIZEFRAME,dpi)+padding,
                GetSystemMetricsForDpi(SM_CYSIZEFRAME,dpi)+padding);
        }
    }
    return true;
}
inline bool OnDockDisplay(RECT const &rect,DockPoint const &point){
    MONITORINFO info{sizeof(info)};
    if(!point||!GetMonitorInfoW(point.display,&info))return false;
    auto const &screen=info.rcMonitor;
    if(point.x<screen.left||point.x>=screen.right||point.y<screen.top||point.y>=screen.bottom)return false;
    RECT visible{};
    if(IntersectRect(&visible,&rect,&screen))return true;
    // Motion geometry is already in physical virtual-screen coordinates. A
    // verified Dock on another real display is a valid destination too.
    MONITORINFO source{sizeof(source)};
    auto display=MonitorFromRect(&rect,MONITOR_DEFAULTTONULL);
    return display&&GetMonitorInfoW(display,&source)&&IntersectRect(&visible,&rect,&source.rcMonitor);
}
inline HWND AboveApplicationWindows(HWND overlay){
    // A normal foreground window can move above HWND_TOP during the handoff.
    // Stay below every visible topmost window. Hidden system windows can
    // reject insertion after them even though their HWND is still valid.
    HWND after=HWND_TOPMOST;
    for(HWND window=GetTopWindow(nullptr);window;window=GetWindow(window,GW_HWNDNEXT)){
        if(!(GetWindowLongPtrW(window,GWL_EXSTYLE)&WS_EX_TOPMOST))break;
        if(window!=overlay&&IsWindowVisible(window))after=window;
    }
    return after;
}
inline std::optional<DockPoint> CenteredBottom(RECT const &rect,float dpiScale){
    auto display=MonitorFromRect(&rect,MONITOR_DEFAULTTONULL);
    MONITORINFO info{sizeof(info)};
    if(!display||!GetMonitorInfoW(display,&info))return {};
    auto const &screen=info.rcMonitor;
    float icon=40*dpiScale;
    DockPoint anchor{(screen.left+screen.right)*.5f,
        std::min(screen.bottom-icon*.5f,info.rcWork.bottom-icon*.5f-4*dpiScale),
        icon,Edge::Bottom,display,dpiScale};
    return OnDockDisplay(rect,anchor)?std::optional{anchor}:std::nullopt;
}
inline D2D1_RECT_F FloatRect(RECT const &r){
    return {static_cast<float>(r.left),static_cast<float>(r.top),static_cast<float>(r.right),static_cast<float>(r.bottom)};
}
inline D2D1_RECT_F AtIcon(DockPoint const &point,float portion){
    float half=point.icon*portion*.5f;
    return {point.x-half,point.y-half,point.x+half,point.y+half};
}
inline RECT Envelope(RECT const &source,DockPoint const &point){
    auto icon=AtIcon(point,1);
    return {std::min(source.left,static_cast<LONG>(std::floor(icon.left))),
        std::min(source.top,static_cast<LONG>(std::floor(icon.top))),
        std::max(source.right,static_cast<LONG>(std::ceil(icon.right))),
        std::max(source.bottom,static_cast<LONG>(std::ceil(icon.bottom)))};
}
inline float Clamp(float p){return std::clamp(p,0.f,1.f);}
inline float Smooth(float p){float t=Clamp(p);return t*t*(3-2*t);}
inline float Cubic(float p){
    float t=Clamp(p);
    return t<.5f?4*t*t*t:1-std::pow(2-2*t,3.f)/2;
}
inline float Quadratic(float p){
    float t=Clamp(p);
    return t<.5f?2*t*t:1-std::pow(2-2*t,2.f)/2;
}
inline D2D1_RECT_F ScaleBounds(D2D1_RECT_F const &source,DockPoint const &point,float progress){
    auto target=AtIcon(point,.48f);
    float t=Smooth(progress);
    return {std::lerp(source.left,target.left,t),std::lerp(source.top,target.top,t),
        std::lerp(source.right,target.right,t),std::lerp(source.bottom,target.bottom,t)};
}
inline bool VerticalTravel(Edge edge){return edge==Edge::Bottom||edge==Edge::Top;}
inline bool ReversedAxis(Edge edge){return edge==Edge::Top||edge==Edge::Left;}

// Rotate the same bottom-Dock curve to other edges. Reverse slice order
// separately so a top or left Dock never mirrors the actual window texture.
inline D2D1_RECT_F DockCoordinates(D2D1_RECT_F r,Edge edge){
    switch(edge){
        case Edge::Top:return {r.left,-r.bottom,r.right,-r.top};
        case Edge::Right:return {r.top,r.left,r.bottom,r.right};
        case Edge::Left:return {r.top,-r.right,r.bottom,-r.left};
        default:return r;
    }
}
inline D2D1_RECT_F ScreenCoordinates(D2D1_RECT_F r,Edge edge){
    if(edge==Edge::Left)return {-r.bottom,r.left,-r.top,r.right};
    return DockCoordinates(r,edge);
}
struct FunnelFrame {
    D2D1_RECT_F window,dock;
    float end,top,height,bend,gamma;
    Edge edge;
    FunnelFrame(D2D1_RECT_F const &source,DockPoint const &point,float progress):
        window(DockCoordinates(source,point.edge)),dock(DockCoordinates(AtIcon(point,1),point.edge)),
        end(std::max(dock.top+4*point.dpiScale,window.top+80*point.dpiScale)),
        top(std::lerp(window.top,end,Cubic((progress-.14f)/.86f))),
        height(std::max(0.f,std::lerp(window.bottom,end,Quadratic((progress-.08f)/.52f))-top)),
        bend(Cubic(progress/.42f)),gamma(std::lerp(1.f,.72f,1-std::pow(1-progress,2.f))),edge(point.edge){}
    D2D1_RECT_F Slice(int index,int count)const{
        if(ReversedAxis(edge))index=count-1-index;
        float from=static_cast<float>(index)/count,to=static_cast<float>(index+1)/count;
        float sliceStart=top+height*std::pow(from,gamma),sliceEnd=top+height*std::pow(to,gamma);
        float position=Clamp(((sliceStart+sliceEnd)*.5f-window.top)/(end-window.top));
        float taper=bend*(.5f-.5f*std::cos(std::numbers::pi_v<float>*position));
        auto row=D2D1::RectF(std::lerp(window.left,dock.left,taper),sliceStart,
            std::lerp(window.right,dock.right,taper),sliceEnd);
        return ScreenCoordinates(row,edge);
    }
};
inline float Opacity(Style style,float progress){
    return style==Style::Funnel?Clamp((1-progress)/.1f):1-Smooth((progress-.84f)/.16f);
}

struct Image {
    CompositionDrawingSurface surface{nullptr};
    size_t bytes=0;
};
inline Image Upload(Graphics &graphics,UINT width,UINT height,std::vector<BYTE> const &bytes,float radius=0){
    if(!width||!height||bytes.size()!=static_cast<size_t>(width)*height*4)throw hresult_invalid_argument();
    auto surface=graphics.composition.CreateDrawingSurface({static_cast<float>(width),static_cast<float>(height)},
        Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,
        Windows::Graphics::DirectX::DirectXAlphaMode::Premultiplied);
    auto drawing=surface.as<abiComposition::ICompositionDrawingSurfaceInterop>();
    com_ptr<ID2D1DeviceContext> dc;
    POINT offset{};
    check_hresult(drawing->BeginDraw(nullptr,__uuidof(ID2D1DeviceContext),dc.put_void(),&offset));
    struct DrawEnd {
        decltype(drawing) &drawingRef;
        bool finished=false;
        ~DrawEnd(){if(!finished)drawingRef->EndDraw();}
    } end{drawing};
    dc->SetDpi(96,96);
    dc->SetTransform(D2D1::Matrix3x2F::Translation(static_cast<float>(offset.x),static_cast<float>(offset.y)));
    dc->Clear(D2D1::ColorF(0,0));
    auto props=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED));
    com_ptr<ID2D1Bitmap1> bitmap;
    check_hresult(dc->CreateBitmap({width,height},bytes.data(),width*4,&props,bitmap.put()));
    auto rect=D2D1::RectF(0,0,static_cast<float>(width),static_cast<float>(height));
    if(radius>0){
        com_ptr<ID2D1Factory> factory;
        dc->GetFactory(factory.put());
        com_ptr<ID2D1RoundedRectangleGeometry> mask;
        check_hresult(factory->CreateRoundedRectangleGeometry(D2D1::RoundedRect(rect,radius,radius),mask.put()));
        dc->PushLayer(D2D1::LayerParameters(rect,mask.get()),nullptr);
        dc->DrawBitmap(bitmap.get(),rect,1,D2D1_INTERPOLATION_MODE_LINEAR);
        dc->PopLayer();
    }else dc->DrawBitmap(bitmap.get());
    end.finished=true;
    check_hresult(drawing->EndDraw());
    return {surface,bytes.size()};
}
struct Snapshot {
    WindowIdentity window;
    RECT visible{}, frame{};
    RECT placement{},outer{};
    Image image;
    ULONGLONG expires=0;
};
struct Scene {
    HWND overlay=nullptr;
    std::shared_ptr<Snapshot> snapshot;
    DockPoint anchor;
    RECT bounds{};
    Profile profile;
    bool opening=false,sourceClosed=false;
    float from=0;
    ULONGLONG deadline=0;
    DWORD began=0;
    Windows::UI::Composition::Desktop::DesktopWindowTarget target{nullptr};
    ContainerVisual scene{nullptr},body{nullptr};
    ScalarKeyFrameAnimation opacity{nullptr};
    struct StripMotion {
        ContainerVisual clip;
        SpriteVisual texture;
        Vector3KeyFrameAnimation shift,stretch;
        Vector2KeyFrameAnimation clipSize;
    };
    std::vector<StripMotion> strips;
    std::function<void()> releaseTransition;
    ~Scene(){
        if(target)try{target.Root(nullptr);}catch(...){}
        if(overlay)DestroyWindow(overlay);
        if(releaseTransition)releaseTransition();
    }
    static LRESULT CALLBACK Proc(HWND h,UINT msg,WPARAM w,LPARAM l){
        if(msg==WM_NCHITTEST)return HTTRANSPARENT;
        if(msg==WM_MOUSEACTIVATE)return MA_NOACTIVATE;
        if(msg==WM_ERASEBKGND)return 1;
        return DefWindowProcW(h,msg,w,l);
    }
    void BuildHost(Graphics &graphics){
        WNDCLASSW wc{};
        wc.hInstance=GetModuleHandleW(nullptr);
        wc.lpfnWndProc=Proc;
        wc.lpszClassName=L"MagicNativeWindowMotion";
        RegisterClassW(&wc);
        overlay=CreateWindowExW(WS_EX_TOPMOST|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_TRANSPARENT|WS_EX_NOREDIRECTIONBITMAP,
            wc.lpszClassName,L"",WS_POPUP,bounds.left,bounds.top,bounds.right-bounds.left,bounds.bottom-bounds.top,
            nullptr,nullptr,wc.hInstance,nullptr);
        if(!overlay)throw_last_error();
        BOOL disable=TRUE;
        DwmSetWindowAttribute(overlay,DWMWA_TRANSITIONS_FORCEDISABLED,&disable,sizeof(disable));
        check_hresult(graphics.compositor.as<abiComposition::Desktop::ICompositorDesktopInterop>()->CreateDesktopWindowTarget(
            overlay,FALSE,reinterpret_cast<abiComposition::Desktop::IDesktopWindowTarget**>(put_abi(target))));
        target.Root(scene);
    }
    bool ShowCover(){
        if(IsWindowVisible(overlay))return true;
        auto show=[&](HWND after){return SetWindowPos(overlay,after,bounds.left,bounds.top,
            bounds.right-bounds.left,bounds.bottom-bounds.top,SWP_NOACTIVATE|SWP_SHOWWINDOW|SWP_NOOWNERZORDER);};
        auto after=AboveApplicationWindows(overlay);
        if(show(after))return true;
        // A transient neighbor can disappear between enumeration and commit.
        // Retry once at the same group boundary, never above a surviving guard.
        auto error=GetLastError();
        if(error==ERROR_INVALID_WINDOW_HANDLE&&after!=HWND_TOPMOST&&!IsWindow(after)&&IsWindow(overlay)){
            auto next=AboveApplicationWindows(overlay);
            if(next!=after)return show(next)!=FALSE;
        }
        SetLastError(error);
        return false;
    }
    void Present(){
        if(!ShowCover())throw_last_error();
        began=GetTickCount();
        deadline=GetTickCount64()+profile.milliseconds+20;
    }
    static CompositionSurfaceBrush Brush(Compositor const &c,Image const &image){
        auto brush=c.CreateSurfaceBrush(image.surface);
        brush.Stretch(CompositionStretch::Fill);
        brush.BitmapInterpolationMode(CompositionBitmapInterpolationMode::Linear);
        return brush;
    }
    float Progress(float fraction)const{return std::lerp(from,opening?0.f:1.f,Clamp(fraction));}
    float CurrentProgress()const{return Progress(static_cast<DWORD>(GetTickCount()-began)/static_cast<float>(profile.milliseconds));}
    void PrepareAnimation(Graphics &graphics,bool detached=false){
        auto &c=graphics.compositor;
        scene=c.CreateContainerVisual();
        scene.Size({static_cast<float>(bounds.right-bounds.left),static_cast<float>(bounds.bottom-bounds.top)});
        if(!detached)BuildHost(graphics);
        auto area=FloatRect(snapshot->frame);
        float w=area.right-area.left,h=area.bottom-area.top;
        body=c.CreateContainerVisual();
        body.Size(scene.Size());
        scene.Children().InsertAtTop(body);
        auto brush=Brush(c,snapshot->image);
        auto linear=c.CreateLinearEasingFunction();
        auto smooth=c.CreateCubicBezierEasingFunction({1.f/3,0},{2.f/3,1});
        auto duration=std::chrono::milliseconds(profile.milliseconds);
        bool vertical=VerticalTravel(anchor.edge);
        bool funnel=profile.style==Style::Funnel;
        const int count=funnel?FunnelStrips:1;
        bool complete=from==(opening?1.f:0.f);
        const int frames=funnel?26:complete?1:18;
        strips.reserve(count);
        std::vector<FunnelFrame> shapes;
        if(funnel)for(int i=0;i<=frames;i++)shapes.emplace_back(area,anchor,Progress(static_cast<float>(i)/frames));
        for(int index=0;index<count;index++){
            auto strip=c.CreateContainerVisual();
            float start=static_cast<float>(index)/count,end=static_cast<float>(index+1)/count;
            float sw=vertical?w:w*(end-start),sh=vertical?h*(end-start):h;
            if(funnel)strip.Clip(c.CreateInsetClip());
            auto view=c.CreateSpriteVisual();
            view.Size({w,h});
            float3 sampleOrigin{vertical?0:w*start,vertical?h*start:0,0};
            // Scaling around this strip's source origin preserves its texture
            // mapping while the unscaled parent controls the destination clip.
            view.CenterPoint(sampleOrigin);
            view.Offset(-sampleOrigin);
            view.Brush(brush);
            strip.Children().InsertAtTop(view);
            body.Children().InsertAtTop(strip);
            auto shift=c.CreateVector3KeyFrameAnimation();
            auto stretch=c.CreateVector3KeyFrameAnimation();
            auto clipSize=funnel?c.CreateVector2KeyFrameAnimation():nullptr;
            // Consecutive clips share a small opaque overlap, including at
            // fractional screen positions between keyframes.
            float overlap=index+1<count?2.f:0;
            for(int i=0;i<=frames;i++){
                float time=static_cast<float>(i)/frames;
                auto pose=funnel?shapes[i].Slice(index,count):ScaleBounds(area,anchor,Progress(time));
                float3 at{pose.left-bounds.left,pose.top-bounds.top,0};
                float3 size{std::max(.0001f,(pose.right-pose.left)/sw),std::max(.0001f,(pose.bottom-pose.top)/sh),1};
                float2 crop{sw*size.x+(vertical?0:overlap),sh*size.y+(vertical?overlap:0)};
                if(i==0){strip.Offset(at);strip.Size(crop);view.Scale(size);}
                if(funnel||!complete){shift.InsertKeyFrame(time,at,linear);stretch.InsertKeyFrame(time,size,linear);}
                else{shift.InsertKeyFrame(time,at,smooth);stretch.InsertKeyFrame(time,size,smooth);}
                if(clipSize)clipSize.InsertKeyFrame(time,crop,linear);
            }
            shift.Duration(duration);
            stretch.Duration(duration);
            if(clipSize)clipSize.Duration(duration);
            strips.push_back({strip,view,shift,stretch,clipSize});
        }
        opacity=c.CreateScalarKeyFrameAnimation();
        body.Opacity(Opacity(profile.style,Progress(0)));
        float fade=funnel?.1f:.16f;
        if(!complete){
            for(int i=0;i<=frames;i++){
                float t=static_cast<float>(i)/frames;
                opacity.InsertKeyFrame(t,Opacity(profile.style,Progress(t)),linear);
            }
        }else if(opening){
            opacity.InsertKeyFrame(0,0,linear);
            if(funnel)opacity.InsertKeyFrame(fade,1,linear);
            else opacity.InsertKeyFrame(fade,1,smooth);
            opacity.InsertKeyFrame(1,1,linear);
        }else{
            opacity.InsertKeyFrame(0,1,linear);
            opacity.InsertKeyFrame(1-fade,1,linear);
            if(funnel)opacity.InsertKeyFrame(1,0,linear);
            else opacity.InsertKeyFrame(1,0,smooth);
        }
        opacity.Duration(duration);
    }
    void Animate(Graphics &graphics,Scene *previous=nullptr){
        // A direct reverse can replace the visual tree on the same visible
        // target. Destroying the old HWND before the next commit leaves a gap.
        bool reuse=!body&&previous&&previous->target&&IsWindowVisible(previous->overlay);
        if(!body)PrepareAnimation(graphics,reuse);
        for(auto const &strip:strips){
            strip.clip.StartAnimation(L"Offset",strip.shift);
            strip.texture.StartAnimation(L"Scale",strip.stretch);
            if(strip.clipSize)strip.clip.StartAnimation(L"Size",strip.clipSize);
        }
        body.StartAnimation(L"Opacity",opacity);
        strips.clear();
        opacity=nullptr;
        if(reuse){
            previous->target.Root(scene);
            target=std::move(previous->target);
            overlay=std::exchange(previous->overlay,nullptr);
        }
        Present();
    }
};
struct Player {
    std::vector<std::unique_ptr<Scene>> live;
    std::vector<std::shared_ptr<Snapshot>> retained;
    unsigned startedMinimize=0,startedRestore=0;

    void Clear(){live.clear();retained.clear();}
    bool Interrupt(HWND hwnd){return std::erase_if(live,[&](auto const &view){return view->snapshot->window.hwnd==hwnd;})!=0;}
    bool Forget(HWND hwnd){return std::erase_if(retained,[&](auto const &picture){return picture->window.hwnd==hwnd;})!=0;}
    bool Interrupt(POINT point){
        auto target=GetAncestor(WindowFromPoint(point),GA_ROOT);
        return target&&!IsIconic(target)&&Interrupt(target);
    }
    std::optional<float> ProgressBefore(HWND window,bool opening,Style style)const{
        for(auto const &view:live)
            if(view->snapshot->window.hwnd==window&&view->opening!=opening&&view->profile.style==style)
                return view->CurrentProgress();
        return {};
    }
    bool Conflicts(RECT const &area,HWND except)const{
        RECT overlap{};
        return std::any_of(live.begin(),live.end(),[&](auto const &view){
            return view->snapshot->window.hwnd!=except&&IntersectRect(&overlap,&view->bounds,&area);
        });
    }
    void Prune(ULONGLONG now){
        std::erase_if(live,[&](auto const &view){
            return view->deadline<=now||(!view->sourceClosed&&!view->snapshot->window.Live());
        });
        std::erase_if(retained,[&](auto const &picture){
            return picture->expires<=now||!picture->window.Live()||!IsIconic(picture->window.hwnd);
        });
    }
    ULONGLONG Next()const{
        ULONGLONG next=0;
        for(auto const &view:live)if(!next||view->deadline<next)next=view->deadline;
        for(auto const &picture:retained)if(!next||picture->expires<next)next=picture->expires;
        return next;
    }
    std::shared_ptr<Snapshot> Recall(HWND hwnd)const{
        auto match=std::find_if(retained.begin(),retained.end(),[&](auto const &picture){return picture->window.hwnd==hwnd;});
        if(match==retained.end()||!(*match)->window.Live()||(*match)->expires<=GetTickCount64())return {};
        return *match;
    }
    std::unique_ptr<Scene> Prepare(std::shared_ptr<Snapshot> image,DockPoint point,Profile profile,
                                   bool opening=false,std::optional<float> from={}){
        if(!profile||!image->window.Live()||!OnDockDisplay(image->visible,point))return {};
        auto view=std::make_unique<Scene>();
        view->snapshot=std::move(image);
        view->anchor=point;
        view->bounds=Envelope(view->snapshot->frame,point);
        view->profile=profile;
        view->opening=opening;
        view->from=from.value_or(view->opening?1.f:0.f);
        if(from){
            float distance=std::abs((view->opening?0.f:1.f)-*from);
            unsigned floor=profile.style==Style::Funnel?120:1;
            view->profile.milliseconds=std::max(floor,static_cast<unsigned>(profile.milliseconds*distance));
        }
        return view;
    }
    bool Play(Graphics &graphics,std::unique_ptr<Scene> view){
        if(!view||(!view->sourceClosed&&!view->snapshot->window.Live()))return false;
        const HWND source=view->snapshot->window.hwnd;
        if(live.size()>=MaxScenes&&std::none_of(live.begin(),live.end(),[&](auto const &active){
            return active->snapshot->window.hwnd==source;
        }))return false;
        live.reserve(MaxScenes);
        Scene *previous=nullptr;
        if(view->opening)for(auto const &old:live){
            if(!old->opening&&old->snapshot==view->snapshot&&EqualRect(&old->bounds,&view->bounds)){
                previous=old.get();break;
            }
        }
        view->Animate(graphics,previous);
        Interrupt(source);
        if(view->opening)++startedRestore;else ++startedMinimize;
        live.push_back(std::move(view));
        return true;
    }
    void Remember(std::shared_ptr<Snapshot> picture){
        Forget(picture->window.hwnd);
        if(retained.size()>=RetainedLimit)retained.erase(retained.begin());
        picture->expires=GetTickCount64()+RetainMs;
        retained.push_back(std::move(picture));
    }
    bool RelayWindowEvent(DWORD event,HWND window,LONG object,LONG child,DWORD time){
        const bool windowObject=object==OBJID_WINDOW&&child==CHILDID_SELF;
        const bool hidden=windowObject&&(event==EVENT_OBJECT_HIDE||event==EVENT_OBJECT_DESTROY);
        const bool replaced=event==EVENT_SYSTEM_MINIMIZEEND&&!IsIconic(window);
        const bool forgotten=((windowObject&&event==EVENT_OBJECT_DESTROY)||replaced)&&Forget(window);
        const auto removed=std::erase_if(live,[&](auto const &view){
            if(view->sourceClosed||window!=view->snapshot->window.hwnd)return false;
            if(event==EVENT_OBJECT_DESTROY&&windowObject)return true;
            if(static_cast<LONG>(time-view->began)<0)return false;
            if(!view->opening)return replaced;
            if(event==EVENT_SYSTEM_MOVESIZESTART||event==EVENT_SYSTEM_MINIMIZESTART||hidden)return true;
            if(windowObject&&event==EVENT_OBJECT_LOCATIONCHANGE&&!IsIconic(window)){
                RECT outer{};
                return !GetWindowRect(window,&outer)||!EqualRect(&outer,&view->snapshot->outer);
            }
            return false;
        });
        return removed!=0||forgotten;
    }
};
}
