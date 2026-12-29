#pragma once
inline std::wstring NativeLevelTitle(std::wstring const &label,double value,bool muted){
    if(value<0)return label;
    return (muted?std::wstring(L"已静音 ·"):label)+L" "+std::to_wstring(static_cast<int>(std::lround(value*100)))+L"%";
}
inline std::wstring NativeExtractOtpCode(std::wstring const &title,std::wstring const &body){
    std::wstring text=title+L" "+body;
    std::wstring lower=text;
    for(auto &ch:lower)if(ch>=L'A'&&ch<=L'Z')ch=static_cast<wchar_t>(ch-L'A'+L'a');
    static wchar_t const *const keywords[]={
        L"验证码",L"校验码",L"动态码",L"登录码",L"安全码",L"确认码",L"一次性密码",L"口令",
        L"verification code",L"security code",L"auth code",L"login code",L"one-time",
        L"passcode",L"otp",L"code is",L"code:",L"code："
    };
    bool hasKeyword=false;
    for(auto kw:keywords){if(lower.find(kw)!=std::wstring::npos){hasKeyword=true;break;}}
    if(!hasKeyword)return L"";
    auto isAlphaNum=[](wchar_t c){
        return (c>=L'0'&&c<=L'9')||(c>=L'a'&&c<=L'z')||(c>=L'A'&&c<=L'Z');
    };
    for(size_t i=0;i<text.size();){
        if(text[i]<L'0'||text[i]>L'9'){++i;continue;}
        size_t j=i;while(j<text.size()&&text[j]>=L'0'&&text[j]<=L'9')++j;
        size_t len=j-i;
        bool leftOk=(i==0)||!isAlphaNum(text[i-1]);
        bool rightOk=(j==text.size())||!isAlphaNum(text[j]);
        if(leftOk&&rightOk&&len>=4&&len<=8){
            std::wstring candidate=text.substr(i,len);
            if(len==4){
                int num=std::stoi(candidate);
                if(num>=1900&&num<=2099){
                    size_t back=i>12?i-12:0;
                    std::wstring ctx=lower.substr(back,i-back);
                    bool nearKeyword=(ctx.find(L':')!=std::wstring::npos||ctx.find(L'：')!=std::wstring::npos);
                    if(!nearKeyword){
                        for(auto kw:keywords){if(ctx.find(kw)!=std::wstring::npos){nearKeyword=true;break;}}
                    }
                    if(!nearKeyword){i=j;continue;}
                }
            }
            return candidate;
        }
        i=j;
    }
    return L"";
}
inline bool NativeCopyTextToClipboard(HWND owner,std::wstring const &text){
    if(text.empty())return false;
    if(!OpenClipboard(owner))return false;
    bool ok=false;
    if(EmptyClipboard()){
        size_t bytes=(text.size()+1)*sizeof(wchar_t);
        if(HGLOBAL mem=GlobalAlloc(GMEM_MOVEABLE,bytes)){
            if(auto dst=static_cast<wchar_t*>(GlobalLock(mem))){
                memcpy(dst,text.c_str(),bytes);
                GlobalUnlock(mem);
                ok=SetClipboardData(CF_UNICODETEXT,mem)!=nullptr;
                if(!ok)GlobalFree(mem);
            }else{
                GlobalFree(mem);
            }
        }
    }
    CloseClipboard();
    return ok;
}
// Fold motion retains two bounded text rasters; only the rounded geometry changes.
struct NativeFlyoutResize {
    static constexpr int Duration=240;
    NativeMorphFrame frame;SpriteVisual previous{nullptr},next{nullptr};RECT target{};size_t bytes=0;
    void Release(NativePopup &p){
        for(auto &[_,slider]:p.rangeVisuals)slider.Place(p.popupRoot);
        frame.Release();previous=nullptr;next=nullptr;bytes=0;
        if(p.visual)p.visual.IsVisible(true);if(p.materialVisual)p.materialVisual.IsVisible(true);
    }
    void Start(NativePopup &p,RECT before,RECT after,CompositionDrawingSurface const &old,size_t oldBytes,float oldHeight,SpriteVisual const &cover=nullptr){
        target=after;bytes=oldBytes;auto &g=p.app.graphics;auto c=g.compositor;float unit=p.dpi/96;
        RECT extent{std::min(before.left,after.left),std::min(before.top,after.top),std::max(before.right,after.right),std::max(before.bottom,after.bottom)};
        NativeLayerPosition(p.hwnd,extent.left,extent.top,extent.right-extent.left,extent.bottom-extent.top,SWP_NOACTIVATE);
        auto region=CreateRectRgn(0,0,extent.right-extent.left,extent.bottom-extent.top);if(!SetWindowRgn(p.hwnd,region,FALSE))DeleteObject(region);
        auto start=float2{(p.width-20)*unit,(oldHeight-20)*unit},end=float2{(p.width-20)*unit,(p.height-20)*unit};
        float rad=p.MaterialRadius();
        Preview70Theme theme{.dark=p.dark,.translucency=g.translucency};auto blur=p.materialVisual?p.materialVisual.Brush():CompositionBrush{nullptr};
        frame.Create(g,p.popupRoot,{start.x,std::max(start.y,end.y)},start,rad*unit,theme.Material(p.MaterialTier(),p.Glass()),p.dark,blur,unit,false);
        frame.root.Offset({static_cast<float>(before.left-extent.left)+10*unit,static_cast<float>(before.top-extent.top)+10*unit,0});
        auto pixels=[&](CompositionDrawingSurface const &surface,float height){auto v=c.CreateSpriteVisual();v.Size({p.width*unit,height*unit});v.Offset({-10*unit,-10*unit,0});v.Brush(c.CreateSurfaceBrush(surface));frame.content.Children().InsertAtTop(v);return v;};
        previous=pixels(old,oldHeight);next=pixels(p.surface,p.height);next.Opacity(0);
        for(auto &[_,slider]:p.rangeVisuals)slider.Place(frame.content,10*unit);
        frame.Animate(c,end,rad*unit,theme.Material(p.MaterialTier(),p.Glass()),Duration);
        NativeInteractionMotion::Vector(c,frame.root,L"Offset",{static_cast<float>(after.left-extent.left)+10*unit,static_cast<float>(after.top-extent.top)+10*unit,0},Duration);
        NativeInteractionMotion::Opacity(c,previous,0,Duration);NativeInteractionMotion::Opacity(c,next,1,Duration);
        if(cover&&cover.Parent())cover.Parent().Children().Remove(cover);
        p.interactionVisual.Release(p.popupRoot);p.visual.IsVisible(false);if(p.materialVisual)p.materialVisual.IsVisible(false);frame.root.IsVisible(true);
    }
};
inline size_t NativePopup::FlyoutResizeBytes()const{return flyoutResize?flyoutResize->bytes:0;}
inline void NativePopup::FinishFlyoutResize(bool redraw){
    if(flyoutResize&&redraw&&visible&&!dismissing&&NativeRenderScope::busy&&hwnd&&SetTimer(hwnd,91,16,nullptr))return;
    if(hwnd)KillTimer(hwnd,91);if(!flyoutResize){flyoutResizePending=false;return;}auto motion=std::move(flyoutResize);auto target=motion->target;
    if(motion->frame.root){float unit=dpi/96;float rad=MaterialRadius();motion->frame.SetSize({(width-20)*unit,(height-20)*unit},rad*unit);
        motion->frame.root.StopAnimation(L"Offset");motion->frame.root.Offset({10*unit,10*unit,0});}
    if(hwnd){float scale=dpi/96;int diam=static_cast<int>(2*MaterialRadius()*scale);int w=target.right-target.left,h=target.bottom-target.top;NativeLayerPosition(hwnd,target.left,target.top,w,h,SWP_NOACTIVATE);
        if(popupRoot)popupRoot.Size({static_cast<float>(w),static_cast<float>(h)});if(popupScene)popupScene.Size({static_cast<float>(w),static_cast<float>(h)});
        auto region=NativeCornerGeometry::GuardedRegion(0,0,w+1,h+1,diam,diam);if(!SetWindowRgn(hwnd,region,FALSE))DeleteObject(region);
    }
    if(redraw&&visible&&!dismissing){auto foreground=surface;auto bytes=surfaceBytes;surface=nullptr;surfaceBytes=0;
        try{Draw();}catch(...){surface=foreground;surfaceBytes=bytes;motion->Release(*this);throw;}}
    motion->Release(*this);
    if(std::exchange(flyoutResizePending,false)&&redraw&&visible&&!dismissing)ResizeFlyout(true);
}
// Bounded transient flyout. Uses the Dock's compositor spring, no frame timer.
// Only connection events carry a peripheral kind. Never infer a device from an app title.
struct NativeNoticeStyle {
    wchar_t const *glyph=nullptr;
    float size=NativePanelType::Body,line=20,baseline=15;
    std::wstring reading,unit;
    explicit NativeNoticeStyle(JsonObject const &data){
        if(Str(data,L"sourceWidget")==L"@magic/keyboard-selector"){
            size=NativePanelType::NoticeStatus;line=24;baseline=18;
        }
        auto device=Str(data,L"peripheral");
        if(device==L"disk")glyph=L"hard-drive";
        if(device==L"power")glyph=L"zap";
        if(!glyph)return;
        reading=Str(data,L"reading");unit=Str(data,L"unit");
        if(reading.size()>6||reading.find_first_not_of(L"0123456789.")!=std::wstring::npos||
           (device==L"power"?unit!=L"W":unit!=L"Mb/s"&&unit!=L"Gb/s"))reading.clear();
    }
    void DrawReading(NativePaint &p,D2D1_RECT_F box)const{
        float x=box.left;
        auto draw=[&](std::wstring const &text,float em,int weight,D2D1_COLOR_F ink){
            if(x>=box.right)return;
            com_ptr<IDWriteTextLayout> layout;
            check_hresult(p.graphics.text->CreateTextLayout(text.c_str(),static_cast<UINT32>(text.size()),
                p.graphics.Format(em,false,weight),box.right-x,28,layout.put()));
            layout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
            layout->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM,28,22);
            p.c->DrawTextLayout({x,box.top},layout.get(),p.Color(ink),D2D1_DRAW_TEXT_OPTIONS_CLIP);
            DWRITE_TEXT_METRICS metrics{};check_hresult(layout->GetMetrics(&metrics));x+=metrics.width+4;
        };
        draw(reading,NativePanelType::NoticeValue,600,p.theme.Ink());
        draw(unit,NativePanelType::NoticeUnit,500,p.theme.Muted());
    }
};

