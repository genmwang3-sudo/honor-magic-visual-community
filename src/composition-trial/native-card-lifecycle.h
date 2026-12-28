#pragma once

namespace NativeCardImageBlend {
// Interpolate premultiplied RGBA once. Complementary Visual opacities still
// source-over each other, reducing an opaque pixel to .75 alpha at halfway.
struct Effect : implements<Effect,Windows::Graphics::Effects::IGraphicsEffect,
    Windows::Graphics::Effects::IGraphicsEffectSource,NativeEffectAbi::IGraphicsEffectD2D1Interop>{
    hstring name=L"mix";
    hstring Name()const{return name;}void Name(hstring const &value){name=value;}
    HRESULT __stdcall GetEffectId(GUID *id)noexcept override{if(!id)return E_POINTER;*id=CLSID_D2D1ArithmeticComposite;return S_OK;}
    HRESULT __stdcall GetNamedPropertyMapping(LPCWSTR key,UINT *index,NativeEffectAbi::GRAPHICS_EFFECT_PROPERTY_MAPPING *mapping)noexcept override{
        if(!key||!index||!mapping)return E_POINTER;
        *index=D2D1_ARITHMETICCOMPOSITE_PROP_COEFFICIENTS;
        if(wcscmp(key,L"Source1Amount")==0)*mapping=NativeEffectAbi::GRAPHICS_EFFECT_PROPERTY_MAPPING_VECTORY;
        else if(wcscmp(key,L"Source2Amount")==0)*mapping=NativeEffectAbi::GRAPHICS_EFFECT_PROPERTY_MAPPING_VECTORZ;
        else return E_INVALIDARG;return S_OK;
    }
    HRESULT __stdcall GetPropertyCount(UINT *count)noexcept override{if(!count)return E_POINTER;*count=2;return S_OK;}
    HRESULT __stdcall GetProperty(UINT index,ABI::Windows::Foundation::IPropertyValue **value)noexcept override{
        if(!value)return E_POINTER;*value=nullptr;try{Windows::Foundation::IInspectable property{nullptr};
        if(index==D2D1_ARITHMETICCOMPOSITE_PROP_COEFFICIENTS){const float coefficients[]{0,1,0,0};property=Windows::Foundation::PropertyValue::CreateSingleArray(coefficients);}
        else if(index==D2D1_ARITHMETICCOMPOSITE_PROP_CLAMP_OUTPUT)property=Windows::Foundation::PropertyValue::CreateBoolean(true);
        else return E_INVALIDARG;property.as<ABI::Windows::Foundation::IPropertyValue>().copy_to(value);return S_OK;}catch(...){return to_hresult();}
    }
    HRESULT __stdcall GetSourceCount(UINT *count)noexcept override{if(!count)return E_POINTER;*count=2;return S_OK;}
    HRESULT __stdcall GetSource(UINT index,NativeEffectAbi::IGraphicsEffectSource **value)noexcept override{
        if(!value)return E_POINTER;*value=nullptr;if(index>1)return E_INVALIDARG;
        try{CompositionEffectSourceParameter(index?L"landing":L"source").as<NativeEffectAbi::IGraphicsEffectSource>().copy_to(value);return S_OK;}catch(...){return to_hresult();}
    }
};
}

