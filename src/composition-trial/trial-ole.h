#pragma once
#include "native-appearance.h"
#include "native-grab-motion.h"
#include "native-folder-drop-policy.h"
#include "native-shortcut-drop.h"
#include "native-folder-drop-view.h"
inline CLIPFORMAT DragFormat()
{
    static auto format =
        static_cast<CLIPFORMAT>(RegisterClipboardFormatW(L"MagicCommunity.CompositionTrial.v1"));
    return format;
}
inline bool ReadDrag(IDataObject *data, JsonObject &payload)
{
    if(!data)return false;
    FORMATETC format{DragFormat(), nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    STGMEDIUM medium{};
    if (FAILED(data->GetData(&format, &medium)))
        return false;
    bool result = false;
    if (medium.tymed == TYMED_HGLOBAL)
    {
        SIZE_T size = GlobalSize(medium.hGlobal);
        auto text = static_cast<wchar_t *>(GlobalLock(medium.hGlobal));
        if (text && size >= sizeof(wchar_t) && size <= 65536)
        {
            size_t count = size / sizeof(wchar_t);
            auto end = std::find(text, text + count, L'\0');
            if (end != text + count)
                try
                {
                    payload = JsonObject::Parse(hstring(text, static_cast<uint32_t>(end - text)));
                    result = true;
                }
                catch (...)
                {
                }
        }
        if (text)
            GlobalUnlock(medium.hGlobal);
    }
    ReleaseStgMedium(&medium);
    return result;
}
// External paths are accepted only by the installed adapter. Extraction is
// bounded; the authenticated broker validates membership and executes Shell work.
inline bool HasFiles(IDataObject *data)
{
    FORMATETC format{CF_HDROP,nullptr,DVASPECT_CONTENT,-1,TYMED_HGLOBAL};return data&&SUCCEEDED(data->QueryGetData(&format));
}
inline JsonArray DropFiles(IDataObject *data)
{
    FORMATETC format{CF_HDROP,nullptr,DVASPECT_CONTENT,-1,TYMED_HGLOBAL};STGMEDIUM medium{};JsonArray files;
    check_hresult(data->GetData(&format,&medium));
    try{
        if(medium.tymed!=TYMED_HGLOBAL)throw std::runtime_error("Unsupported file drop medium");
        UINT count=DragQueryFileW(static_cast<HDROP>(medium.hGlobal),0xffffffff,nullptr,0);if(count==0||count>100)throw std::runtime_error("File drop count exceeds limit");
        for(UINT i=0;i<count;++i){UINT length=DragQueryFileW(static_cast<HDROP>(medium.hGlobal),i,nullptr,0);if(length==0||length>32767)throw std::runtime_error("Invalid file drop path");std::wstring path(length+1,L'\0');DragQueryFileW(static_cast<HDROP>(medium.hGlobal),i,path.data(),length+1);path.resize(length);files.Append(Text(path));}
    }catch(...){ReleaseStgMedium(&medium);throw;}
    ReleaseStgMedium(&medium);return files;
}
// The Shell already moved these files. Tell the original OLE source about
// the logical move without requesting a second source-side deletion.
inline void WriteFileDropEffect(IDataObject *data,wchar_t const *name,DWORD value)
{
    auto clipboard=static_cast<CLIPFORMAT>(RegisterClipboardFormatW(name));
    if(!clipboard)return;
    auto memory=GlobalAlloc(GMEM_MOVEABLE,sizeof(value));
    if(!memory)return;
    auto bytes=GlobalLock(memory);
    if(!bytes){GlobalFree(memory);return;}
    memcpy(bytes,&value,sizeof(value));GlobalUnlock(memory);
    FORMATETC format{clipboard,nullptr,DVASPECT_CONTENT,-1,TYMED_HGLOBAL};
    STGMEDIUM medium{};medium.tymed=TYMED_HGLOBAL;medium.hGlobal=memory;
    if(FAILED(data->SetData(&format,&medium,TRUE)))ReleaseStgMedium(&medium);
}
// A transparent, input-free image follows OLE feedback events in physical screen
// coordinates. Its grab offset and dimensions are DIP; only target DPI scales them.
inline void HideOleDragImage(HWND hwnd,SpriteVisual const &visual){
    if(hwnd)ShowWindow(hwnd,SW_HIDE);
    if(visual)visual.IsVisible(false);
}
class TrialDragImage {
    friend void CheckRecoveryDrag(App &,std::filesystem::path const &);
    friend void CheckOleFailureCleanup(App &,std::filesystem::path const &);
    friend int CheckOleReleaseFeedback(std::wstring const &);
    using DesktopTarget=Windows::UI::Composition::Desktop::DesktopWindowTarget;
    struct LandingHost{DesktopTarget target;};
    static constexpr int LiftMs=NativeGrabMotion::LiftMs;
public:
    static constexpr int ReturnMs=150;
private:
    static constexpr float LiftGain=NativeGrabMotion::LiftGain;
#ifdef MAGIC_DRAG_PERF_TRACE
    struct Perf {double host=0,target=0,paint=0,shadows=0,glass=0;};
    inline static thread_local Perf perf;
#endif
    static constexpr UINT_PTR RetireTimer=1;
    static constexpr auto RetainedTarget=L"MagicDragCommitTarget";
    Window &window;bool fromFolder=false;HWND hwnd=nullptr;float scale=0,grabX=0,grabY=0,width=0,height=0;
    std::vector<std::pair<Tile,D2D1_RECT_F>> tiles;
    DragTileAppearance look;
    bool desktopDrag=false,awaitingLanding=false,liftAnimating=false;
    HWND landingTarget=nullptr;
    ULONGLONG liftStart=0;
    float pad=0;int hostPad=0;
    D2D1_RECT_F folderBody{},shadowBody{};
    float folderRadius=0,shadowRadius=0;
    NativePanelShadowVisual restingShadow,liftedShadow;
    DesktopTarget target{nullptr};
    ContainerVisual root{nullptr},lift{nullptr};
    SpriteVisual visual{nullptr},glass{nullptr};
    CompositionDrawingSurface surface{nullptr};
    HMODULE dpiModule=nullptr;
    using MonitorDpi=HRESULT(WINAPI*)(HMONITOR,int,UINT*,UINT*);MonitorDpi monitorDpi=nullptr;
    POINT start{},last{},position{};int logged=0;bool ended=false;
    static LRESULT CALLBACK Proc(HWND h,UINT m,WPARAM w,LPARAM l){
        if(m==WM_NCHITTEST)return HTTRANSPARENT;
        if(m==WM_MOUSEACTIVATE)return MA_NOACTIVATE;
        if(m==WM_ERASEBKGND)return 1;
        if(m==WM_TIMER&&w==RetireTimer){DestroyWindow(h);return 0;}
        if(m==WM_NCDESTROY)delete static_cast<LandingHost*>(RemovePropW(h,RetainedTarget));
        return DefWindowProcW(h,m,w,l);
    }
    void Paint(){
#ifdef MAGIC_DRAG_PERF_TRACE
        auto paintStart=Clock();
#endif
        auto size=RasterSize();
        // ceil(width*r)*ceil(height*r) must also fit, not just the continuous
        // area. Solve area*r*r+(width+height)*r+1 <= pixel budget.
        constexpr double pixels=8*1024*1024/4;
        double area=double(size.x)*size.y,sum=double(size.x)+size.y;
        double raster=std::min(double(scale),2*(pixels-1)/(sum+std::sqrt(sum*sum+4*area*(pixels-1))));
        int w=std::max(1,static_cast<int>(std::ceil(size.x*raster))),h=std::max(1,static_cast<int>(std::ceil(size.y*raster)));
        auto &g=window.app.graphics;surface=g.composition.CreateDrawingSurface({static_cast<float>(w),static_cast<float>(h)},Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,Windows::Graphics::DirectX::DirectXAlphaMode::Premultiplied);
        auto drawing=surface.as<abiComposition::ICompositionDrawingSurfaceInterop>();com_ptr<ID2D1DeviceContext> c;POINT offset{};check_hresult(drawing->BeginDraw(nullptr,__uuidof(ID2D1DeviceContext),c.put_void(),&offset));
        c->SetDpi(96*raster,96*raster);
        c->SetTransform(D2D1::Matrix3x2F::Translation(pad+offset.x/raster,pad+offset.y/raster));
        c->Clear(D2D1::ColorF(0,0));
        try{for(auto const &[tile,rect]:tiles)window.PaintTile(c.get(),tile,rect,0,fromFolder,true,desktopDrag?&look:nullptr);}
        catch(...){drawing->EndDraw();throw;}
        check_hresult(drawing->EndDraw());
        visual.Brush(g.compositor.CreateSurfaceBrush(surface));
        visual.Size(size*scale);
        visual.Offset({-pad*scale,-pad*scale,0});
#ifdef MAGIC_DRAG_PERF_TRACE
        perf.paint+=Millis(paintStart);
#endif
    }
public:
    TrialDragImage(Window &source,JsonObject const &payload,POINT pointer):
        window(source),fromFolder(!Str(payload,L"folder").empty()),desktopDrag(true){try{
        auto anchor=window.Bounds(Str(payload,L"anchor"));D2D1_RECT_F area=anchor;
        for(auto const &v:payload.GetNamedArray(L"keys")){auto key=std::wstring(v.GetString());if(auto tile=window.Find(key)){auto r=window.Bounds(key);tiles.push_back({*tile,r});area.left=std::min(area.left,r.left);area.top=std::min(area.top,r.top);area.right=std::max(area.right,r.right);area.bottom=std::max(area.bottom,r.bottom);}}
        width=area.right-area.left;height=area.bottom-area.top;if(width<=0||height<=0||width>16384||height>16384)return;
        grabX=anchor.left-area.left+static_cast<float>(Num(payload,L"grabX"));grabY=anchor.top-area.top+static_cast<float>(Num(payload,L"grabY"));
        for(auto &[tile,r]:tiles){r.left-=area.left;r.right-=area.left;r.top-=area.top;r.bottom-=area.top;}
        if(!fromFolder&&tiles.size()==1){
            auto const &[tile,bounds]=tiles.front();
            if(!tile.folder.empty()){
                auto cover=window.CoverLayout(tile,bounds);
                look.folderGlass=window.cardBackdrops.contains(tile.key);
                folderBody=shadowBody=cover.bounds;
                folderRadius=shadowRadius=cover.radius;
            }else if(tile.card){
                shadowBody=NativeCardGeometry::FromAllocated(tile,bounds);
                shadowRadius=NativeCardGeometry::Radius(shadowBody.right-shadowBody.left,static_cast<float>(Num(tile.card,L"columns",2)));
            }
            look.separateShadow=shadowRadius>0&&!NativeLowPower(window.app.model);
            if(look.separateShadow)pad=NativePanelShadow::Spread(NativePanelShadow::Style::Lifted)+2;
        }
        Initialize(pointer,nullptr);
        JsonObject row;Put(row,L"pointerX",static_cast<double>(pointer.x));Put(row,L"pointerY",static_cast<double>(pointer.y));Put(row,L"grabX",static_cast<double>(grabX));Put(row,L"grabY",static_cast<double>(grabY));Put(row,L"sourceScale",window.dpi/96);window.app.Telemetry(L"drag-anchor",row);
    }catch(...){ReleaseHandles();throw;}
    }
    // Recovery thumbnails have their own grid, but the drag image follows the
    // same physical cursor, per-monitor scale and DIP grab offset as OLE drags.
    TrialDragImage(Window &source,HWND owner,Tile const &tile,D2D1_RECT_F bounds,float grabLeft,float grabTop,POINT point)
        :window(source),fromFolder(tile.folder.empty()&&!tile.card),grabX(grabLeft),grabY(grabTop),
         width(bounds.right-bounds.left),height(bounds.bottom-bounds.top){
        tiles.emplace_back(tile,D2D1_RECT_F{0,0,width,height});
        try{Initialize(point,owner);}catch(...){ReleaseHandles();throw;}
    }
private:
    void ReleaseHandles(){
        if(hwnd){
            if(look.folderGlass)NativeGlassStates().erase(hwnd);
            DestroyWindow(hwnd);
        }
        if(dpiModule)FreeLibrary(dpiModule);
    }
    void Initialize(POINT point,HWND owner){
#ifdef MAGIC_DRAG_PERF_TRACE
        perf={};auto stage=Clock();
#endif
        dpiModule=LoadLibraryW(L"shcore.dll");if(dpiModule)monitorDpi=reinterpret_cast<MonitorDpi>(GetProcAddress(dpiModule,"GetDpiForMonitor"));
        WNDCLASSW type{};type.hInstance=GetModuleHandleW(nullptr);type.lpfnWndProc=Proc;type.lpszClassName=L"MagicOleDragImage";RegisterClassW(&type);
        start=last=point;hwnd=CreateWindowExW(WS_EX_TRANSPARENT|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_NOREDIRECTIONBITMAP|WS_EX_TOPMOST,type.lpszClassName,L"",WS_POPUP,point.x,point.y,1,1,owner,nullptr,type.hInstance,nullptr);if(!hwnd)throw_last_error();
#ifdef MAGIC_DRAG_PERF_TRACE
        perf.host=Millis(stage);stage=Clock();
#endif
        auto &g=window.app.graphics;
        check_hresult(g.compositor.as<abiComposition::Desktop::ICompositorDesktopInterop>()->CreateDesktopWindowTarget(hwnd,FALSE,reinterpret_cast<abiComposition::Desktop::IDesktopWindowTarget**>(put_abi(target))));
        root=g.compositor.CreateContainerVisual();
        lift=g.compositor.CreateContainerVisual();
        visual=g.compositor.CreateSpriteVisual();
        lift.Children().InsertAtTop(visual);
        root.Children().InsertAtTop(lift);
        target.Root(root);
#ifdef MAGIC_DRAG_PERF_TRACE
        perf.target=Millis(stage);
#endif
        liftAnimating=desktopDrag&&NativeMotion(window.app.model);
        Move(point);
        if(liftAnimating){
            liftStart=GetTickCount64();
            AnimateShadows(LiftMs);

            auto animation=g.compositor.CreateVector3KeyFrameAnimation();
            animation.InsertKeyFrame(0,{1,1,1});
            animation.InsertKeyFrame(1,{1+LiftGain,1+LiftGain,1},NativeGrabMotion::Ease(g.compositor));
            animation.Duration(std::chrono::milliseconds(LiftMs));
            lift.StartAnimation(L"Scale",animation);
        }
    }
    void SyncShadows(){
        if(!look.separateShadow)return;
#ifdef MAGIC_DRAG_PERF_TRACE
        auto shadowStart=Clock();
#endif
        auto &g=window.app.graphics;
        auto body=float2{shadowBody.right-shadowBody.left,shadowBody.bottom-shadowBody.top}*scale;
        auto offset=float2{shadowBody.left,shadowBody.top}*scale;
        auto create=[&](NativePanelShadowVisual &shadow,NativePanelShadow::Style style){
            if(shadow.Create(g,lift,body,shadowRadius,scale,Preview70Theme::systemDark,NativePanelShadow::CacheLimit,style))
                shadow.visual.Offset({offset.x-shadow.gutter/2,offset.y-shadow.gutter/2,0});
        };
        if(folderRadius>0)create(restingShadow,NativePanelShadow::Style::Folder);
        create(liftedShadow,NativePanelShadow::Style::Lifted);
        int remaining=liftStart?std::max(0,LiftMs-static_cast<int>(std::min<ULONGLONG>(LiftMs,GetTickCount64()-liftStart))):0;
        AnimateShadows(remaining);
#ifdef MAGIC_DRAG_PERF_TRACE
        perf.shadows+=Millis(shadowStart);
#endif
    }
    void AnimateShadows(int duration){
        const float amount=LiftAmount();
        for(auto const &shadow:{restingShadow.visual,liftedShadow.visual})if(shadow){
            bool raised=shadow==liftedShadow.visual;
            shadow.Opacity(raised?amount:1-amount);
            if(duration)NativeInteractionMotion::Opacity(window.app.graphics.compositor,shadow,raised?1.f:0.f,duration);
        }
    }
    float LiftAmount() const{
        if(!liftStart)return liftAnimating?0.f:1.f;
        float progress=static_cast<float>(GetTickCount64()-liftStart)/LiftMs;
        return NativeInteractionMotion::BezierProgress(progress,{.22f,1},{.36f,1});
    }
public:
    ~TrialDragImage(){ReleaseHandles();}
    void ReturnToOrigin(){
        auto &c=window.app.graphics.compositor;
        NativeInteractionMotion::Vector(c,lift,L"Scale",{1,1,1},ReturnMs);
        if(restingShadow.visual)NativeInteractionMotion::Opacity(c,restingShadow.visual,1,ReturnMs);
        if(liftedShadow.visual)NativeInteractionMotion::Opacity(c,liftedShadow.visual,0,ReturnMs);
    }
    void Hide(){ended=true;HideOleDragImage(hwnd,visual);}
    void TrackLanding(HWND destination,bool allowed){
        if(allowed)landingTarget=destination;
        else if(landingTarget==destination)landingTarget=nullptr;
    }
    bool BeginRelease(HRESULT action){
        awaitingLanding=action==DRAGDROP_S_DROP&&landingTarget&&IsWindowVisible(landingTarget)
            &&NativeMotion(window.app.model);
        if(!awaitingLanding)Hide();
        return awaitingLanding;
    }
    bool AwaitingLanding() const{return awaitingLanding&&!ended;}
    void HoldUntilSourceRestored(){awaitingLanding=false;}
    void RetireAfterHandoff(){
        if(!hwnd||ended||!root)return;
        // Swap the compositor visuals in this transaction. Keep the empty
        // host alive across the commit so destroying its HWND cannot erase
        // the previous frame before the replacement has been published.
        auto retained=std::make_unique<LandingHost>(LandingHost{target});
        if(!SetPropW(hwnd,RetainedTarget,retained.get())){Hide();return;}
        if(!SetTimer(hwnd,RetireTimer,160,nullptr)){
            RemovePropW(hwnd,RetainedTarget);Hide();return;
        }
        retained.release();
        root.IsVisible(false);
        if(look.folderGlass)NativeGlassStates().erase(hwnd);
        target=nullptr;
        hwnd=nullptr;
        ended=true;
    }
    CompositionDrawingSurface const &Surface() const {return surface;}
    float2 Size() const {return {width,height};}
    float2 Grab() const {return {grabX,grabY};}
    float Padding() const{return pad;}
    float2 RasterSize() const{return Size()+float2{2*pad,2*pad};}
    float LiftScale() const{
        return liftStart?1+LiftGain*LiftAmount():1;
    }
    float Density() const{return scale;}
    float2 ClientOrigin(HWND destination) const{
        RECT r{};GetWindowRect(hwnd,&r);
        POINT p{r.left+hostPad,r.top+hostPad};
        ScreenToClient(destination,&p);
        return {static_cast<float>(p.x),static_cast<float>(p.y)};
    }
    void AddLandingGlass(ContainerVisual const &parent,D2D1_RECT_F const &piece,float density) const{
        if(!glass)return;
        auto &c=window.app.graphics.compositor;
        auto material=c.CreateSpriteVisual();
        material.Brush(glass.Brush());
        auto size=float2{folderBody.right-folderBody.left,folderBody.bottom-folderBody.top}*density;
        material.Size(size);
        material.Offset({(folderBody.left-piece.left)*density,(folderBody.top-piece.top)*density,0});
        material.BorderMode(CompositionBorderMode::Soft);
        auto geometry=NativeCornerGeometry::Shape{c};
        geometry.Size(size);
        geometry.CornerRadius({folderRadius*density,folderRadius*density});
        material.Clip(c.CreateGeometricClip(geometry));
        parent.Children().InsertAtBottom(material);
    }
    void AddLandingShadows(ContainerVisual const &parent,D2D1_RECT_F const &piece,float density,int duration) const{
        auto &c=window.app.graphics.compositor;
        for(auto const &visual:{restingShadow.visual,liftedShadow.visual})if(visual){
            const bool raised=visual==liftedShadow.visual;
            auto shadow=c.CreateSpriteVisual();
            auto offset=visual.Offset();
            shadow.Brush(visual.Brush());
            shadow.Size(visual.Size()*(density/scale));
            shadow.Offset({(offset.x/scale-piece.left)*density,(offset.y/scale-piece.top)*density,0});
            const float amount=LiftAmount();
            shadow.Opacity(raised?amount:1-amount);
            parent.Children().InsertAtBottom(shadow);
            NativeInteractionMotion::Opacity(c,shadow,raised?0.f:1.f,duration);
        }
    }
    std::pair<Tile,D2D1_RECT_F> const *Captured(std::wstring const &key) const {
        auto found=std::find_if(tiles.begin(),tiles.end(),[&](auto const &entry){return entry.first.key==key;});
        return found==tiles.end()?nullptr:&*found;
    }
    void Move(){POINT pointer{};if(GetCursorPos(&pointer))Move(pointer);}
    void Move(POINT pointer){if(!hwnd||ended)return;UINT dx=96,dy=96;float next=window.dpi/96;if(monitorDpi&&SUCCEEDED(monitorDpi(MonitorFromPoint(pointer,MONITOR_DEFAULTTONEAREST),0,&dx,&dy)))next=dx/96.f;
        bool changed=next!=scale;
        if(changed){
            scale=next;
            float reach=std::max({std::abs(grabX),std::abs(grabY),std::abs(width-grabX),std::abs(height-grabY)});
            hostPad=desktopDrag?static_cast<int>(std::ceil((pad+LiftGain*(pad+reach))*scale)):0;
            lift.Offset({static_cast<float>(hostPad),static_cast<float>(hostPad),0});
            lift.CenterPoint({grabX*scale,grabY*scale,0});
            Paint();
            SyncShadows();
        }
        int left=static_cast<int>(DragImageOrigin(pointer.x,grabX,scale)),top=static_cast<int>(DragImageOrigin(pointer.y,grabY,scale));
        if(changed||pointer.x!=position.x||pointer.y!=position.y){
            SetWindowPos(hwnd,HWND_TOPMOST,left-hostPad,top-hostPad,static_cast<int>(std::ceil(width*scale))+2*hostPad,
                static_cast<int>(std::ceil(height*scale))+2*hostPad,SWP_NOACTIVATE|SWP_NOOWNERZORDER|
                    (changed?SWP_SHOWWINDOW:SWP_NOSIZE|SWP_NOZORDER));
            position=pointer;
        }
        if(changed&&look.folderGlass)
            SyncNativeGlass(window.app.graphics,hwnd,lift,glass,folderBody,scale,folderRadius,NativeMaterial::Card,
                true,visual,window.cardBlurRadius,Preview70Theme::systemDark);
        // Bounded diagnostics only on actual pointer movement, never an idle sampler.
        if(logged<12&&(std::abs(pointer.x-last.x)+std::abs(pointer.y-last.y)>=static_cast<int>(100*scale))){JsonObject row;Put(row,L"pointerX",static_cast<double>(pointer.x));Put(row,L"pointerY",static_cast<double>(pointer.y));Put(row,L"originX",static_cast<double>(left));Put(row,L"originY",static_cast<double>(top));Put(row,L"scale",scale);window.app.Telemetry(L"drag-follow",row);last=pointer;++logged;}
    }
};
class TrialData final : public IDataObject, public IDropSource
{
    std::atomic<ULONG> refs = 1;
    std::wstring payload;
    std::vector<std::wstring> files;
    HRESULT terminal=S_OK;
    std::map<CLIPFORMAT,std::vector<BYTE>> shellValues;
    bool shellIdsTried=false;
    HRESULT shellIdsStatus=DV_E_FORMATETC;
    std::vector<BYTE> shellIds;
    static CLIPFORMAT ShellIdsFormat(){return static_cast<CLIPFORMAT>(RegisterClipboardFormatW(CFSTR_SHELLIDLIST));}
    bool CanShellIds()const{
        if(files.empty()||files.size()>100)return false;
        for(auto const &path:files)if(path.empty()||path.size()>32767||path.find(L'\0')!=std::wstring::npos||!std::filesystem::path(path).is_absolute())return false;
        return !shellIdsTried||SUCCEEDED(shellIdsStatus);
    }
    HRESULT ReadShellIds(){
        if(shellIdsTried)return shellIdsStatus;shellIdsTried=true;
        // Some real directory handlers require CIDA to offer LINK. Keep the
        // original payload/files immutable and request this format only once,
        // on demand; QueryGetData/DragOver do not parse files or bind Shell objects.
        try{
            struct Pidls{std::vector<PIDLIST_ABSOLUTE> values;~Pidls(){for(auto p:values)CoTaskMemFree(p);}}pidls;
            pidls.values.reserve(files.size());
            for(auto const &path:files){PIDLIST_ABSOLUTE p=nullptr;auto hr=SHParseDisplayName(path.c_str(),nullptr,&p,0,nullptr);if(FAILED(hr)){CoTaskMemFree(p);return shellIdsStatus=hr;}pidls.values.push_back(p);}
            std::vector<PCIDLIST_ABSOLUTE> list(pidls.values.begin(),pidls.values.end());
            com_ptr<IShellItemArray> items;auto hr=SHCreateShellItemArrayFromIDLists(static_cast<UINT>(list.size()),list.data(),items.put());if(FAILED(hr))return shellIdsStatus=hr;
            com_ptr<IDataObject> native;hr=items->BindToHandler(nullptr,BHID_DataObject,IID_PPV_ARGS(native.put()));if(FAILED(hr))return shellIdsStatus=hr;
            FORMATETC f{ShellIdsFormat(),nullptr,DVASPECT_CONTENT,-1,TYMED_HGLOBAL};STGMEDIUM medium{};hr=native->GetData(&f,&medium);if(FAILED(hr))return shellIdsStatus=hr;
            struct Medium{STGMEDIUM &value;~Medium(){ReleaseStgMedium(&value);}}release{medium};
            auto size=medium.tymed==TYMED_HGLOBAL&&medium.hGlobal?GlobalSize(medium.hGlobal):0;
            if(size<sizeof(CIDA)||size>4*1024*1024)return shellIdsStatus=DV_E_FORMATETC;
            auto p=static_cast<BYTE*>(GlobalLock(medium.hGlobal));if(!p)return shellIdsStatus=E_OUTOFMEMORY;
            try{shellIds.assign(p,p+size);}catch(...){GlobalUnlock(medium.hGlobal);throw;}GlobalUnlock(medium.hGlobal);
            return shellIdsStatus=S_OK;
        }catch(std::bad_alloc const &){return shellIdsStatus=E_OUTOFMEMORY;}catch(...){return shellIdsStatus=E_FAIL;}
    }

  public:
    std::function<void()> feedback;
    std::function<void(HRESULT)> ending;
    TrialData(JsonObject const &value, std::vector<std::wstring> paths)
        : payload(value.Stringify()), files(std::move(paths))
    {
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void **out) override
    {
        if (!out)
            return E_POINTER;
        *out = nullptr;
        if (iid == __uuidof(IUnknown) || iid == __uuidof(IDataObject))
            *out = static_cast<IDataObject *>(this);
        else if (iid == __uuidof(IDropSource))
            *out = static_cast<IDropSource *>(this);
        if (!*out)
            return E_NOINTERFACE;
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override
    {
        return ++refs;
    }
    ULONG STDMETHODCALLTYPE Release() override
    {
        auto n = --refs;
        if (!n)
            delete this;
        return n;
    }
    HRESULT STDMETHODCALLTYPE QueryGetData(FORMATETC *format) override
    {
        return format && (format->tymed & TYMED_HGLOBAL) && format->dwAspect == DVASPECT_CONTENT &&
                       (format->cfFormat == DragFormat() || (format->cfFormat == CF_HDROP && !files.empty()) || (format->cfFormat==ShellIdsFormat()&&CanShellIds()) || shellValues.contains(format->cfFormat))
                   ? S_OK
                   : DV_E_FORMATETC;
    }
    HRESULT STDMETHODCALLTYPE GetData(FORMATETC *format, STGMEDIUM *medium) override
    {
        if (!medium)
            return E_POINTER;
        *medium = {};
        HRESULT hr = QueryGetData(format);
        if (FAILED(hr))
            return hr;
        if(format->cfFormat==ShellIdsFormat()){hr=ReadShellIds();if(FAILED(hr))return hr;}
        size_t bytes = 0;
        if(auto stored=shellValues.find(format->cfFormat);stored!=shellValues.end())bytes=stored->second.size();
        else if(format->cfFormat==ShellIdsFormat())bytes=shellIds.size();
        else if (format->cfFormat == DragFormat())
            bytes = (payload.size() + 1) * sizeof(wchar_t);
        else
        {
            bytes = sizeof(DROPFILES) + sizeof(wchar_t);
            for (auto const &file : files)
                bytes += (file.size() + 1) * sizeof(wchar_t);
        }
        HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, bytes);
        if (!memory)
            return E_OUTOFMEMORY;
        auto buffer = static_cast<BYTE *>(GlobalLock(memory));
        if (!buffer)
        {
            GlobalFree(memory);
            return E_OUTOFMEMORY;
        }
        if(auto stored=shellValues.find(format->cfFormat);stored!=shellValues.end())memcpy(buffer,stored->second.data(),bytes);
        else if(format->cfFormat==ShellIdsFormat())memcpy(buffer,shellIds.data(),bytes);
        else if (format->cfFormat == DragFormat())
            memcpy(buffer, payload.c_str(), bytes);
        else
        {
            auto header = reinterpret_cast<DROPFILES *>(buffer);
            header->pFiles = sizeof(DROPFILES);
            header->fWide = TRUE;
            auto dst = reinterpret_cast<wchar_t *>(buffer + sizeof(DROPFILES));
            for (auto const &file : files)
            {
                memcpy(dst, file.c_str(), (file.size() + 1) * sizeof(wchar_t));
                dst += file.size() + 1;
            }
        }
        GlobalUnlock(memory);
        medium->tymed = TYMED_HGLOBAL;
        medium->hGlobal = memory;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetDataHere(FORMATETC *, STGMEDIUM *) override
    {
        return DATA_E_FORMATETC;
    }
    HRESULT STDMETHODCALLTYPE GetCanonicalFormatEtc(FORMATETC *, FORMATETC *out) override
    {
        if (out)
            out->ptd = nullptr;
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE SetData(FORMATETC *format,STGMEDIUM *medium,BOOL release) override
    {
        if(!format||!medium)return E_POINTER;
        if(format->dwAspect!=DVASPECT_CONTENT||format->lindex!=-1||!(format->tymed&TYMED_HGLOBAL)||medium->tymed!=TYMED_HGLOBAL||!medium->hGlobal)return DV_E_FORMATETC;
        static const auto description=static_cast<CLIPFORMAT>(RegisterClipboardFormatW(CFSTR_DROPDESCRIPTION));
        static const CLIPFORMAT scalarFormats[]={static_cast<CLIPFORMAT>(RegisterClipboardFormatW(L"Preferred DropEffect")),static_cast<CLIPFORMAT>(RegisterClipboardFormatW(L"Performed DropEffect")),static_cast<CLIPFORMAT>(RegisterClipboardFormatW(L"Logical Performed DropEffect")),static_cast<CLIPFORMAT>(RegisterClipboardFormatW(L"Paste Succeeded"))};
        bool scalar=format->cfFormat&&std::find(std::begin(scalarFormats),std::end(scalarFormats),format->cfFormat)!=std::end(scalarFormats);
        if(!format->cfFormat||!description)return DV_E_FORMATETC;
        if(format->cfFormat!=description&&!scalar)return DV_E_FORMATETC;
        SIZE_T size=GlobalSize(medium->hGlobal),required=scalar?sizeof(DWORD):sizeof(DROPDESCRIPTION);
        if(size<required||size>4096)return DV_E_FORMATETC;
        auto memory=GlobalLock(medium->hGlobal);if(!memory)return E_OUTOFMEMORY;
        std::vector<BYTE> value;
        try{value.resize(required);memcpy(value.data(),memory,required);}catch(...){GlobalUnlock(medium->hGlobal);return E_OUTOFMEMORY;}
        GlobalUnlock(medium->hGlobal);
        if(!scalar){DROPDESCRIPTION d{};memcpy(&d,value.data(),sizeof(d));if(!std::wmemchr(d.szMessage,0,MAX_PATH)||!std::wmemchr(d.szInsert,0,MAX_PATH))return DV_E_FORMATETC;}
        try{shellValues.insert_or_assign(format->cfFormat,std::move(value));}catch(...){return E_OUTOFMEMORY;}
        if(release){ReleaseStgMedium(medium);*medium={};}
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE EnumFormatEtc(DWORD direction, IEnumFORMATETC **out) override
    {
        if (direction != DATADIR_GET)
            return E_NOTIMPL;
        std::vector<FORMATETC> formats{{DragFormat(),nullptr,DVASPECT_CONTENT,-1,TYMED_HGLOBAL}};
        if(!files.empty())formats.push_back({CF_HDROP,nullptr,DVASPECT_CONTENT,-1,TYMED_HGLOBAL});
        if(CanShellIds())formats.push_back({ShellIdsFormat(),nullptr,DVASPECT_CONTENT,-1,TYMED_HGLOBAL});
        for(auto const &[format,_]:shellValues)formats.push_back({format,nullptr,DVASPECT_CONTENT,-1,TYMED_HGLOBAL});
        return SHCreateStdEnumFmtEtc(static_cast<UINT>(formats.size()),formats.data(),out);
    }
    HRESULT STDMETHODCALLTYPE DAdvise(FORMATETC *, DWORD, IAdviseSink *, DWORD *) override
    {
        return OLE_E_ADVISENOTSUPPORTED;
    }
    HRESULT STDMETHODCALLTYPE DUnadvise(DWORD) override
    {
        return OLE_E_ADVISENOTSUPPORTED;
    }
    HRESULT STDMETHODCALLTYPE EnumDAdvise(IEnumSTATDATA **) override
    {
        return OLE_E_ADVISENOTSUPPORTED;
    }
    HRESULT STDMETHODCALLTYPE QueryContinueDrag(BOOL escape, DWORD keys) override
    {
        if(terminal!=S_OK)return terminal;
        terminal=escape ? DRAGDROP_S_CANCEL : !(keys & MK_LBUTTON) ? DRAGDROP_S_DROP : S_OK;
        // External targets may block in Drop. Owned desktop targets can
        // hand the current image directly to their placement animation.
        if(terminal!=S_OK&&ending)try{ending(terminal);}catch(...){}
        return terminal;
    }
    HRESULT STDMETHODCALLTYPE GiveFeedback(DWORD) override
    {
        if(terminal==S_OK&&feedback)try{feedback();}catch(...){feedback={};}
        return DRAGDROP_S_USEDEFAULTCURSORS;
    }
};
namespace {
struct NativeWindowDispatch {
    App &app;
    explicit NativeWindowDispatch(App &value):app(value){++app.windowDispatchDepth;}
    ~NativeWindowDispatch(){
        if(!--app.windowDispatchDepth&&app.folderHostDrainPending)app.QueueRenderWork();
    }
};
}
class TrialDrop final : public IDropTarget
{
    // External data providers can run a nested message loop on any OLE
    // callback. Keep the view owned until return, even if its HWND is gone.
    struct DropDispatch {
        std::optional<NativeWindowDispatch> dispatch;
        explicit DropDispatch(Window *view){if(view)dispatch.emplace(view->app);}
    };
    std::atomic<ULONG> refs = 1;
    std::shared_ptr<ProviderState> state;
    JsonObject payload;
    com_ptr<IDataObject> sourceData;
    NativeShortcutDrop::Session shortcut;
    std::wstring shortcutAttempt;
    long long shortcutRevision=-1;
    std::wstring descriptionTarget;
    DWORD descriptionEffect=0;
    bool descriptionKnown=false;
    bool accepted = false, external = false, handoffFiles = false;
    bool hasFileData=false;
    struct ShellTarget {
        std::wstring path,name,key,folder,scope;
        bool directory=false,shortcut=false,copyByDefault=false;
        bool operator==(ShellTarget const &)const=default;
    };
    std::optional<ShellTarget> shellTarget;
    DWORD offered = 0;
    int pageDirection=0;ULONGLONG pageEntered=0;bool pageRepeated=false;
    std::shared_ptr<bool> pagePending=std::make_shared<bool>(false);
    unsigned long long pageGeneration=0;
    static std::wstring ExternalHandoff(Window &window,float x,float y){
        if(window.FolderDropOpen())return L"";
        auto tile=window.Find(window.Hit(x,y));
        return tile&&tile->card&&Str(tile->card,L"type")==L"system.handoff"?Str(tile->card,L"id"):L"";
    }
    static bool InternalFiles(Window &window,JsonObject const &drag){
        auto board=window.app.model.Find(Str(drag,L"board"));if(!board)return false;auto entries=&board->tiles;
        auto folder=Str(drag,L"folder");if(!folder.empty()){auto found=std::find_if(entries->begin(),entries->end(),[&](auto const &tile){return tile.folder==folder;});if(found==entries->end())return false;entries=&found->items;}
        auto keys=drag.GetNamedArray(L"keys",JsonArray{});if(!keys.Size())return false;
        for(auto const &key:keys){if(key.ValueType()!=JsonValueType::String)return false;auto name=std::wstring(key.GetString());if(!name.starts_with(L"item:"))return false;auto found=std::find_if(entries->begin(),entries->end(),[&](auto const &tile){return tile.key==name;});if(found==entries->end()||found->card||found->isFolder||found->isVirtual||!found->folder.empty()||found->target.empty())return false;}
        return true;
    }
    static bool Shortcut(Tile const *tile){
        return tile&&!tile->card&&!tile->isVirtual&&tile->folder.empty()&&!tile->target.empty()&&
            _wcsicmp(std::filesystem::path(tile->target).extension().c_str(),L".lnk")==0;
    }
    std::optional<ShellTarget> ShellTargetAt(Window &window,DWORD keys,float x,float y){
        if(!hasFileData)return {};
        auto hit=window.DropTarget(x,y);bool own=false;
        if(hit&&accepted)for(auto const &value:payload.GetNamedArray(L"keys",JsonArray{}))if(value.ValueType()==JsonValueType::String&&std::wstring(value.GetString())==hit->key)own=true;
        bool sameFolder=accepted&&NativeFolderReorderContext(window,payload,window.folderId);
        // A sibling launch shortcut is an insertion slot, even with CF_HDROP.
        // Only actual subdirectories accept an in-folder drag as a Shell target.
        if(hit&&!own&&!hit->card&&!hit->isVirtual&&hit->folder.empty()&&!hit->target.empty()&&(!sameFolder||hit->isFolder))
            return ShellTarget{hit->target,hit->name,hit->key,window.folderId,L"item",hit->isFolder,Shortcut(hit)};
        if(window.FolderDropOpen()&&Inside(window.panelRect,x,y)){
            if(!Inside(window.contentRect,x,y)||sameFolder&&!(keys&(MK_CONTROL|MK_ALT)) )return {};
            if(auto board=window.app.model.Find(window.boardId))for(auto const &folder:board->tiles)if(folder.folder==window.folderId&&!folder.sourceDirectory.empty())
                return ShellTarget{folder.sourceDirectory,folder.name,L"",folder.folder,L"folder",true,false,folder.hasSourceShortcut};
            return {};
        }
        if(hit&&!own){if(!hit->folder.empty()&&!hit->sourceDirectory.empty())return ShellTarget{hit->sourceDirectory,hit->name,L"",hit->folder,L"folder",true,false,hit->hasSourceShortcut};return {};}
        bool physical=!accepted||bool(keys&(MK_CONTROL|MK_ALT));
        if(accepted&&!Str(payload,L"folder").empty())if(auto source=window.app.model.Find(Str(payload,L"board")))for(auto const &folder:source->tiles)if(folder.folder==Str(payload,L"folder")&&!folder.sourceDirectory.empty())physical=true;
        if(physical&&!window.app.model.desktopDirectory.empty())return ShellTarget{window.app.model.desktopDirectory,L"桌面",L"",L"",L"desktop",true,false};
        return {};
    }
    DWORD TargetKeys(ShellTarget const &target,DWORD keys)const{
        // A shortcut-expanded directory is a collection view: retain its
        // existing safe default COPY, while explicit modifiers still negotiate.
        if(target.copyByDefault&&(offered&DROPEFFECT_COPY)&&!(keys&(MK_CONTROL|MK_SHIFT|MK_ALT)))keys|=MK_CONTROL;
        return keys;
    }
    void LeaveShortcut(){bool had=shortcut.Active()||!shortcutAttempt.empty();shortcut.Leave();shortcutAttempt.clear();shortcutRevision=-1;shellTarget.reset();if(had)descriptionKnown=false;}
    bool RejectShortcut(DWORD *effect){
        LeaveShortcut();if(auto live=Live(state))live->HideFileDropHint();
        descriptionKnown=false;SetDescription(0,L"");
        *effect=DROPEFFECT_NONE;return true;
    }
    void SetDescription(DWORD effect,std::wstring const &target){
        if(descriptionKnown&&descriptionEffect==effect&&descriptionTarget==target)return;
        auto original=sourceData;NativeSetDropDescription(original.get(),effect,target);
        descriptionKnown=true;descriptionEffect=effect;descriptionTarget=target;
    }
    bool FolderHint(Window &window,std::wstring const &folder,DWORD effect,POINTL point){
        auto board=window.app.model.Find(window.boardId);if(!board){window.HideFileDropHint();return false;}
        auto target=std::find_if(board->tiles.begin(),board->tiles.end(),[&](auto const &t){return t.folder==folder;});
        if(target==board->tiles.end()||!effect){window.HideFileDropHint();SetDescription(0,L"");return false;}
        auto name=target->name;auto revision=window.app.model.revision;auto generation=pageGeneration;
        SetDescription(effect,name);
        if(auto live=Live(state);live&&live->app.model.revision==revision&&pageGeneration==generation){
            NativeShowDropHint(*live,point,effect,(effect==DROPEFFECT_COPY?L"复制到 ":L"移动到 ")+name);return true;
        }
        return false;
    }
    bool ShortcutOver(Window &window,DWORD keys,POINTL point,float x,float y,DWORD *effect){
        auto target=ShellTargetAt(window,keys,x,y);if(!target){LeaveShortcut();return !Live(state);}
        auto captured=*target;auto path=captured.path,name=captured.name;auto revision=window.app.model.revision;auto host=window.hwnd;auto generation=pageGeneration;
        auto stillCurrent=[&]{
            auto live=Live(state);
            if(!live||generation!=pageGeneration||live->app.model.revision!=revision)return false;
            POINT local{point.x,point.y};if(!ScreenToClient(live->hwnd,&local))return false;
            auto current=ShellTargetAt(*live,keys,local.x*96/live->dpi,local.y*96/live->dpi);
            return current&&*current==captured;
        };
        CancelPageTimer(window);
        // The retained panel omits tiles while the reorder layer owns them.
        // Restore them before Shell negotiation can block or reject the target.
        bool restorePanel=window.folderPreviewActive&&!window.folderPreviewCommitted;
        window.DropPreview();
        if(restorePanel){
            window.Draw(false);
            if(!stillCurrent())return RejectShortcut(effect);
        }
        auto original=sourceData;
        if(!window.app.model.fileDropAllowed||!original)return RejectShortcut(effect);
        bool files=HasFiles(original.get());
        auto afterQuery=Live(state);
        if(!afterQuery||generation!=pageGeneration||afterQuery->app.model.revision!=revision||!afterQuery->app.model.fileDropAllowed||
            !files||(accepted&&(!afterQuery->AcceptDrag(payload)||!NativeOrdinaryDragFiles(*afterQuery,payload))))return RejectShortcut(effect);
        NativeShortcutDrop::Result result;
        if(shortcutAttempt!=path||shortcutRevision!=revision||!shellTarget||*shellTarget!=captured){
            LeaveShortcut();if(!stillCurrent())return RejectShortcut(effect);
            shortcutAttempt=path;shortcutRevision=revision;shellTarget=captured;
            SetDescription(0,L"");if(!stillCurrent())return RejectShortcut(effect);
            WriteFileDropEffect(original.get(),L"Performed DropEffect",0);
            if(!stillCurrent())return RejectShortcut(effect);
            WriteFileDropEffect(original.get(),L"Logical Performed DropEffect",0);
            if(!stillCurrent())return RejectShortcut(effect);
            result=shortcut.Enter(path,original.get(),offered,TargetKeys(captured,keys),point,host);
        }else if(shortcut.Active())result=shortcut.Over(TargetKeys(captured,keys),point);
        auto live=Live(state);
        if(!live||live->app.model.revision!=revision||generation!=pageGeneration)return RejectShortcut(effect);
        if(!stillCurrent())return RejectShortcut(effect);
        if(captured.scope==L"folder"&&!shortcut.IsOrdinaryDirectory())return RejectShortcut(effect);
        *effect=SUCCEEDED(result.status)?result.effect:DROPEFFECT_NONE;
        // The real receiver may have changed DropDescription itself. Our last
        // SetDescription cache cannot prove that NONE already cleared it.
        descriptionKnown=false;
        if(captured.directory&&(!shortcut.IsDirectory()||!NativeShortcutDrop::SingleEffect(*effect,offered))) *effect=DROPEFFECT_NONE;
        if(*effect){auto text=result.descriptionFromShell?NativeDropDescriptionText(result.description):captured.directory?
            (*effect==DROPEFFECT_COPY?L"复制到 ":*effect==DROPEFFECT_MOVE?L"移动到 ":L"在此创建快捷方式：")+name:L"交给 "+name;NativeShowDropHint(*live,point,*effect,std::move(text));}
        else {live->HideFileDropHint();SetDescription(0,L"");}
        return true;
    }
    bool AuthorizeShortcut(Window &window,IDataObject *data,Tile const &tile,POINTL point){
        struct Reply{bool done=false,ok=false;std::wstring target;};auto reply=std::make_shared<Reply>();
        auto owner=state;auto generation=pageGeneration;auto revision=window.app.model.revision;auto path=tile.target;
        JsonObject request;Put(request,L"op",std::wstring(Shortcut(&tile)?L"shortcut-drop-validate":L"shell-drop-validate"));Put(request,L"board",window.boardId);
        Put(request,L"window",static_cast<double>(reinterpret_cast<intptr_t>(window.BackendWindow())));Put(request,L"target",tile.key);Put(request,L"targetPath",path);
        POINT local{point.x,point.y};ScreenToClient(window.hwnd,&local);
        if(DropScope(window.FolderDropOpen(),window.panelRect,local.x*96/window.dpi,local.y*96/window.dpi)==FolderDropScope::Folder)Put(request,L"folder",window.folderId);
        request.Insert(L"paths",DropFiles(data));if(accepted)request.Insert(L"drag",payload);
        if(!Live(owner)||pageGeneration!=generation)return false;
        auto &application=window.app;
        if(!application.Request(request,[reply](JsonObject const &packet){
            reply->ok=Bool(packet,L"ok");
            if(reply->ok&&packet.HasKey(L"result")&&packet.GetNamedValue(L"result").ValueType()==JsonValueType::Object)reply->target=Str(packet.GetNamedObject(L"result"),L"target");
            reply->done=true;
        }))return false;
        auto requestId=static_cast<long long>(Num(request,L"id"));
        // This is one bounded wait during Drop, not an idle or hover poll. The
        // broker only validates; a late reply can never run a Shell operation.
        auto deadline=GetTickCount64()+5000;
        while(!reply->done&&Live(owner)&&generation==pageGeneration&&!application.stopping){
            auto now=GetTickCount64();if(now>=deadline)break;
            auto wait=MsgWaitForMultipleObjectsEx(0,nullptr,static_cast<DWORD>(deadline-now),QS_ALLINPUT,MWMO_INPUTAVAILABLE);
            if(wait==WAIT_TIMEOUT||wait==WAIT_FAILED)break;
            MSG message{};bool quit=false;
            while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){
                if(message.message==WM_QUIT){PostQuitMessage(static_cast<int>(message.wParam));quit=true;break;}
                TranslateMessage(&message);DispatchMessageW(&message);
                if(reply->done||!Live(owner)||generation!=pageGeneration)break;
            }
            if(quit)break;
        }
        if(!reply->done)application.callbacks.erase(requestId);
        auto live=Live(owner);
        return reply->done&&reply->ok&&live&&live->FolderHostValid()&&live->app.model.fileDropAllowed&&live->app.model.revision==revision&&
            generation==pageGeneration&&_wcsicmp(reply->target.c_str(),path.c_str())==0;
    }
    void CompleteFolder(Window &window,ShellTarget const &target,IDataObject *data,DWORD keys,POINTL point,DWORD *effect){
        auto revision=window.app.model.revision;auto generation=pageGeneration;
        auto verified=shortcut.Verify(data,TargetKeys(target,keys));DWORD selected=SUCCEEDED(verified.status)?NativeShortcutDrop::SingleEffect(verified.effect,offered):0;
        auto live=Live(state);if(!selected||!shortcut.IsDirectory()||!live||!live->FolderHostValid()||generation!=pageGeneration||live->app.model.revision!=revision)return;
        auto paths=DropFiles(data);JsonObject fresh;
        live=Live(state);if(!live||generation!=pageGeneration||live->app.model.revision!=revision)return;
        bool read=ReadDrag(data,fresh);
        live=Live(state);if(!live||generation!=pageGeneration||live->app.model.revision!=revision)return;
        bool internal=read&&live->AcceptDrag(fresh);
        if(accepted&&!internal)return;
        if(!live->app.model.fileDropAllowed)return;
        JsonObject request;Put(request,L"op",std::wstring(L"physical-drop"));Put(request,L"board",live->boardId);Put(request,L"window",static_cast<double>(reinterpret_cast<intptr_t>(live->BackendWindow())));
        Put(request,L"scope",target.scope);Put(request,L"targetPath",target.path);Put(request,L"preferredEffect",static_cast<double>(selected));Put(request,L"allowedEffects",static_cast<double>(offered&NativeShortcutDrop::Effects));
        if(!target.key.empty())Put(request,L"target",target.key);if(!target.folder.empty())Put(request,L"folder",target.folder);request.Insert(L"paths",paths);if(internal)request.Insert(L"drag",fresh);
        if(target.scope==L"desktop"){
            POINT local{point.x,point.y};if(!ScreenToClient(live->hwnd,&local)||!paths.Size()||paths.Size()>100)return;
            // Reuse the current grid planner. External files and copies have no
            // old root cells to vacate; a temporary geometry payload gives them
            // a group anchor without changing the authenticated source payload.
            JsonObject placement=fresh;
            if(!internal||selected!=DROPEFFECT_MOVE){
                placement=JsonObject{};Put(placement,L"board",live->boardId);Put(placement,L"folder",std::wstring(L"$incoming"));JsonArray members;
                for(UINT i=0;i<paths.Size();++i)members.Append(Text(L"$incoming:"+std::to_wstring(i)));
                placement.Insert(L"keys",members);Put(placement,L"anchor",std::wstring(members.GetAt(0).GetString()));
            }
            auto members=placement.GetNamedArray(L"keys");auto plan=live->DropPlaces(placement,local.x*96/live->dpi,local.y*96/live->dpi,false);
            if(plan.size()!=members.Size()||plan.empty())return;
            for(UINT i=0;i<members.Size();++i)if(std::wstring(members.GetAt(i).GetString())==Str(placement,L"anchor")){
                Put(request,L"x",static_cast<double>(plan[i].x));Put(request,L"y",static_cast<double>(plan[i].y));break;
            }
            if(!request.HasKey(L"x"))return;
        }
        LeaveShortcut();live=Live(state);if(!live||generation!=pageGeneration||live->app.model.revision!=revision)return;
        if(internal){live->CommitDrop(request,fresh,false);*effect=selected;return;}
        struct Completion{bool done=false,ok=false;DWORD effect=0;};auto completion=std::make_shared<Completion>();auto &application=live->app;
        bool queued=application.Request(request,[completion](JsonObject const &response){completion->ok=Bool(response,L"ok");if(completion->ok)completion->effect=static_cast<DWORD>(Num(response.GetNamedObject(L"result"),L"effect"));completion->done=true;});
        auto id=static_cast<long long>(Num(request,L"id"));MSG message{};
        while(queued&&!completion->done&&Live(state)&&generation==pageGeneration&&!application.stopping){auto received=GetMessageW(&message,nullptr,0,0);if(received<=0){if(received==0)PostQuitMessage(static_cast<int>(message.wParam));break;}TranslateMessage(&message);DispatchMessageW(&message);}
        if(!completion->done)application.callbacks.erase(id);
        if(completion->done&&completion->ok&&completion->effect==selected){if(selected==DROPEFFECT_MOVE){WriteFileDropEffect(data,L"Performed DropEffect",0);WriteFileDropEffect(data,L"Logical Performed DropEffect",DROPEFFECT_MOVE);}else *effect=selected;}
    }
    void FinishGesture()noexcept{
        ++pageGeneration;
        if(auto live=Live(state))try{
            if(auto image=live->app.dragImage?live->app.dragImage->get():nullptr;image&&image->AwaitingLanding())image->Hide();
            live->HideFileDropHint();CancelPageTimer(*live);live->DragPreview(false);live->DropPreview();live->Draw(false);
        }catch(...){if(auto live=Live(state))NativeOleFailure(live->app,L"drop-cleanup",E_FAIL);}
        pageDirection=0;pageEntered=0;LeaveShortcut();
        try{NativeSetDropDescription(sourceData.get(),0,L"");}catch(...){}
        sourceData=nullptr;accepted=external=handoffFiles=hasFileData=false;try{payload=JsonObject{};}catch(...){payload=nullptr;}
    }
    void CancelPageTimer(Window &window){KillTimer(window.hwnd,97);window.dragPageDwell={};}
    void ArmPage(Window &window,UINT delay){
        com_ptr<TrialDrop> self;self.copy_from(this);auto sequence=pageGeneration;
        window.dragPageDwell=[self,sequence]{auto window=Live(self->state);if(!window||!self->accepted||self->pageGeneration!=sequence||!(GetAsyncKeyState(VK_LBUTTON)&0x8000))return;POINT p{};GetCursorPos(&p);ScreenToClient(window->hwnd,&p);self->PageHover(*window,p.x*96/window->dpi,p.y*96/window->dpi);};
        SetTimer(window.hwnd,97,std::max(10u,delay),nullptr);
    }
    void PageHover(Window &window,float x,float y){
        auto b=window.app.model.Find(window.boardId);int direction=x<36?-1:x>window.width-36?1:0;
        if(!b||!b->paged||b->pages.size()<2||!direction||y<36||y>window.height-36||!accepted||!window.AcceptDrag(payload)){CancelPageTimer(window);pageDirection=0;pageEntered=0;pageRepeated=false;return;}
        if(direction!=pageDirection){CancelPageTimer(window);pageDirection=direction;pageEntered=GetTickCount64();pageRepeated=false;ArmPage(window,600);return;}
        auto delay=pageRepeated?900ull:600ull,elapsed=GetTickCount64()-pageEntered;
        if(*pagePending)return;
        if(elapsed<delay){if(!window.dragPageDwell)ArmPage(window,static_cast<UINT>(delay-elapsed));return;}
        CancelPageTimer(window);
        auto at=std::find(b->pages.begin(),b->pages.end(),b->pageId);int index=static_cast<int>(at-b->pages.begin())+direction;
        if(index<0||index>=static_cast<int>(b->pages.size()))return;
        if(!window.folderId.empty())window.CloseFolder(true);
        JsonObject request;Put(request,L"op",std::wstring(L"drag-page"));Put(request,L"board",window.boardId);Put(request,L"page",b->pages[index]);request.Insert(L"drag",payload);
        *pagePending=true;auto pending=pagePending;com_ptr<TrialDrop> self;self.copy_from(this);auto sequence=pageGeneration;
        window.app.Request(request,[self,pending,sequence](JsonObject const&reply){*pending=false;if(self->pageGeneration!=sequence||!self->accepted)return;if(auto window=Live(self->state)){if(Bool(reply,L"ok")){self->pageEntered=GetTickCount64();self->pageRepeated=true;self->ArmPage(*window,900);}else self->CancelPageTimer(*window);}});
    }

  public:
    TrialDrop(std::shared_ptr<ProviderState> value,NativeShortcutDrop::BindTarget bind=NativeShortcutDrop::BindShellTarget) : state(std::move(value)),shortcut(bind,NativeShortcutDrop::Scope::FileSystem)
    {
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void **out) override
    {
        if (!out)
            return E_POINTER;
        *out = nullptr;
        if (iid != __uuidof(IUnknown) && iid != __uuidof(IDropTarget))
            return E_NOINTERFACE;
        *out = static_cast<IDropTarget *>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override
    {
        return ++refs;
    }
    ULONG STDMETHODCALLTYPE Release() override
    {
        auto n = --refs;
        if (!n)
            delete this;
        return n;
    }
    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject *data, DWORD keys, POINTL point, DWORD *effect) override
    {
        if(!effect)return E_POINTER;
        auto window = Live(state);
        DropDispatch dispatch(window);
        auto generation=++pageGeneration;
        if(window){CancelPageTimer(*window);window->dropPointer={};}
        pageDirection=0;pageEntered=0;pageRepeated=false;pagePending=std::make_shared<bool>(false);
        LeaveShortcut();sourceData=nullptr;if(data)sourceData.copy_from(data);
        descriptionKnown=false;descriptionEffect=0;descriptionTarget.clear();
        offered=effect?*effect:0;
        accepted=external=handoffFiles=hasFileData=false;
        bool read=window&&ReadDrag(data,payload);
        window=Live(state);
        if(!window||generation!=pageGeneration){FinishGesture();*effect=DROPEFFECT_NONE;return S_OK;}
        accepted=read&&window->AcceptDrag(payload);
        bool files=!window->GridEditing()&&window->app.model.desktopRuntime&&HasFiles(data);
        window=Live(state);
        if(!window||generation!=pageGeneration){FinishGesture();*effect=DROPEFFECT_NONE;return S_OK;}
        // A stale authenticated local payload must not become an external file
        // drag merely because the same data object also exposes CF_HDROP.
        if(read&&!accepted&&Str(payload,L"session")==window->app.model.session)files=false;
        hasFileData=files;
        external=files&&!accepted;handoffFiles=files&&(!accepted||InternalFiles(*window,payload));
        return DragOver(keys, point, effect);
    }
    HRESULT STDMETHODCALLTYPE DragOver(DWORD keys, POINTL point, DWORD *effect) override
    {
        if (!effect)
            return E_POINTER;
        *effect = DROPEFFECT_NONE;
        auto window = Live(state);
        DropDispatch dispatch(window);
        if(!window||!window->FolderHostValid()||(window->foregroundFolder&&window->closing)||window->GridEditing()){RejectShortcut(effect);return S_OK;}
        if(window&&window->app.model.desktopRuntime&&!window->GridEditing()){
            POINT p{point.x,point.y};ScreenToClient(window->hwnd,&p);
            if(ShortcutOver(*window,keys,point,p.x*96/window->dpi,p.y*96/window->dpi,effect))return S_OK;
        }
        if(handoffFiles&&window&&!window->GridEditing()){
            POINT p{point.x,point.y};ScreenToClient(window->hwnd,&p);float x=p.x*96/window->dpi,y=p.y*96/window->dpi;
            if(!ExternalHandoff(*window,x,y).empty()){
                CancelPageTimer(*window);pageDirection=0;pageEntered=0;window->DropPreview();
                if(auto image=window->app.dragImage?window->app.dragImage->get():nullptr)image->TrackLanding(window->hwnd,false);
                window->HideFileDropHint();SetDescription(0,L"");
                *effect=offered&DROPEFFECT_COPY;return S_OK;
            }
        }
        if (accepted && window)
        {
            POINT p{point.x, point.y};
            ScreenToClient(window->hwnd, &p);
            float x = p.x * 96 / window->dpi, y = p.y * 96 / window->dpi;
            PageHover(*window,x,y);
            window->TrackDropPointer(x,y);
            window->DragPreview(window->FolderDropOpen() &&
                                DropScope(true, window->panelRect, x, y) == FolderDropScope::Desktop);
            bool canDrop=!*pagePending&&window->AcceptDrag(payload)&&window->CanDrop(payload,x,y);
            if (canDrop)
                *effect = DROPEFFECT_MOVE&offered;
            auto destination=window->DropFolder(payload,x,y);
            if(!destination.empty()){
                *effect=canDrop&&NativeOrdinaryDragFiles(*window,payload)?NativeFolderDragEffect(*window,payload,destination,keys,offered):DROPEFFECT_NONE;
                if(NativeFolderReorderContext(*window,payload,destination)&&*effect==DROPEFFECT_MOVE){window->HideFileDropHint();SetDescription(0,L"");}
                else if(!FolderHint(*window,destination,*effect,point))*effect=DROPEFFECT_NONE;
            }else {window->HideFileDropHint();SetDescription(0,L"");}
            window=Live(state);if(!window)return S_OK;
            if(auto image=window->app.dragImage?window->app.dragImage->get():nullptr)
                image->TrackLanding(window->hwnd,*effect==DROPEFFECT_MOVE);
            window->DropPreview(&payload,x,y,*effect!=DROPEFFECT_NONE);
        }
        if(external&&window&&!window->GridEditing()){
            POINT p{point.x,point.y};ScreenToClient(window->hwnd,&p);float x=p.x*96/window->dpi,y=p.y*96/window->dpi;
            if(auto folder=window->ExternalDropFolder(x,y)){
                *effect=folder->empty()?NativeFolderDrop::Effect(keys,offered,true):NativeFolderTransferEffect(*window,*folder,keys,offered);
                if(!folder->empty()){if(!FolderHint(*window,*folder,*effect,point))*effect=DROPEFFECT_NONE;}
                else {window->HideFileDropHint();SetDescription(0,L"");}
            }else {window->HideFileDropHint();SetDescription(0,L"");}
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragLeave() override
    {
        auto window=Live(state);
        DropDispatch dispatch(window);
        ++pageGeneration;
        if(window){
            if(auto image=window->app.dragImage?window->app.dragImage->get():nullptr)image->TrackLanding(window->hwnd,false);
            window->HideFileDropHint();CancelPageTimer(*window);window->DragPreview(window->dragging&&!window->folderId.empty());window->DropPreview();window->Draw(false);
        }
        pageDirection=0;pageEntered=0;
        LeaveShortcut();NativeSetDropDescription(sourceData.get(),0,L"");sourceData=nullptr;
        accepted = external = handoffFiles = hasFileData = false;
        payload = JsonObject();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Drop(IDataObject *data, DWORD keys, POINTL point, DWORD *effect) override
    {
        if (!effect)
            return E_POINTER;
        DWORD allowed=*effect&(DROPEFFECT_COPY|DROPEFFECT_MOVE);
        *effect = DROPEFFECT_NONE;
        auto generation=pageGeneration;
        auto currentWindow=[&]()->Window*{auto view=generation==pageGeneration?Live(state):nullptr;return view&&view->FolderHostValid()&&(!view->foregroundFolder||!view->closing)?view:nullptr;};
        DropDispatch dispatch(Live(state));
        com_ptr<IDataObject> incoming;if(data)incoming.copy_from(data);
        auto window = Live(state);
        try{
        auto original=sourceData;
        if(original){
            com_ptr<IUnknown> oldIdentity,newIdentity;
            if(!incoming||FAILED(original->QueryInterface(__uuidof(IUnknown),oldIdentity.put_void()))||FAILED(incoming->QueryInterface(__uuidof(IUnknown),newIdentity.put_void()))||oldIdentity.get()!=newIdentity.get()){
                FinishGesture();return S_OK;
            }
        }
        window=currentWindow();
        if(window&&window->app.model.desktopRuntime&&!window->GridEditing()){
            POINT local{point.x,point.y};ScreenToClient(window->hwnd,&local);
            auto target=ShellTargetAt(*window,keys,local.x*96/window->dpi,local.y*96/window->dpi);
            if(target){
                // Do not fake a release-time DragOver or fall back to desktop
                // import if the actual handler or its identity became invalid.
                auto captured=*target;auto path=captured.path;auto revision=window->app.model.revision;
                if(window->app.model.fileDropAllowed&&shortcut.Active()&&shellTarget&&*shellTarget==captured&&shortcutAttempt==path&&shortcutRevision==revision){
                    if(captured.directory){CompleteFolder(*window,captured,data,keys,point,effect);FinishGesture();return S_OK;}
                    auto item=window->DropTarget(local.x*96/window->dpi,local.y*96/window->dpi);
                    if(!item||!AuthorizeShortcut(*window,data,*item,point)){FinishGesture();return S_OK;}
                    auto live=Live(state);POINT currentPoint{point.x,point.y};
                    if(live&&ScreenToClient(live->hwnd,&currentPoint)){
                        auto current=ShellTargetAt(*live,keys,currentPoint.x*96/live->dpi,currentPoint.y*96/live->dpi);
                        if(current&&*current==captured){
                            auto result=shortcut.Complete(data,keys,point);
                            if(SUCCEEDED(result.status))*effect=result.effect;
                        }
                    }
                }
                FinishGesture();return S_OK;
            }
        }
        JsonObject fresh;
        std::wstring attachment;
        bool files=handoffFiles&&window&&!window->GridEditing()&&HasFiles(incoming.get());
        window=currentWindow();
        if(!window){FinishGesture();return S_OK;}
        if(files){POINT local{point.x,point.y};ScreenToClient(window->hwnd,&local);attachment=ExternalHandoff(*window,local.x*96/window->dpi,local.y*96/window->dpi);}
        bool read=attachment.empty()&&!*pagePending&&ReadDrag(incoming.get(),fresh);
        window=currentWindow();
        if(!window){FinishGesture();return S_OK;}
        if (read&&window->AcceptDrag(fresh))
            window->Drop(fresh, point, effect, keys,offered);
        else if((external||!attachment.empty())&&window&&!window->GridEditing()&&window->app.model.desktopRuntime){
            POINT local{point.x,point.y};ScreenToClient(window->hwnd,&local);
            float x=local.x*96/window->dpi,y=local.y*96/window->dpi;auto handoff=attachment;
            auto folder=handoff.empty()?window->ExternalDropFolder(x,y):std::nullopt;
            if(!handoff.empty()?bool(allowed&DROPEFFECT_COPY):bool(folder&&allowed))try{
                auto revision=window->app.model.revision;
                auto paths=DropFiles(incoming.get());
                window=currentWindow();
                if(!window||window->app.model.revision!=revision){FinishGesture();return S_OK;}
                POINT current{point.x,point.y};ScreenToClient(window->hwnd,&current);
                float currentX=current.x*96/window->dpi,currentY=current.y*96/window->dpi;
                if(handoff.empty()?window->ExternalDropFolder(currentX,currentY)!=folder:ExternalHandoff(*window,currentX,currentY)!=handoff){FinishGesture();return S_OK;}
                JsonObject request;Put(request,L"op",std::wstring(handoff.empty()?L"import":L"card-action"));Put(request,L"board",window->boardId);request.Insert(L"paths",paths);Put(request,L"allowedEffects",static_cast<double>(allowed));
                if(!handoff.empty()){Put(request,L"kind",std::wstring(L"handoff-attach"));Put(request,L"cardId",handoff);}
                else if(!folder->empty())Put(request,L"folder",*folder);
                request.Insert(L"control",JsonValue::CreateBooleanValue((keys&MK_CONTROL)!=0));request.Insert(L"shift",JsonValue::CreateBooleanValue((keys&MK_SHIFT)!=0));
                // Wait for attachment persistence or the Shell transaction before reporting completion to
                // the source. Pump only while this OLE Drop call is active.
                struct Completion{bool done=false,ok=false;DWORD effect=DROPEFFECT_NONE;};auto completion=std::make_shared<Completion>();
                auto &application=window->app;
                bool queued=application.Request(request,[completion](JsonObject const &response){completion->ok=Bool(response,L"ok");if(completion->ok)completion->effect=static_cast<DWORD>(Num(response.GetNamedObject(L"result"),L"effect"));completion->done=true;});
                auto requestId=static_cast<long long>(Num(request,L"id"));
                MSG message{};while(queued&&!completion->done&&currentWindow()&&!application.stopping){
                    auto received=GetMessageW(&message,nullptr,0,0);
                    if(received<=0){if(received==0)PostQuitMessage(static_cast<int>(message.wParam));break;}
                    TranslateMessage(&message);DispatchMessageW(&message);
                }
                if(!completion->done)application.callbacks.erase(requestId);
                if(completion->done&&completion->ok&&(allowed&completion->effect)){
                    if(!handoff.empty()){if(completion->effect==DROPEFFECT_COPY)*effect=DROPEFFECT_COPY;}
                    else if(!folder->empty()&&completion->effect==DROPEFFECT_MOVE){
                        WriteFileDropEffect(data,L"Performed DropEffect",DROPEFFECT_NONE);
                        WriteFileDropEffect(data,L"Logical Performed DropEffect",DROPEFFECT_MOVE);
                    }else if(completion->effect==DROPEFFECT_COPY||completion->effect==DROPEFFECT_MOVE)*effect=completion->effect;
                }
            }catch(...){*effect=DROPEFFECT_NONE;}
        }
        }catch(hresult_error const &error){if(auto live=Live(state))NativeOleFailure(live->app,L"drop-target",error.code().value);*effect=DROPEFFECT_NONE;}
        catch(...){if(auto live=Live(state))NativeOleFailure(live->app,L"drop-target",E_FAIL);*effect=DROPEFFECT_NONE;}
        FinishGesture();
        return S_OK;
    }
};
void InstallDrop(Window &window)
{
    auto target = new TrialDrop(window.providerState);
    HRESULT hr = RegisterDragDrop(window.hwnd, target);
    target->Release();
    check_hresult(hr);
}
void RemoveDrop(Window &window)
{
    if (window.hwnd)
        RevokeDragDrop(window.hwnd);
}
inline void NativeOleFailure(App &app,wchar_t const *phase,HRESULT result)noexcept{
    try{JsonObject detail;Put(detail,L"stage",std::wstring(phase));Put(detail,L"hresult",static_cast<double>(result));app.Telemetry(L"drag-error",detail);}catch(...){}
}
inline void NativeDropFeedbackPaint(Window &window,wchar_t const *stage)noexcept{
    try{window.Draw();}catch(hresult_error const &e){NativeOleFailure(window.app,stage,e.code().value);}catch(...){NativeOleFailure(window.app,stage,E_FAIL);}
}
inline void NativeDropFeedbackEnd(std::shared_ptr<ProviderState> const &state,std::set<std::wstring> const &keys,bool reset)noexcept{
    if(auto source=Live(state)){
        for(auto const &key:keys)source->pendingDragKeys.erase(key);
        source->desktopStamp.valid=source->panelStamp.valid=false;
        if(reset)try{source->ResetFolderAvoidance();}catch(...){NativeOleFailure(source->app,L"drop-feedback-reset",E_FAIL);}
        NativeDropFeedbackPaint(*source,L"drop-feedback-result-paint");
    }
}
inline void NativeOleFeedback(std::shared_ptr<ProviderState> const &source,std::unique_ptr<TrialDragImage> &image)noexcept{
    // OLE pumps messages: the source may have closed since the last callback.
    // Its image holds a Window reference, so release it before reading it again.
    if(!Live(source)){image.reset();return;}
    if(image)try{image->Move();}catch(...){
        image.reset();
        if(auto window=Live(source);window&&!window->dragKeys.empty()){
            window->dragKeys.clear();window->desktopStamp.valid=window->panelStamp.valid=false;
            NativeDropFeedbackPaint(*window,L"drag-image-fallback-paint");
        }
    }
}
struct NativeOleSourceScope{
    std::shared_ptr<ProviderState> state;TrialData *data;std::unique_ptr<TrialDragImage> &image;bool active=true;
    void Finish()noexcept{
        if(!active)return;
        active=false;data->feedback={};data->ending={};
        auto previous=std::move(image);
        if(auto window=Live(state)){
            // Release this gesture only. File-operation pending keys belong to
            // their own backend replies and may represent an actual transfer.
            window->dragging=window->pressed=false;window->dragKeys.clear();window->desktopStamp.valid=window->panelStamp.valid=false;
            try{window->DropPreview();}catch(hresult_error const &e){NativeOleFailure(window->app,L"cleanup-preview",e.code().value);}catch(...){NativeOleFailure(window->app,L"cleanup-preview",E_FAIL);}
            try{window->DragPreview(false);}catch(...){NativeOleFailure(window->app,L"cleanup-gesture",E_FAIL);}
            try{window->Draw();}catch(hresult_error const &e){NativeOleFailure(window->app,L"cleanup-paint",e.code().value);}catch(...){NativeOleFailure(window->app,L"cleanup-paint",E_FAIL);}
            if(previous)try{previous->RetireAfterHandoff();}catch(...){NativeOleFailure(window->app,L"cleanup-handoff",E_FAIL);}
            if(window->app.folderHostDrainPending)window->app.QueueRenderWork();
        }
    }
    ~NativeOleSourceScope(){Finish();}
};
void OleDrag(Window &window,JsonObject const &payload,std::vector<std::wstring> const &paths,NativeOleLoop loop,BOOL (WINAPI *cursor)(LPPOINT))
{
    auto &app=window.app;wchar_t const *stage=L"data";
    try{
    com_ptr<TrialData> data;data.attach(new TrialData(payload,paths));
    std::unique_ptr<TrialDragImage> image;NativeOleSourceScope cleanup{window.providerState,data.get(),image};
    struct ActiveImage {
        App &app;
        std::unique_ptr<TrialDragImage> const *previous;
        ~ActiveImage(){app.dragImage=previous;}
    } active{app,app.dragImage};
    auto preparedKeys=window.pressLiftKeys;
    bool prepared=window.pressLift&&window.pressLift->Surface();
    auto preparedPaint=window.rootRedraws;
    image=std::move(window.pressLift);
    if(window.hwnd)KillTimer(window.hwnd,Window::PressLiftTimer);
    window.pressLiftKeys.clear();
    window.pressLiftPreparing=false;
    try{
        POINT pointer{};
        if(!cursor(&pointer))throw_last_error();
        if(image&&image->Captured(Str(payload,L"anchor")))image->Move(pointer);
        else image=std::make_unique<TrialDragImage>(window,payload,pointer);
        data->feedback=[source=window.providerState,&image]{NativeOleFeedback(source,image);};
    }catch(...){image.reset();app.Telemetry(L"drag-image-unavailable");}
    long long released=0;double hideMs=0;HRESULT decision=S_OK;bool landing=false;
    data->ending=[&,source=window.providerState](HRESULT action){
        released=Clock();decision=action;
        if(!Live(source)){image.reset();return;}
        if(image)try{landing=image->BeginRelease(action);}catch(...){image.reset();}
        hideMs=Millis(released);
    };
    DWORD effect = 0;
    window.dragging = true;
    window.dragKeys.clear();
    // Hide only tiles for which OLE has a moving image. A failed capture
    // still permits the drag and keeps the original tile visible.
    if(image&&image->Surface())for(auto const &entry:payload.GetNamedArray(L"keys")){
        std::wstring key(entry.GetString());
        if(image->Captured(key))window.dragKeys.insert(std::move(key));
    }
    // Covers disabled lift motion and sources without a prepared press image.
    if(std::any_of(window.dragKeys.begin(),window.dragKeys.end(),[&](auto const &key){return window.DropMotionOwns(key);}))window.ClearDropMotion();
    // A successful press lift already painted these same source holes. Keep
    // the retained surface; DrawIfChanged still validates revision, icons,
    // focus and selection. A changed/failed capture must repaint as before.
    if(!prepared||preparedKeys!=window.dragKeys||preparedPaint!=window.rootRedraws)window.desktopStamp.valid=window.panelStamp.valid=false;
    stage=L"source-paint";
    if(window.interactionHover)window.SyncInteraction(window.filePointerPoint.x,window.filePointerPoint.y,!window.filePointerKnown);
    window.Draw();
    DWORD allowed=DROPEFFECT_MOVE|DROPEFFECT_COPY;
    if(!paths.empty())allowed|=DROPEFFECT_LINK;
    stage=L"ole-loop";
    app.dragImage=&image;
    HRESULT result=loop(data.get(),data.get(),allowed,&effect);
    app.dragImage=active.previous;
    // No file I/O or telemetry in QueryContinueDrag: measure in memory, then
    // record after the destination has returned control.
    double destinationMs=released?Millis(released):0;
    cleanup.Finish();
    JsonObject timing;Put(timing,L"imageHiddenMs",landing?destinationMs:hideMs);Put(timing,L"destinationAfterReleaseMs",destinationMs);
    timing.Insert(L"heldForDesktopTarget",JsonValue::CreateBooleanValue(landing));
    Put(timing,L"releaseDecision",static_cast<double>(decision));Put(timing,L"oleResult",static_cast<double>(result));Put(timing,L"effect",static_cast<double>(effect));
    app.Telemetry(L"drag-release-completed",timing);
    stage=L"ole-result";check_hresult(result);
    }catch(hresult_error const &e){NativeOleFailure(app,stage,e.code().value);throw;}catch(...){NativeOleFailure(app,stage,E_FAIL);throw;}
}