inline void NativePopup::BuildFlyout(){
    const bool hadLeading=std::any_of(rows.begin(),rows.end(),[](auto const &r){return r.id==L"flyout-source-icon";});
    rows.clear();generic=true;auto data=Data();auto body=Str(data,L"text");if(body.size()>32768)body.resize(32768);
    auto capture=data.GetNamedObject(L"capture",JsonObject{});
    bool preview=!Str(capture,L"path").empty();
    if(DynamicPill()){
        double levelVal=Num(data,L"value",-1);
        bool isLevel=levelVal>=0;
        bool hasOtp=!Str(data,L"otpCode").empty();
        bool isCompactInfo=!isLevel&&!preview&&!hasOtp&&!Bool(data,L"openSource")&&body.find(L'\n')==std::wstring::npos&&body.size()<=48;
        float targetH=static_cast<float>(std::clamp(Num(data,L"pillHeight",40.),36.,48.));
        if(isLevel){
            data.Insert(L"compactPill",JsonValue::CreateBooleanValue(true));
            width=256.f;height=targetH;
            flyoutBody={};flyoutFullHeight=0;flyoutOverflow=false;flyoutIconBounds={};
            PopupRow row;row.key=row.id=row.action=L"flyout-level";row.label=Str(data,L"levelLabel");
            row.rect={38.f,(height-28.f)*0.5f,200.f,(height+28.f)*0.5f};row.enabled=true;row.control=L"range";row.value=levelVal;
            rows.push_back(row);
            return;
        }
        if(isCompactInfo){
            data.Insert(L"compactPill",JsonValue::CreateBooleanValue(true));
            auto titleStr=Str(data,L"title");
            bool hasDetail=!body.empty()&&body!=titleStr;
            std::wstring combined=hasDetail?(titleStr+L" · "+body):titleStr;
            com_ptr<IDWriteTextLayout> tl;
            float textW=80.f;
            if(SUCCEEDED(app.graphics.text->CreateTextLayout(combined.c_str(),static_cast<UINT32>(combined.size()),app.graphics.Format(13.f,false,500),260.f,32.f,tl.put()))){
                tl->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                DWRITE_TEXT_METRICS tm{};if(SUCCEEDED(tl->GetMetrics(&tm)))textW=tm.widthIncludingTrailingWhitespace;
            }
            width=std::clamp(std::ceil(36.f+textW+18.f),140.f,304.f);
            height=targetH;
            flyoutBody={};flyoutFullHeight=0;flyoutOverflow=false;flyoutIconBounds={};
            if(Bool(data,L"canOpen")){
                PopupRow row;row.key=row.id=row.action=L"flyout-open";row.label=titleStr;
                row.rect={0.f,1.f,width,height-1.f};row.enabled=true;row.control=L"notification-body";
                rows.push_back(row);
            }
            return;
        }
        data.Insert(L"compactPill",JsonValue::CreateBooleanValue(false));
    }
    const bool framed=preview||Bool(data,L"openSource");
    auto frame=NativePanelLayout::Content(MaterialBounds(),NativePanelLayout::NestedGutter,NativePanelLayout::NestedGutter);
    auto previewBounds=NativeCaptureBounds(MaterialBounds());
    float textLeft=framed?frame.left+NativePanelLayout::TextPadding:26.f;
    float titleTop=framed?frame.top+NativePanelLayout::TextVertical:24.f;
    flyoutIconBounds={};
    if(Bool(data,L"openSource")&&(notificationIcon.bitmap||Str(data,L"notificationAppId")==L"MagicCommunity.Snip")){
        flyoutIconBounds={textLeft,titleTop+2,textLeft+NativePanelLayout::NotificationIconSize,titleTop+2+NativePanelLayout::NotificationIconSize};
        frame=NativePanelLayout::AfterLeading(frame,flyoutIconBounds);
        textLeft=frame.left+NativePanelLayout::TextPadding;
    }
    float bodyTop=framed?titleTop+24+NativePanelLayout::NestedGap:60.f;
    float right=preview?previewBounds.left-NativePanelLayout::NestedGap-NativePanelLayout::TextPadding:framed?frame.right-NativePanelLayout::TextPadding:width-26;
    NativeNoticeStyle style(data);
    if(style.glyph){
        textLeft=94;right=width-34;bodyTop=58;
        if(!style.reading.empty())body.clear();
    }
    float textWidth=std::max(40.f,right-textLeft);auto format=app.graphics.Format(style.size,false);
    com_ptr<IDWriteTextLayout> layout;check_hresult(app.graphics.text->CreateTextLayout(body.c_str(),static_cast<UINT32>(body.size()),format,textWidth,131072,layout.put()));
    layout->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);layout->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM,style.line,style.baseline);
    DWRITE_TEXT_METRICS metrics{};layout->GetMetrics(&metrics);flyoutFullHeight=body.empty()?0:metrics.height;flyoutOverflow=flyoutFullHeight>style.line*3+.5f;
    float bodyHeight=body.empty()?0:std::min(flyoutFullHeight,flyoutExpanded?flyoutBodyLimit:style.line*3);
    if(!style.reading.empty())bodyHeight=flyoutFullHeight=28;
    flyoutBody={textLeft,bodyTop,right,bodyTop+bodyHeight};flyoutScroll=std::clamp(flyoutScroll,0.f,std::max(0.f,flyoutFullHeight-bodyHeight));
    auto add=[&](std::wstring id,std::wstring label,D2D1_RECT_F r,std::wstring control=L"button",double value=0){PopupRow row;row.key=row.id=id;row.action=id;row.label=label;row.rect=r;row.enabled=true;row.control=control;row.value=value;rows.push_back(row);};
    add(L"flyout-close",L"关闭",{width-52,18,width-22,46});
    if(Bool(data,L"openSource")&&!preview){
        add(L"flyout-source-title",L"打开通知来源",{frame.left,titleTop-NativePanelLayout::TextVertical,width-60,titleTop+24+NativePanelLayout::TextVertical},L"notification-body");
        if(bodyHeight>0)add(L"flyout-source-body",L"打开通知来源",{frame.left,flyoutBody.top-NativePanelLayout::TextVertical,frame.right,flyoutBody.bottom+NativePanelLayout::TextVertical},L"notification-body");
    }
    float y=flyoutBody.bottom+(body.empty()?0:8);
    auto otpCode=Str(data,L"otpCode");
    if(!otpCode.empty()){add(L"flyout-copy-otp",L"复制验证码 "+otpCode,{framed?frame.left:26.f,y,framed?right+NativePanelLayout::TextPadding:right,y+30});y+=36;}
    if(flyoutOverflow){add(L"flyout-fold",flyoutExpanded?L"收起":L"展开全文",{framed?frame.left:26.f,y,framed?right+NativePanelLayout::TextPadding:right,y+28});y+=32;}
    if(Num(data,L"value",-1)>=0){add(L"flyout-level",Str(data,L"levelLabel"),{26,y,width-26,y+46},L"range",Num(data,L"value"));y+=52;}
    if(!style.glyph&&Bool(data,L"canOpen")&&!Bool(data,L"openSource")){add(L"flyout-open",L"打开完整面板",{framed?frame.left:26.f,y,framed?frame.right:width-26,y+28});y+=32;}
    height=style.glyph?flyoutBody.bottom+36+(flyoutOverflow?40:0):std::max(preview?138.f:100.f,y+18);
    if(preview){
        previewBounds=NativeCaptureBounds(MaterialBounds());
        // The preview's parent body starts below the independent close action.
        previewBounds.top=std::max(previewBounds.top,46+NativePanelLayout::TextVertical);
        // Leave the close and fold actions independent of the notification source.
        add(L"flyout-source-title",L"打开通知来源",{frame.left,frame.top,previewBounds.left-NativePanelLayout::NestedGap,flyoutOverflow?flyoutBody.bottom+NativePanelLayout::TextVertical:MaterialBounds().bottom-NativePanelLayout::NestedGutter},L"notification-body");
        AddCapturePreview(Str(data,L"notificationId"),capture,previewBounds);
    }
    // Append the optional sibling so header/body/fold keyboard indices stay
    // stable. A late bitmap can change the target under a stationary pointer.
    if(flyoutIconBounds.right>flyoutIconBounds.left)add(L"flyout-source-icon",L"打开通知来源",flyoutIconBounds,L"notification-body");
    if(hover>=0&&hadLeading!=(flyoutIconBounds.right>flyoutIconBounds.left))hover=Hit(interactionPoint.x,interactionPoint.y);
}
inline void NativePopup::ResizeFlyout(bool animate){
    if(!hwnd)return;FinishFlyoutResize();if(flyoutResize){flyoutResizePending=true;return;}RECT before{};GetWindowRect(hwnd,&before);auto oldHeight=height;CompositionDrawingSurface oldSurface{nullptr};size_t oldBytes=0;
    BuildFlyout();float unit=dpi/96;
    auto raster=[&](float h){return static_cast<size_t>(std::ceil(width*unit))*static_cast<size_t>(std::ceil(h*unit))*4;};
    // Budget before allocating, including the old foreground during repaint.
    bool moving=animate&&visible&&NativeMotion(app.model)&&!measurement&&raster(oldHeight)+raster(height)+std::max(raster(oldHeight),raster(height))<=8*1024*1024;
    SpriteVisual preparation{nullptr};
    struct Uncover{NativePopup &p;SpriteVisual &v;~Uncover(){p.flyoutResizePainting=false;if(v&&v.Parent())v.Parent().Children().Remove(v);if(!p.flyoutResize&&p.visual)p.visual.IsVisible(true);}}uncover{*this,preparation};
    if(moving&&surface){auto c=app.graphics.compositor;preparation=c.CreateSpriteVisual();preparation.Brush(c.CreateSurfaceBrush(surface));preparation.Size({width*unit,oldHeight*unit});popupRoot.Children().InsertAtTop(preparation);visual.IsVisible(false);}
    if(moving){flyoutExpanded=!flyoutExpanded;BuildFlyout();flyoutResizePainting=true;surface=nullptr;Draw();oldSurface=surface;oldBytes=surfaceBytes;flyoutExpanded=!flyoutExpanded;flyoutResizePainting=false;}
    BuildFlyout();float scale=dpi/96;auto payload=packet.GetNamedObject(L"payload"),pos=payload.GetNamedObject(L"desiredPosition");
    POINT anchor{static_cast<LONG>(Num(pos,L"x")),static_cast<LONG>(Num(pos,L"y"))};MONITORINFO monitor{sizeof(monitor)};GetMonitorInfoW(MonitorFromPoint(anchor,MONITOR_DEFAULTTONEAREST),&monitor);
    int w=static_cast<int>(std::ceil(width*scale)),h=static_cast<int>(std::ceil(height*scale));
    RECT clampRect=DynamicPill()?monitor.rcMonitor:monitor.rcWork;
    auto origin=NativeHintPlacement::Origin(payload,clampRect,w,h);int x=origin.x,y=origin.y;
    NativeLayerPosition(hwnd,x,y,w,h,SWP_NOACTIVATE);
    if(popupRoot)popupRoot.Size({static_cast<float>(w),static_cast<float>(h)});if(popupScene)popupScene.Size({static_cast<float>(w),static_cast<float>(h)});
    int diam=static_cast<int>(2*MaterialRadius()*scale);
    auto region=NativeCornerGeometry::GuardedRegion(0,0,w+1,h+1,diam,diam);if(!SetWindowRgn(hwnd,region,FALSE))DeleteObject(region);
    if(moving){flyoutResizePainting=true;surface=nullptr;Draw();flyoutResizePainting=false;
        if(oldSurface&&oldBytes+surfaceBytes<=8*1024*1024){
            auto motion=std::make_shared<NativeFlyoutResize>();
            try{motion->Start(*this,before,{x,y,x+w,y+h},oldSurface,oldBytes,oldHeight,preparation);flyoutResize=motion;if(!SetTimer(hwnd,91,256,nullptr))FinishFlyoutResize();return;}
            catch(...){motion->Release(*this);}
        }
    }
    Draw();
}
inline void NativePopup::PaintFlyout(ID2D1DeviceContext *c){
    NativePaint p(c,app.graphics,dark);if(!flyoutResizePainting)p.Material(MaterialBounds(),MaterialTier(),Glass(),MaterialRadius());
    NativeContour::RoundedLayer content(app.graphics,c,MaterialBounds(),MaterialRadius());
    auto title=Str(Data(),L"title");if(title.size()>512)title.resize(512);
    NativeNoticeStyle style(Data());
    if(CompactPill()){
        double levelVal=Num(Data(),L"value",-1);
        if(levelVal>=0){
            bool isBright=Str(Data(),L"levelKind")==L"brightness";
            bool isMuted=Bool(Data(),L"muted");
            auto iconKey=isBright?L"brightness":(isMuted?L"volume-x":L"volume");
            p.Icon(iconKey,{12.f,(height-18.f)*0.5f,30.f,(height+18.f)*0.5f},isMuted?p.theme.Muted():p.theme.Ink());
            for(auto const &row:rows)if(row.control==L"range")PaintRange(p,row);
            std::wstring pct=isMuted?L"静音":std::to_wstring(static_cast<int>(std::lround(levelVal*100)))+L"%";
            p.Text(pct,{202.f,1.f,width-12.f,height-1.f},12.5f,p.theme.Ink(),600,DWRITE_TEXT_ALIGNMENT_TRAILING);
            return;
        }
        auto widget=Str(Data(),L"sourceWidget");
        wchar_t const *iconKey=style.glyph?style.glyph
            :(widget==L"@magic/keyboard-selector"?L"keyboard"
            :(widget==L"@magic/media-popup"?L"music":L"notifications"));
        p.Icon(iconKey,{12.f,(height-16.f)*0.5f,28.f,(height+16.f)*0.5f},p.theme.Accent());
        auto body=Str(Data(),L"text");
        std::wstring line=(!body.empty()&&body!=title)?(title+L" · "+body):title;
        auto fmt=app.graphics.Format(13.f,false,500);
        com_ptr<IDWriteTextLayout> tl;
        float textSpace=std::max(20.f,width-48.f);
        check_hresult(app.graphics.text->CreateTextLayout(line.c_str(),static_cast<UINT32>(line.size()),fmt,textSpace,height-2.f,tl.put()));
        tl->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        tl->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER,0,0};
        com_ptr<IDWriteInlineObject> ellipsis;
        check_hresult(app.graphics.text->CreateEllipsisTrimmingSign(fmt,ellipsis.put()));
        tl->SetTrimming(&trim,ellipsis.get());
        c->DrawTextLayout({34.f,1.f},tl.get(),p.Color(p.theme.Ink()),D2D1_DRAW_TEXT_OPTIONS_CLIP);
        return;
    }
    auto trimText=[&](std::wstring const &text,D2D1_RECT_F r,float size,bool wrap){
        auto format=app.graphics.Format(size,false,wrap?400:600);com_ptr<IDWriteTextLayout> layout;
        check_hresult(app.graphics.text->CreateTextLayout(text.c_str(),static_cast<UINT32>(text.size()),format,r.right-r.left,r.bottom-r.top,layout.put()));
        layout->SetWordWrapping(wrap?DWRITE_WORD_WRAPPING_WRAP:DWRITE_WORD_WRAPPING_NO_WRAP);
        DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER,0,0};com_ptr<IDWriteInlineObject> ellipsis;check_hresult(app.graphics.text->CreateEllipsisTrimmingSign(format,ellipsis.put()));layout->SetTrimming(&trim,ellipsis.get());
        if(wrap)layout->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM,style.line,style.baseline);c->DrawTextLayout({r.left,r.top},layout.get(),p.Color(p.theme.Ink()),D2D1_DRAW_TEXT_OPTIONS_CLIP);
    };
    const bool volume=Str(Data(),L"levelKind")==L"volume";
    if(volume)p.Icon(Bool(Data(),L"muted")?L"volume-x":L"volume",{26,24,46,44},p.theme.Ink());
    auto titleBounds=D2D1::RectF(volume?54.f:26.f,24,std::min(width-60,flyoutBody.right),48);
    auto source=std::find_if(rows.begin(),rows.end(),[](auto const &r){return r.id==L"flyout-source-title";});
    if(source!=rows.end()){auto content=NativePanelLayout::Content(source->rect);titleBounds={content.left,content.top,std::min(content.right,flyoutBody.right),content.top+24};}
    if(volume)titleBounds.left=std::max(titleBounds.left,54.f);
    if(notificationIcon.bitmap&&flyoutIconBounds.right>flyoutIconBounds.left){auto box=flyoutIconBounds;auto size=notificationIcon.bitmap->GetSize();if(size.width>0&&size.height>0){float fit=std::min((box.right-box.left)/size.width,(box.bottom-box.top)/size.height),cx=(box.left+box.right)/2,cy=(box.top+box.bottom)/2;c->DrawBitmap(notificationIcon.bitmap.get(),{cx-size.width*fit/2,cy-size.height*fit/2,cx+size.width*fit/2,cy+size.height*fit/2},1,D2D1_INTERPOLATION_MODE_LINEAR);}}
    else if(flyoutIconBounds.right>flyoutIconBounds.left)p.Icon(L"notifications",flyoutIconBounds,p.theme.MaterialMuted());
    auto time=Str(Data(),L"notificationTime");
    if(Bool(Data(),L"openSource")&&time.size()==5&&titleBounds.right-titleBounds.left>=140){p.Text(time,{titleBounds.right-42,titleBounds.top,titleBounds.right,titleBounds.bottom},11.5f,p.theme.MaterialMuted(),400,DWRITE_TEXT_ALIGNMENT_TRAILING);titleBounds.right-=50;}
    if(style.glyph){
        p.Icon(style.glyph,{40,34,68,62},p.theme.Muted());
        titleBounds={flyoutBody.left,26,flyoutBody.right-20,50};
    }
    p.PanelHeading(title,titleBounds);
    if(!style.reading.empty())style.DrawReading(p,flyoutBody);
    else if(flyoutFullHeight>0){
        auto text=Str(Data(),L"text");if(text.size()>32768)text.resize(32768);
        if(!flyoutExpanded)trimText(text,flyoutBody,style.size,true);
        else{c->PushAxisAlignedClip(flyoutBody,D2D1_ANTIALIAS_MODE_ALIASED);auto r=flyoutBody;r.top-=flyoutScroll;r.bottom=r.top+flyoutFullHeight;com_ptr<IDWriteTextLayout> layout;check_hresult(app.graphics.text->CreateTextLayout(text.c_str(),static_cast<UINT32>(text.size()),app.graphics.Format(style.size,false),r.right-r.left,flyoutFullHeight,layout.put()));layout->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);layout->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM,style.line,style.baseline);c->DrawTextLayout({r.left,r.top},layout.get(),p.Color(p.theme.Ink()),D2D1_DRAW_TEXT_OPTIONS_CLIP);c->PopAxisAlignedClip();}
    }
    for(auto const &row:rows){
        if(row.control==L"notification-body")continue;
        if(row.control==L"capture-preview"){PaintCapturePreview(p,row);continue;}
        if(row.id==L"flyout-close"){p.Icon(L"close",{row.rect.left+8,row.rect.top+8,row.rect.right-8,row.rect.bottom-8},p.theme.Muted());continue;}
        if(row.id==L"flyout-copy-otp"){
            p.Fill(row.rect,p.theme.Accent(),std::max(8.f,(row.rect.bottom-row.rect.top)*0.5f));
            p.Text(row.label,row.rect,12.5f,p.theme.OnAccent(),600,DWRITE_TEXT_ALIGNMENT_CENTER);
            continue;
        }
        if(row.control==L"range"){PaintRange(p,row);continue;}
        p.Text(row.label,source!=rows.end()?NativePanelLayout::Content(row.rect):row.rect,12,p.theme.Accent(),500);
    }
}
inline void NativePopup::SendFlyoutValue(bool final){
    if(hwnd)KillTimer(hwnd,90);flyoutScheduled=false;flyoutFinalPending|=final;
    if(!Flyout()||!visible||flyoutInFlight||!flyoutPending||!flyoutAdjust)return;
    auto now=GetTickCount64();if(hwnd&&!flyoutFinalPending&&now-flyoutLastSent<40){flyoutScheduled=true;SetTimer(hwnd,90,static_cast<UINT>(40-(now-flyoutLastSent)),nullptr);return;}
    flyoutFinalPending=false;flyoutLastSent=now;flyoutPending=false;flyoutInFlight=true;double value=Num(Data(),L"value");auto owner=life;auto adjust=flyoutAdjust;
    auto mode=Str(Data(),L"levelKind"),display=Str(Data(),L"displayId");
    bool wasMuted=Bool(Data(),L"muted");
    adjust(value,std::exchange(flyoutFeedback,false),[owner,mode,display,wasMuted](bool success,double actual,std::optional<bool> muted){
        auto self=owner?owner->owner:nullptr;
        if(!self||!self->visible||!self->Flyout()||Str(self->Data(),L"levelKind")!=mode||Str(self->Data(),L"displayId")!=display)return;
        self->flyoutInFlight=false;
        if(!success){self->flyoutPending=false;Put(self->Data(),L"text",std::wstring(L"设备未完成调节，请重试。"));self->ResizeFlyout();return;}
        self->flyoutEchoUntil=GetTickCount64()+1200;
        if(Bool(self->Data(),L"muted")!=wasMuted)muted.reset();
        double shown=self->flyoutPending||!std::isfinite(actual)||actual<0||actual>1?Num(self->Data(),L"value"):actual;
        self->SetFlyoutPresentation(shown,muted);
        self->Draw();
        if(self->flyoutPending)self->SendFlyoutValue();
    });
}
inline void NativePopup::SetFlyoutPresentation(double value,std::optional<bool> muted){
    auto data=Data();
    if(muted)data.Insert(L"muted",JsonValue::CreateBooleanValue(*muted));
    Put(data,L"value",value);
    caption=NativeLevelTitle(Str(data,L"levelLabel"),value,Bool(data,L"muted"));
    Put(data,L"title",caption);
    for(auto &row:rows)if(row.id==L"flyout-level")row.value=value;
}
inline void NativePopup::SetFlyoutValue(double value){
    if(!Flyout()||!std::isfinite(value))return;
    const auto previous=caption;
    SetFlyoutPresentation(std::clamp(value,0.,1.));
    flyoutPending=true;
    bool retained=false;
    for(auto const &row:rows)if(row.id==L"flyout-level"){retained=UpdateRangeVisual(row);break;}
    if(!hwnd){flyoutPending=false;return;}
    if(!retained||previous!=caption)InvalidateRect(hwnd,nullptr,FALSE);
    if(!flyoutInFlight&&!flyoutScheduled){flyoutScheduled=true;SetTimer(hwnd,90,40,nullptr);}KillTimer(hwnd,84);if(!flyoutDragging)SetTimer(hwnd,84,4200,nullptr);
}
inline bool NativePopup::FlyoutPointer(UINT message,WPARAM w,LPARAM l){
    if(!Flyout()||!visible||dismissing)return false;
    POINT point{GET_X_LPARAM(l),GET_Y_LPARAM(l)};if(message==WM_MOUSEWHEEL)ScreenToClient(hwnd,&point);
    float x=point.x*96/dpi,y=point.y*96/dpi;
    if(message==WM_MOUSEWHEEL){int hit=Hit(x,y);if(hit>=0&&rows[hit].control==L"range"&&Inside(RangeTrack(rows[hit]),x,y)){SetFlyoutValue(rows[hit].value+GET_WHEEL_DELTA_WPARAM(w)/120.*.02);return true;}}
    if(message==WM_LBUTTONDOWN){
        KillTimer(hwnd,84);int hit=Hit(x,y);
        if(hit>=0&&rows[hit].control==L"range"){flyoutDragging=true;flyoutStartValue=rows[hit].value;SetCapture(hwnd);auto r=RangeTrack(rows[hit]);SetFlyoutValue(NativeSlider::Fraction(r,x));return true;}
    }
    if(message==WM_MOUSEMOVE){KillTimer(hwnd,84);if(flyoutDragging)for(auto const &r:rows)if(r.control==L"range"){auto t=RangeTrack(r);SetFlyoutValue(NativeSlider::Fraction(t,x));return true;}}
    if(message==WM_LBUTTONUP&&flyoutDragging){flyoutDragging=false;for(auto const &r:rows)if(r.control==L"range"){auto t=RangeTrack(r);SetFlyoutValue(NativeSlider::Fraction(t,x));break;}flyoutFeedback=Str(Data(),L"levelKind")==L"volume"&&std::abs(Num(Data(),L"value")-flyoutStartValue)>.0001;if(GetCapture()==hwnd)ReleaseCapture();SendFlyoutValue(true);SetTimer(hwnd,84,4200,nullptr);return true;}
    if(message==WM_MOUSELEAVE&&!flyoutDragging){SetTimer(hwnd,84,flyoutExpanded?9000:1800,nullptr);}
    if(message==WM_CAPTURECHANGED&&flyoutDragging){
        flyoutDragging=false;
        for(auto const &row:rows)if(row.control==L"range"){UpdateRangeVisual(row);break;}
        SendFlyoutValue(true);SetTimer(hwnd,84,4200,nullptr);
    }
    if(message==WM_MOUSEWHEEL&&flyoutExpanded){flyoutScroll=std::clamp(flyoutScroll-GET_WHEEL_DELTA_WPARAM(w)/120.f*40,0.f,std::max(0.f,flyoutFullHeight-(flyoutBody.bottom-flyoutBody.top)));Draw();return true;}
    return false;
}
inline void NativePopup::ActivateFlyout(PopupRow const &row){
    if(row.id==L"flyout-copy-otp"){
        auto otp=Str(Data(),L"otpCode");
        if(!otp.empty())NativeCopyTextToClipboard(hwnd,otp);
        auto action=passiveDismiss;Hide(false);if(action)action();return;
    }
    if(row.id==L"flyout-close"){auto action=passiveDismiss;Hide(false);if(action)action();return;}
    if(row.control==L"capture-preview"){auto action=passiveCaptureCopy;Hide(false);if(action)action();return;}
    if(row.id==L"flyout-fold"){flyoutExpanded=!flyoutExpanded;flyoutScroll=0;ResizeFlyout(true);if(hwnd)SetTimer(hwnd,84,flyoutExpanded?9000:4200,nullptr);return;}
    if(row.id==L"flyout-open"||row.control==L"notification-body"){auto action=passiveClick;Hide(false);if(action)action();return;}
}