// One bounded, event-triggered scene for the whole renderer. These snapshots
// never own layout: the authenticated successful reply and its current model do.
struct NativeCardLifecycle {
    struct Image {CompositionDrawingSurface surface{nullptr};float2 pixels{},body{};float pad=0;size_t bytes=0;};
    App &app;uint64_t generation=0,pickerEpoch=0;long long request=0,revision=0;ULONGLONG deadline=0;
    bool add=false,confirmed=false,running=false,constructing=false,closing=false,cancelRequested=false,finishRequested=false;
    std::wstring board,page,key,kind;int columns=0,rows=0;long long workspace=0;
    std::shared_ptr<ProviderState> destination;
    std::weak_ptr<PopupLife> picker;
    HWND hwnd=nullptr;Windows::UI::Composition::Desktop::DesktopWindowTarget target{nullptr};
    ContainerVisual root{nullptr},body{nullptr};CompositionPropertySet pose{nullptr};
    CompositionEffectBrush blend{nullptr};
    struct Completion {std::atomic_bool alive{true};HWND relay=nullptr;uint64_t generation=0;DWORD pid=0,thread=0;};
    std::shared_ptr<Completion> completion;CompositionScopedBatch batch{nullptr};event_token completed{};bool completionHooked=false;
    Image source,landing;D2D1_RECT_F from{},to{};float sourceDpi=96,destinationDpi=96;
    bool dissolve=false,physicalFolder=false;
    Tile sourceFolder;mutable long long sourceObservedRevision=-1;
    std::wstring folderId;
    std::map<std::wstring,D2D1_RECT_F> releaseOrigins;
    std::set<std::wstring> alreadyOnDesktop;
    struct ReleasedMember{std::wstring key;D2D1_RECT_F from,to;Image image;};
    std::vector<ReleasedMember> released;
    CompositionBrush folderGlass{nullptr};D2D1_RECT_F folderGlassBody{};float folderGlassRadius=0;
    float gridX=0,gridY=0,stepX=0,stepY=0;
    static constexpr size_t ReleaseLimit=64,SourceMemberLimit=2048;
    bool StageFolderRelease(JsonObject const &,JsonObject const &);
    bool ReleasedMembersCurrent(Window &)const;
    bool PendingFolderCurrent(Window &)const;
    void AddReleasedMembers(RECT const &);
    size_t bytes=0,hostEstimate=0;static constexpr size_t Limit=8*1024*1024,HostLimit=32*1024*1024;
    static constexpr int AddMs=420,RemoveMs=230,ReplyBudgetMs=1800;
    // The existing backend dissolve deadline is 60s. This bounded snapshot
    // wait must accommodate a normal human confirmation without holding state.
    static constexpr int FolderReplyBudgetMs=65000;
    explicit NativeCardLifecycle(App &value):app(value){}
    ~NativeCardLifecycle(){Release();}
    static float Width(D2D1_RECT_F r){return r.right-r.left;}static float Height(D2D1_RECT_F r){return r.bottom-r.top;}
    static bool Valid(D2D1_RECT_F r){return std::isfinite(r.left)&&std::isfinite(r.top)&&std::isfinite(r.right)&&std::isfinite(r.bottom)&&Width(r)>0&&Height(r)>0&&Width(r)<16384&&Height(r)<16384;}
    static D2D1_RECT_F Screen(HWND hwnd,D2D1_RECT_F rect,float dpi){POINT p{};check_bool(ClientToScreen(hwnd,&p));float u=dpi/96.f;return {p.x+rect.left*u,p.y+rect.top*u,p.x+rect.right*u,p.y+rect.bottom*u};}
    static float Lift(D2D1_RECT_F from,D2D1_RECT_F to,float dpi){return std::min(36.f*dpi/96,std::hypot(to.left-from.left,to.top-from.top)*.08f);}
    static float2 Position(D2D1_RECT_F from,D2D1_RECT_F to,float p,float dpi){p=std::clamp(p,0.f,1.f);return {from.left+(to.left-from.left)*p,from.top+(to.top-from.top)*p-Lift(from,to,dpi)*4*p*(1-p)};}
    static std::optional<D2D1_RECT_F> PreviewBounds(NativePopup const &picker){
        if(picker.pickerPaneMotion)return {};
        auto row=std::find_if(picker.rows.begin(),picker.rows.end(),[&](auto const &r){return r.action==L"size"&&r.active&&!r.offscreen&&static_cast<int>(r.value)==picker.pickerSize;});
        if(row==picker.rows.end())return {};auto footprint=row->rect;footprint.bottom-=NativeCardPicker::Caption;auto step=picker.PickerStep();
        auto rect=NativeCardGeometry::FromGrid(footprint,picker.pickerDetailScale*step.width/96,8*picker.pickerDetailScale*step.height/96);
        auto view=picker.PickerViewport();if(rect.left<view.left||rect.top<view.top||rect.right>view.right||rect.bottom>view.bottom)return {};
        rect.left+=picker.contentX;rect.right+=picker.contentX;rect.top+=picker.contentY;rect.bottom+=picker.contentY;return rect;
    }
    bool Current()const{
        if(add&&!running){auto life=picker.lock();auto p=life?life->owner:nullptr;
            if(!p||!p->hwnd||!p->visible||p->dismissing||p->opening||p->dpi!=sourceDpi||p->pickerType!=kind||p->pickerViewEpoch!=pickerEpoch)return false;
            auto rect=PreviewBounds(*p);if(!rect)return false;auto current=Screen(p->hwnd,*rect,p->dpi);
            if(std::abs(current.left-from.left)>.5f||std::abs(current.top-from.top)>.5f||std::abs(current.right-from.right)>.5f||std::abs(current.bottom-from.bottom)>.5f)return false;
        }
        auto w=Live(destination);auto b=app.model.Find(board);
        bool valid=w&&w->hwnd&&w->folderId.empty()&&!w->GridEditing()&&b&&w->boardId==board&&b->pageId==page&&w->dpi==destinationDpi&&
            !w->sessionPaused&&!app.stageDesktopHidden&&app.model.workspaceVersion==workspace&&
            IsWindowVisible(w->hwnd)&&!IsIconic(w->hwnd)&&NativeMotion(app.model)&&!NativeLowPower(app.model)&&!app.stopping;
        return valid&&(!dissolve||confirmed||running||PendingFolderCurrent(*w));
    }
    Image Capture(Window &w,Tile const &tile,D2D1_RECT_F rect,float dpi,NativeCardRenderPurpose purpose){
        Image image;float unit=dpi/96.f;image.pad=std::ceil(24*unit);image.body={Width(rect)*unit,Height(rect)*unit};
        image.pixels={std::ceil(image.body.x)+2*image.pad,std::ceil(image.body.y)+2*image.pad};
        double estimate=double(image.pixels.x)*image.pixels.y*4;
        if(!Valid(rect)||estimate<=0||estimate>Limit||bytes+estimate>Limit)throw hresult_error(E_OUTOFMEMORY,L"Card motion snapshot budget");
        if(w.estimatedSurfaceBytes+w.AdditionalSurfaceBytes()+bytes+static_cast<size_t>(estimate)>SurfaceLimit)throw hresult_error(E_OUTOFMEMORY);
        image.bytes=static_cast<size_t>(estimate);
        NativeRenderScope rendering(app.relay);if(!rendering)throw hresult_error(E_ABORT);
        image.surface=app.graphics.composition.CreateDrawingSurface({image.pixels.x,image.pixels.y},Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,Windows::Graphics::DirectX::DirectXAlphaMode::Premultiplied);
        NativeAppsPanel::DrawSurface(image.surface,dpi,{0,0},[&](auto c){
            c->Clear(D2D1::ColorF(0,0));float pad=image.pad/unit;
            auto body=D2D1::RectF(pad,pad,pad+Width(rect),pad+Height(rect));
            if(purpose==NativeCardRenderPurpose::Preview&&NativeCardGeometry::Transparent(tile)){auto life=picker.lock();auto popup=life?life->owner:nullptr;NativePaint paint(c,app.graphics,popup&&popup->dark);paint.Fill(body,D2D1::ColorF(popup&&popup->dark?0x364653:0x506778),NativeMetrics::FloatingRadius);}
            if(tile.card)w.PaintCard(c,tile,body,purpose);
            else{DragTileAppearance appearance;appearance.folderGlass=!tile.folder.empty()&&bool(folderGlass);w.PaintTile(c,tile,body,0,false,true,&appearance);}
        });
        bytes+=image.bytes;return image;
    }
    void Release()noexcept{
        if(closing)return;closing=true;
        if(completion)completion->alive=false;
        if(batch&&completionHooked){try{batch.Completed(completed);}catch(...){}completionHooked=false;}batch=nullptr;completion.reset();
        if(deadline&&app.relay&&(!app.cardLifecycle||app.cardLifecycle.get()==this))KillTimer(app.relay,App::CardLifecycleTimer);deadline=0;
        // Device recovery can close a target before this owner receives its
        // cancellation. Cleanup must still retire the HWND and owned surfaces.
        try{if(body){body.StopAnimation(L"Offset");body.StopAnimation(L"Scale");body.StopAnimation(L"Opacity");}}catch(...){}
        try{if(pose)pose.StopAnimation(L"Progress");}catch(...){}
        try{if(blend){blend.Properties().StopAnimation(L"mix.Source1Amount");blend.Properties().StopAnimation(L"mix.Source2Amount");}}catch(...){}
        try{if(target)target.Root(nullptr);}catch(...){}
        target=nullptr;body=nullptr;root=nullptr;pose=nullptr;blend=nullptr;
        source={};landing={};sourceFolder={};released.clear();releaseOrigins.clear();alreadyOnDesktop.clear();folderGlass=nullptr;bytes=0;hostEstimate=0;
        auto old=std::exchange(hwnd,nullptr);if(old&&IsWindow(old)){SetWindowLongPtrW(old,GWLP_USERDATA,0);DestroyWindow(old);}
    }
    static LRESULT CALLBACK Proc(HWND hwnd,UINT m,WPARAM w,LPARAM l){
        auto scene=reinterpret_cast<NativeCardLifecycle*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
        if(m==WM_NCCREATE){scene=static_cast<NativeCardLifecycle*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(scene));}
        if(m==WM_NCHITTEST)return HTTRANSPARENT;if(m==WM_MOUSEACTIVATE)return MA_NOACTIVATE;if(m==WM_ERASEBKGND)return 1;
        if(scene&&scene->running&&!scene->constructing&&!scene->closing&&(m==WM_DPICHANGED||m==WM_DISPLAYCHANGE)){
            auto app=&scene->app;app->CancelCardLifecycle();return 0;
        }
        return DefWindowProcW(hwnd,m,w,l);
    }
    SpriteVisual Sprite(Image const &image,float2 base){
        auto c=app.graphics.compositor;auto v=c.CreateSpriteVisual();
        float2 ratio{base.x/image.body.x,base.y/image.body.y};v.Size(image.pixels*ratio);
        v.Offset({-image.pad*ratio.x,-image.pad*ratio.y,0});v.Brush(c.CreateSurfaceBrush(image.surface));body.Children().InsertAtTop(v);return v;
    }
    void BlendImages(){
        auto c=app.graphics.compositor;auto base=source.body;
        // Both rasters use the same body coordinate system even when the
        // picker, destination DPI and padding differ. Preserve the full halo.
        float2 low{},high=base;
        for(auto const *image:{&source,&landing}){
            auto ratio=base/image->body;
            low={std::min(low.x,-image->pad*ratio.x),std::min(low.y,-image->pad*ratio.y)};
            high={std::max(high.x,(image->pixels.x-image->pad)*ratio.x),std::max(high.y,(image->pixels.y-image->pad)*ratio.y)};
        }
        auto factory=c.CreateEffectFactory(make<NativeCardImageBlend::Effect>(),{L"mix.Source1Amount",L"mix.Source2Amount"});
        blend=factory.CreateBrush();
        for(auto const &[name,image]:{std::pair{L"source",&source},std::pair{L"landing",&landing}}){
            auto ratio=base/image->body;auto brush=c.CreateSurfaceBrush(image->surface);
            brush.Stretch(CompositionStretch::None);brush.HorizontalAlignmentRatio(0);brush.VerticalAlignmentRatio(0);
            brush.TransformMatrix({ratio.x,0,0,ratio.y,-image->pad*ratio.x-low.x,-image->pad*ratio.y-low.y});
            blend.SetSourceParameter(name,brush);
        }
        auto visual=c.CreateSpriteVisual();visual.Offset({low.x,low.y,0});visual.Size(high-low);visual.Brush(blend);body.Children().InsertAtTop(visual);
    }
    void Start(Window &w,Tile const *tile){
        if(!Current())throw hresult_error(E_ABORT);
        constructing=true;struct EndConstruction{NativeCardLifecycle &scene;~EndConstruction(){scene.constructing=false;}}endConstruction{*this};
        if(add){if(!tile||!tile->card||Str(tile->card,L"type")!=kind||Num(tile->card,L"columns")!=columns||Num(tile->card,L"rows")!=rows||!w.IsOnscreen(key))throw hresult_error(E_ABORT);
            auto rect=w.CardBounds(key);to=Screen(w.hwnd,rect,w.dpi);landing=Capture(w,*tile,rect,w.dpi,NativeCardRenderPurpose::Detached);
        }else to=from;
        if(!Valid(from)||!Valid(to))throw hresult_error(E_INVALIDARG);
        float pad=std::max(source.pad,landing.pad)+Lift(from,to,destinationDpi)+16;
        RECT box{static_cast<LONG>(std::floor(std::min(from.left,to.left)-pad)),static_cast<LONG>(std::floor(std::min(from.top,to.top)-pad)),
                 static_cast<LONG>(std::ceil(std::max(from.right,to.right)+pad)),static_cast<LONG>(std::ceil(std::max(from.bottom,to.bottom)+pad))};
        if(dissolve)for(auto const &member:released){float gutter=member.image.pad+16;
            box.left=std::min(box.left,static_cast<LONG>(std::floor(std::min(member.from.left,member.to.left)-gutter)));
            box.top=std::min(box.top,static_cast<LONG>(std::floor(std::min(member.from.top,member.to.top)-gutter)));
            box.right=std::max(box.right,static_cast<LONG>(std::ceil(std::max(member.from.right,member.to.right)+gutter)));
            box.bottom=std::max(box.bottom,static_cast<LONG>(std::ceil(std::max(member.from.bottom,member.to.bottom)+gutter)));
        }
        hostEstimate=static_cast<size_t>(box.right-box.left)*(box.bottom-box.top)*4;
        if(box.right-box.left>32768||box.bottom-box.top>32768||hostEstimate>HostLimit||w.estimatedSurfaceBytes+w.AdditionalSurfaceBytes()+bytes+hostEstimate>SurfaceLimit)throw hresult_error(E_OUTOFMEMORY);
        WNDCLASSW wc{};wc.hInstance=GetModuleHandleW(nullptr);wc.lpfnWndProc=Proc;wc.lpszClassName=L"MagicCardLifecycle";RegisterClassW(&wc);
        hwnd=CreateWindowExW(WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_NOREDIRECTIONBITMAP,wc.lpszClassName,L"",WS_POPUP|WS_DISABLED,box.left,box.top,box.right-box.left,box.bottom-box.top,w.hwnd,nullptr,wc.hInstance,this);
        if(!hwnd)throw_last_error();
        check_bool(SetLayeredWindowAttributes(hwnd,0,255,LWA_ALPHA));
        auto c=app.graphics.compositor;
        check_hresult(c.as<abiComposition::Desktop::ICompositorDesktopInterop>()->CreateDesktopWindowTarget(hwnd,FALSE,reinterpret_cast<abiComposition::Desktop::IDesktopWindowTarget**>(put_abi(target))));
        root=c.CreateContainerVisual();root.Size({float(box.right-box.left),float(box.bottom-box.top)});body=c.CreateContainerVisual();body.Size(source.body);root.Children().InsertAtTop(body);target.Root(root);body.Offset({from.left-box.left,from.top-box.top,0});
        pose=c.CreatePropertySet();pose.InsertScalar(L"Progress",0);pose.InsertVector3(L"From",{from.left-box.left,from.top-box.top,0});pose.InsertVector3(L"To",{to.left-box.left,to.top-box.top,0});
        pose.InsertVector3(L"EndScale",add?float3{Width(to)/source.body.x,Height(to)/source.body.y,1}:float3{.82f,.82f,1});pose.InsertScalar(L"Lift",add?Lift(from,to,destinationDpi):0);
        auto expression=[&](CompositionObject const &v,wchar_t const *property,wchar_t const *text){auto e=c.CreateExpressionAnimation(text);e.SetReferenceParameter(L"motion",pose);v.StartAnimation(property,e);};
        expression(body,L"Offset",L"Lerp(motion.From,motion.To,motion.Progress)+Vector3(0,-motion.Lift*4*motion.Progress*(1-motion.Progress),0)");
        expression(body,L"Scale",add?L"Lerp(Vector3(1,1,1),motion.EndScale,motion.Progress)*(1+0.035*4*motion.Progress*(1-motion.Progress))":L"Lerp(Vector3(1,1,1),motion.EndScale,motion.Progress)");
        if(!add)body.CenterPoint({source.body.x/2,source.body.y/2,0});
        if(add){
            BlendImages();
            expression(blend.Properties(),L"mix.Source1Amount",L"1-Clamp((motion.Progress-0.68)/0.32,0,1)");
            expression(blend.Properties(),L"mix.Source2Amount",L"Clamp((motion.Progress-0.68)/0.32,0,1)");
        }else{Sprite(source,source.body);expression(body,L"Opacity",L"1-motion.Progress");
            if(folderGlass){auto glass=c.CreateSpriteVisual();glass.Size({Width(folderGlassBody),Height(folderGlassBody)});glass.Offset({folderGlassBody.left,folderGlassBody.top,0});glass.Brush(folderGlass);auto shape=NativeCornerGeometry::Shape{c};shape.Size(glass.Size());shape.CornerRadius({folderGlassRadius,folderGlassRadius});glass.Clip(c.CreateGeometricClip(shape));body.Children().InsertAtBottom(glass);}}
        auto animation=c.CreateScalarKeyFrameAnimation();animation.InsertKeyFrame(0,0);animation.InsertKeyFrame(1,1,c.CreateCubicBezierEasingFunction(add?float2{.2f,0}:float2{.32f,0},add?float2{.18f,1}:float2{.67f,0}));
        int duration=add?AddMs:RemoveMs;animation.Duration(std::chrono::milliseconds(duration));
        SetWindowPos(hwnd,HWND_TOP,box.left,box.top,box.right-box.left,box.bottom-box.top,SWP_NOACTIVATE|SWP_NOOWNERZORDER|SWP_SHOWWINDOW);
        completion=std::make_shared<Completion>();completion->relay=app.relay;completion->generation=generation;completion->thread=GetWindowThreadProcessId(app.relay,&completion->pid);
        std::weak_ptr<Completion> weak=completion;batch=c.CreateScopedBatch(CompositionBatchTypes::Animation);
        completed=batch.Completed([weak](auto const &,auto const &){if(auto token=weak.lock();token&&token->alive){DWORD pid=0;auto tid=GetWindowThreadProcessId(token->relay,&pid);if(tid==token->thread&&pid==token->pid)PostMessageW(token->relay,App::CardLifecycleComplete,static_cast<WPARAM>(token->generation),0);}});completionHooked=true;
        if(dissolve)AddReleasedMembers(box);
        pose.StartAnimation(L"Progress",animation);batch.End();running=true;
        if(cancelRequested)throw hresult_error(E_ABORT);
        // The batch determines the normal handoff. One delayed cleanup covers a
        // lost completion without any frame timer or wait on the render thread.
        int completeMs=dissolve&&!released.empty()?std::max(duration,NativeDesktopPlacement::SettleMs):duration;
        deadline=GetTickCount64()+completeMs+500;
        if(!SetTimer(app.relay,App::CardLifecycleTimer,completeMs+500,nullptr))throw hresult_error(E_ABORT);
    }
};
#include "native-folder-lifecycle.h"
inline size_t App::CardLifecycleBytes()const{return cardLifecycle?cardLifecycle->bytes:0;}
inline bool App::CardLifecycleRunning(uint64_t generation)const{return cardLifecycle&&cardLifecycle->generation==generation&&cardLifecycle->running;}
inline void App::CancelCardLifecycle(bool repaint){
    if(!cardLifecycle)return;
    if(cardLifecycle->constructing){cardLifecycle->cancelRequested=true;return;}
    if(repaint&&NativeRenderScope::busy){cardLifecycle->finishRequested=true;QueueRenderWork();return;}
    auto old=std::move(cardLifecycle);
    if(auto life=old->picker.lock();life&&life->owner){auto sourcePopup=life->owner;bool hidden=sourcePopup->pickerFlightHidden;sourcePopup->pickerFlightHidden=false;if(hidden&&sourcePopup->visible&&!sourcePopup->dismissing&&!stopping)try{sourcePopup->Draw();}catch(hresult_error const &){}}
    if(auto w=Live(old->destination)){
        if(w->cardLifecycleHidden==old->key){w->cardLifecycleHidden.clear();w->desktopStamp.valid=false;}
        for(auto const &member:old->released)if(w->folderLifecycleHidden.erase(member.key))w->desktopStamp.valid=false;
        if(repaint&&w->hwnd&&!stopping){try{
            // Restore the same retained drawing surface before retiring the
            // cover; do not expose the old blank surface while rerasterizing.
            auto before=w->cardRedraws;
            if(!old->dissolve&&w->desktopStamp.valid&&w->desktopSurface)w->DrawCards(true,old->kind);
            if(w->cardRedraws==before){w->desktopStamp.valid=false;w->Draw();}
            w->SyncMediaTitles();w->SyncMediaSliders();w->SyncEncoSliders();w->ScheduleBilibiliRotation();
        }catch(hresult_error const &){w->desktopStamp.valid=false;deviceRecoveryPending=true;QueueRenderWork();}}
    }
    old->Release();
}
inline void App::InvalidateCardLifecycle(Window const &window){if(cardLifecycle&&cardLifecycle->destination==window.providerState)CancelCardLifecycle(false);}
inline void App::ValidateCardLifecycle(Window const &window){
    if(!cardLifecycle||cardLifecycle->destination!=window.providerState||cardLifecycle->constructing)return;
    if(!cardLifecycle->Current()){CancelCardLifecycle(false);return;}
    if(cardLifecycle->running){auto tile=const_cast<Window&>(window).Find(cardLifecycle->key);
        if(cardLifecycle->add){
            if(!tile||!tile->card||Str(tile->card,L"type")!=cardLifecycle->kind){CancelCardLifecycle(false);return;}
            auto r=NativeCardLifecycle::Screen(window.hwnd,const_cast<Window&>(window).CardBounds(tile->key),window.dpi);auto target=cardLifecycle->to;
            if(std::abs(r.left-target.left)>.5f||std::abs(r.top-target.top)>.5f||std::abs(r.right-target.right)>.5f||std::abs(r.bottom-target.bottom)>.5f)CancelCardLifecycle(false);
        }else if(tile||cardLifecycle->dissolve&&!cardLifecycle->ReleasedMembersCurrent(*const_cast<Window*>(&window)))CancelCardLifecycle(false);
    }
}
inline uint64_t App::PrepareCardAdd(NativePopup &picker){
    CancelCardLifecycle();if(cardLifecycle)return 0;auto w=std::find_if(windows.begin(),windows.end(),[&](auto const &p){return p->boardId==picker.pickerBoard;});
    if(w==windows.end()||!picker.visible||picker.dismissing||picker.opening||picker.pickerPaneMotion||!picker.hwnd||!relay)return 0;
    auto &window=**w;auto board=model.Find(window.boardId);if(!board||!NativeMotion(model)||NativeLowPower(model)||window.GridEditing()||!window.folderId.empty())return 0;
    auto definition=picker.PickerDefinition();auto sizes=NativeCardPicker::Sizes(definition);
    if(picker.pickerSize<0||static_cast<unsigned>(picker.pickerSize)>=sizes.Size())return 0;
    auto visibleBody=NativeCardLifecycle::PreviewBounds(picker);if(!visibleBody)return 0;
    auto bounds=*visibleBody;bounds.left-=picker.contentX;bounds.right-=picker.contentX;bounds.top-=picker.contentY;bounds.bottom-=picker.contentY;
    try{
        auto scene=std::make_unique<NativeCardLifecycle>(*this);scene->add=true;scene->generation=++cardLifecycleGeneration;
        scene->board=window.boardId;scene->page=board->pageId;scene->workspace=model.workspaceVersion;scene->destination=window.providerState;scene->destinationDpi=window.dpi;scene->sourceDpi=picker.dpi;scene->picker=picker.life;scene->pickerEpoch=picker.pickerViewEpoch;
        scene->kind=Str(definition,L"type");auto size=sizes.GetAt(static_cast<unsigned>(picker.pickerSize)).GetObject();scene->columns=static_cast<int>(Num(size,L"columns"));scene->rows=static_cast<int>(Num(size,L"rows"));
        Tile tile;tile.key=L"picker:"+scene->kind;tile.name=Str(definition,L"title");tile.card=JsonObject{};Put(tile.card,L"type",scene->kind);Put(tile.card,L"columns",scene->columns);Put(tile.card,L"rows",scene->rows);tile.card.Insert(L"settings",JsonObject{});if(auto custom=definition.TryLookup(L"custom"))tile.card.Insert(L"custom",custom);
        {Window preview(*this,L"card-motion-preview");preview.materialPreview=picker.Glass();
         scene->source=scene->Capture(preview,tile,{0,0,NativeCardLifecycle::Width(bounds),NativeCardLifecycle::Height(bounds)},picker.dpi,NativeCardRenderPurpose::Preview);}
        // Snapshot paint may issue bounded icon/telemetry requests. Bind only
        // after it is complete; the caller immediately uses the next request.
        scene->request=nextId+1;
        bounds.left+=picker.contentX;bounds.right+=picker.contentX;bounds.top+=picker.contentY;bounds.bottom+=picker.contentY;
        scene->from=NativeCardLifecycle::Screen(picker.hwnd,bounds,picker.dpi);auto generation=scene->generation;
        if(cardLifecycle||generation!=cardLifecycleGeneration)return 0;
        scene->deadline=GetTickCount64()+NativeCardLifecycle::ReplyBudgetMs;cardLifecycle=std::move(scene);
        if(!SetTimer(relay,CardLifecycleTimer,NativeCardLifecycle::ReplyBudgetMs,nullptr)){CancelCardLifecycle();return 0;}return generation;
    }catch(...){CancelCardLifecycle();return 0;}
}
inline uint64_t App::PrepareCardRemove(Window &window,Tile const &tile){
    CancelCardLifecycle();if(cardLifecycle)return 0;auto board=model.Find(window.boardId);
    if(!board||!relay||!window.hwnd||!window.folderId.empty()||window.GridEditing()||!window.IsOnscreen(tile.key)||window.DragSourceHidden(tile.key)||!NativeMotion(model)||NativeLowPower(model))return 0;
    try{
        auto scene=std::make_unique<NativeCardLifecycle>(*this);scene->generation=++cardLifecycleGeneration;
        scene->board=window.boardId;scene->page=board->pageId;scene->workspace=model.workspaceVersion;scene->destination=window.providerState;scene->destinationDpi=window.dpi;
        scene->key=tile.key;scene->kind=Str(tile.card,L"type");auto bounds=window.CardBounds(tile.key);scene->from=NativeCardLifecycle::Screen(window.hwnd,bounds,window.dpi);
        scene->source=scene->Capture(window,tile,bounds,window.dpi,NativeCardRenderPurpose::Detached);scene->request=nextId+1;auto generation=scene->generation;
        if(cardLifecycle||generation!=cardLifecycleGeneration)return 0;
        scene->deadline=GetTickCount64()+NativeCardLifecycle::ReplyBudgetMs;cardLifecycle=std::move(scene);
        if(!SetTimer(relay,CardLifecycleTimer,NativeCardLifecycle::ReplyBudgetMs,nullptr)){CancelCardLifecycle();return 0;}return generation;
    }catch(...){CancelCardLifecycle();return 0;}
}
inline void App::CardLifecycleReply(JsonObject const &reply){
    if(!cardLifecycle||static_cast<long long>(Num(reply,L"id"))!=cardLifecycle->request)return;
    auto &scene=*cardLifecycle;if(scene.confirmed)return;
    auto value=reply.TryLookup(L"snapshot");
    if(!Bool(reply,L"ok")||!value||value.ValueType()!=JsonValueType::Object||!model.AcceptsSnapshot(value.GetObject())||!scene.Current()){CancelCardLifecycle();return;}
    if(scene.dissolve){bool valid=false;try{auto result=reply.TryLookup(L"result");valid=Bool(reply,L"folderMotion")&&result&&result.ValueType()==JsonValueType::Object&&scene.StageFolderRelease(value.GetObject(),result.GetObject());}catch(...){}if(!valid){CancelCardLifecycle();return;}}
    if(scene.add){auto result=reply.TryLookup(L"result");if(!result||result.ValueType()!=JsonValueType::Object){CancelCardLifecycle();return;}
        auto id=Str(result.GetObject(),L"id");if(id.empty()||id.size()>100){CancelCardLifecycle();return;}scene.key=L"card:"+id;}
    scene.confirmed=true;scene.revision=static_cast<long long>(Num(value.GetObject(),L"revision"));
    if(scene.add)if(auto window=Live(scene.destination)){window->cardLifecycleHidden=scene.key;window->desktopStamp.valid=false;}
}
inline void App::CardLifecycleSnapshot(){
    if(!cardLifecycle)return;auto &scene=*cardLifecycle;
    if(!scene.Current()){CancelCardLifecycle();return;}
    auto w=Live(scene.destination);auto tile=w->Find(scene.key);
    if(scene.running){if(scene.add){auto current=tile?w->CardBounds(scene.key):D2D1_RECT_F{};auto screen=NativeCardLifecycle::Valid(current)?NativeCardLifecycle::Screen(w->hwnd,current,w->dpi):D2D1_RECT_F{};
        if(!tile||!tile->card||Str(tile->card,L"type")!=scene.kind||Num(tile->card,L"columns")!=scene.columns||Num(tile->card,L"rows")!=scene.rows||std::abs(screen.left-scene.to.left)>.5f||std::abs(screen.top-scene.to.top)>.5f||std::abs(screen.right-scene.to.right)>.5f||std::abs(screen.bottom-scene.to.bottom)>.5f)CancelCardLifecycle();
        }else if(tile||scene.dissolve&&!scene.ReleasedMembersCurrent(*w))CancelCardLifecycle();return;}
    if(!scene.confirmed){if(scene.dissolve&&!tile)CancelCardLifecycle();return;}
    if(model.revision<scene.revision)return;
    if(scene.add?!tile:tile!=nullptr){CancelCardLifecycle();return;}
    try{scene.Start(*w,tile);if(scene.add)if(auto life=scene.picker.lock();life&&life->owner){life->owner->pickerFlightHidden=true;life->owner->Draw();}}catch(hresult_error const &error){JsonObject detail;Put(detail,L"hresult",static_cast<double>(error.code().value));Telemetry(L"card-lifecycle-fallback",detail);CancelCardLifecycle();}catch(...){CancelCardLifecycle();}
}
