#pragma once
#include "native-bar-raster.h"
inline float NativeBar::MeasureToolbarText(std::wstring const &text,float font) {
    auto key=std::to_wstring(font)+L":"+text;auto found=textWidths.find(key);if(found!=textWidths.end())return found->second;
    com_ptr<IDWriteTextLayout> layout;auto f=app.graphics.Format(font,false,500);
    check_hresult(app.graphics.text->CreateTextLayout(text.c_str(),static_cast<UINT32>(text.size()),f,65536,128,layout.put()));
    DWRITE_TEXT_METRICS metrics{};check_hresult(layout->GetMetrics(&metrics));
    if(textWidths.size()>=512)textWidths.clear();auto width=metrics.widthIncludingTrailingWhitespace;textWidths.emplace(std::move(key),width);return width;
}
inline JsonArray NativeBar::ToolbarContent(JsonObject const &item) {
    if(Str(item,L"type")==L"AppOrFile"){JsonObject span;Put(span,L"kind",std::wstring(L"image"));JsonArray result;result.Append(span);return result;}
    if(Bool(item,L"clock")){JsonObject span;Put(span,L"kind",std::wstring(L"text"));Put(span,L"value",ToolbarClock(data));JsonArray result;result.Append(span);return result;}
    auto value=item.TryLookup(L"content");if(value&&value.ValueType()==JsonValueType::Array)return value.GetArray();
    JsonArray result;JsonObject span;Put(span,L"kind",std::wstring(L"text"));Put(span,L"value",Str(item,L"label"));result.Append(span);return result;
}
inline float NativeBar::ToolbarContentWidth(JsonObject const &item) {
    if(Str(item,L"nativeModule")==L"magic.music")return NativeMusicLayout::Width(item,iconSize*.8f,[&](auto const &text,float font){return MeasureToolbarText(text,font);});
    if(Str(item,L"type")==L"Extension")return ExtensionNaturalWidth(item);
    if(Str(item,L"type")==L"Tray")return iconSize;
    if(Bool(item,L"clock")){
        auto text=ToolbarClock(data);auto digits=NativeClockLocale(Str(data,L"language")).GetNamedArray(L"digits");std::wstring widest=L"0";float maximum=0;
        for(auto const &v:digits){auto digit=std::wstring(v.GetString());float width=MeasureToolbarText(digit,iconSize*.8f);if(width>maximum){maximum=width;widest=digit;}}
        std::wstring sample;for(size_t i=0;i<text.size();){bool number=false;for(auto const &v:digits){auto digit=std::wstring(v.GetString());if(!digit.empty()&&text.compare(i,digit.size(),digit)==0){sample+=widest;i+=digit.size();number=true;break;}}if(!number)sample+=text[i++];}
        return MeasureToolbarText(sample,iconSize*.8f)+1;
    }
    float width=0;for(auto const &v:ToolbarContent(item)){auto s=v.GetObject();width+=Str(s,L"kind")==L"text"?MeasureToolbarText(Str(s,L"value"),iconSize*.8f):iconSize;}return width;
}
inline float NativeBar::ToolbarMetricWidth(JsonObject const &item){
    auto module=Str(item,L"nativeModule");
    if(module!=L"magic.cpu"&&module!=L"magic.gpu"&&module!=L"magic.memory"&&module!=L"magic.storage"&&module!=L"magic.network-usage")return 0;
    float digit=0;wchar_t widest=L'0';for(wchar_t c=L'0';c<=L'9';++c){float w=MeasureToolbarText(std::wstring(1,c),iconSize*.8f);if(w>digit){digit=w;widest=c;}}
    std::wstring digits(3,widest);
    if(module==L"magic.network-usage"){
        const auto decimal=digits.substr(0,2)+L"."+widest;
        float receive=0,send=0;
        for(auto const &rate:{digits+L" KB/s",digits+L" MB/s",digits+L" GB/s",
                              decimal+L" MB/s",decimal+L" GB/s",digits+L"+ GB/s"}){
            receive=std::max(receive,MeasureToolbarText(L"↓ "+rate,iconSize*.8f));
            send=std::max(send,MeasureToolbarText(L" ↑ "+rate,iconSize*.8f));
        }
        return iconSize+receive+send;
    }
    return iconSize+MeasureToolbarText(digits+L"%",iconSize*.8f);
}
inline std::wstring NativeDockTooltipText(std::wstring text){
    for(auto &c:text)if(c==L'\r'||c==L'\n'||c==L'\t')c=L' ';
    std::vector<size_t> ends;for(size_t i=0;i<text.size();){wchar_t c=text[i++];if(c>=0xd800&&c<=0xdbff&&i<text.size()&&text[i]>=0xdc00&&text[i]<=0xdfff)++i;ends.push_back(i);}
    if(ends.size()>10)text=text.substr(0,ends[8])+L"…";return text;
}
inline float NativeBar::ToolbarGroupWidth(std::vector<JsonObject> const &items){
    float result=0;std::wstring previous;for(size_t i=0;i<items.size();++i){auto compound=CompoundOwner(items[i]);if(i&&(compound.empty()||compound!=previous))result+=ToolbarItemGap(items[i-1],items[i]);if(!compound.empty()&&compound!=previous)result+=padding;result+=ItemWidth(items[i]);previous=compound;}return result;
}
inline bool NativeBar::PresentedDockPin(int index)const {
    if(Bool(data,L"dockPinDisplayChoice"))return monitorDockPinned;
    bool pinned=shell.DockPinValue(monitorDockPinned);
    // Only the pressed copy previews the next state on a single logical screen.
    bool preview=rows[index].enabled&&downId==rows[index].id&&!barDrag&&!pointerCancelled;
    return preview?!pinned:pinned;
}
inline void NativeBar::PaintToolbarItem(ID2D1DeviceContext *c,int index) {
    auto row=rows[index];auto item=entries[index];NativePaint p(c,app.graphics,ToolbarItemDark(index));auto &theme=p.theme;
    theme.whiteInk=TransparentToolbar()&&theme.dark;
    if(Str(item,L"type")==L"Extension"){PaintExtensionItem(c,index);return;}
    if(row.control==L"dynamic-pill"){
        float pw=row.rect.right-row.rect.left,ph=row.rect.bottom-row.rect.top;
        if(!FloatingIslands())p.Fill({0,1.f,pw,ph-1.f},theme.Raised(),std::max(8.f,(ph-2.f)*0.5f));
        auto pillState=Str(item,L"pillState");
        if(pillState==L"media"){
            p.Icon(L"music",{6.f,(ph-14.f)*0.5f,20.f,(ph+14.f)*0.5f},theme.Accent());
            auto text=Str(item,L"label");
            auto fmt=p.graphics.Format(iconSize*.8f,false,500);
            com_ptr<IDWriteTextLayout> tl;
            float space=std::max(12.f,pw-44.f);
            check_hresult(p.graphics.text->CreateTextLayout(text.c_str(),static_cast<UINT32>(text.size()),fmt,space,ph,tl.put()));
            tl->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            tl->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER,0,0};
            com_ptr<IDWriteInlineObject> sign;
            check_hresult(p.graphics.text->CreateEllipsisTrimmingSign(fmt,sign.put()));
            tl->SetTrimming(&trim,sign.get());
            c->DrawTextLayout({24.f,0.f},tl.get(),p.Color(theme.Ink()),D2D1_DRAW_TEXT_OPTIONS_CLIP);
            float bx=pw-16.f,cy=ph*0.5f;
            float heights[3]={5.f,10.f,7.f};
            for(int bi=0;bi<3;++bi){
                float bh=std::min(heights[bi],std::max(4.f,ph-10.f));
                p.Fill({bx+bi*4.f,cy-bh*0.5f,bx+bi*4.f+2.f,cy+bh*0.5f},theme.Accent(),1.f);
            }
        }else if(pillState==L"focus"){
            p.Fill({8.f,(ph-7.f)*0.5f,15.f,(ph+7.f)*0.5f},D2D1::ColorF(0xf97316,1.f),3.5f);
            auto label=Str(item,L"label");
            auto fmt=p.graphics.Format(iconSize*.8f,false,600);
            com_ptr<IDWriteTextLayout> tl;
            if(SUCCEEDED(p.graphics.text->CreateTextLayout(label.c_str(),static_cast<UINT32>(label.size()),fmt,std::max(12.f,pw-28.f),ph,tl.put()))){
                com_ptr<IDWriteTypography> typo;
                if(SUCCEEDED(p.graphics.text->CreateTypography(typo.put()))){
                    typo->AddFontFeature({DWRITE_FONT_FEATURE_TAG_TABULAR_FIGURES,1});
                    tl->SetTypography(typo.get(),{0,static_cast<UINT32>(label.size())});
                }
                tl->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                tl->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                c->DrawTextLayout({21.f,0.f},tl.get(),p.Color(theme.Ink()),D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
        }else if(pillState==L"notify"){
            p.Fill({8.f,(ph-7.f)*0.5f,15.f,(ph+7.f)*0.5f},theme.Accent(),3.5f);
            p.Text(Str(item,L"label"),{21.f,0.f,pw-6.f,ph},iconSize*.8f,theme.Ink(),500,DWRITE_TEXT_ALIGNMENT_LEADING);
        }else{
            float cy=ph*0.5f;
            D2D1_COLOR_F softMuted=theme.Muted();softMuted.a=std::min(softMuted.a,0.55f);
            D2D1_COLOR_F dotColor=(index==focus)?theme.Accent():softMuted;
            p.Fill({pw*0.5f-22.f,cy-2.5f,pw*0.5f-17.f,cy+2.5f},dotColor,2.5f);
            p.Fill({pw*0.5f-11.f,cy-2.f,pw*0.5f+17.f,cy+2.f},softMuted,2.f);
        }
        return;
    }
    if(row.control==L"dynamic-pill-badge"){
        float pw=row.rect.right-row.rect.left,ph=row.rect.bottom-row.rect.top;
        if(!FloatingIslands())p.Fill({0,1.f,pw,ph-1.f},theme.Raised(),std::max(8.f,(ph-2.f)*0.5f));
        auto badgeText=Str(item,L"label");
        float textW=MeasureToolbarText(badgeText,iconSize*.78f);
        float contentW=7.f+5.f+textW;
        float startX=std::max(6.f,(pw-contentW)*0.5f);
        p.Fill({startX,(ph-7.f)*0.5f,startX+7.f,(ph+7.f)*0.5f},theme.Accent(),3.5f);
        p.Text(badgeText,{startX+12.f,0.f,pw-4.f,ph},iconSize*.78f,theme.Ink(),600,DWRITE_TEXT_ALIGNMENT_LEADING);
        return;
    }
    auto module=Str(item,L"nativeModule");
    if(module==L"center.screenshot"){
        float x=(row.rect.right-row.rect.left-iconSize)/2,y=(row.rect.bottom-row.rect.top-iconSize)/2;
        toolbarSvg.Draw(c,L"scissors",{x,y,x+iconSize,y+iconSize},theme.Ink());
        return;
    }
    if(module==L"magic.dock-pin"||module==L"magic.stage-manager"){
        auto r=row.rect;
        float x=(r.right-r.left-iconSize)/2,y=(r.bottom-r.top-iconSize)/2;
        bool stage=module==L"magic.stage-manager";
        toolbarSvg.Draw(c,stage?L"panels-top-left":L"pin",{x,y,x+iconSize,y+iconSize},
            (stage?Bool(item,L"stageManagerEnabled"):PresentedDockPin(index))?theme.Accent():theme.Ink());
        return;
    }
    app.honor.Scheme(HonorScheme(app.model.preferences));
    float w=row.rect.right-row.rect.left,h=row.rect.bottom-row.rect.top;D2D1_RECT_F local{0,0,w,h};
    if(Str(item,L"nativeModule")==L"magic.music"){
        NativeMusicLayout::Paint(p,item,w,h,iconSize,index==focus?mediaHover:-1,downId==row.id?mediaDown:-1);return;
    }
    struct RestoreTransform{ID2D1DeviceContext *c;D2D1_MATRIX_3X2_F old;~RestoreTransform(){c->SetTransform(old);}}restore{c};c->GetTransform(&restore.old);
    if(downId==row.id&&!CompoundOwner(item).empty())c->SetTransform(D2D1::Matrix3x2F::Scale(.98f,.98f,{w/2,h/2})*D2D1::Matrix3x2F::Translation(0,1)*restore.old);
    // Interaction focus is kept in the model/UIA; decoration is reserved for the future HDR treatment.
    float x=(w-ToolbarContentWidth(item))/2,y=(h-iconSize)/2;
    auto bitmap=[&](std::wstring const &key,D2D1_RECT_F target,bool glyph){
        auto found=shell.icons.find(key);
        bool mask=glyph||(found!=shell.icons.end()&&found->second.neutralTrayGlyph);
        if(!mask&&app.honor.Draw(app.graphics,c,HonorAppFile(item,HonorScheme(app.model.preferences)),target))return true;
        if(found==shell.icons.end())return false;
        if(mask){auto mode=c->GetAntialiasMode();c->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);c->FillOpacityMask(found->second.bitmap.get(),p.Color(theme.Ink()),&target,nullptr);c->SetAntialiasMode(mode);}
        else {auto clip=NativeCornerGeometry::Path(c,target,iconSize*.3f);c->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(),clip.get()),nullptr);NativeRasterIcon(c,found->second.bitmap.get(),target);c->PopLayer();}return true;};
    if(Str(item,L"type")==L"Tray") {bitmap(row.id,{x,y,x+iconSize,y+iconSize},Bool(item,L"glyph"));return;}
    for(auto const &v:ToolbarContent(item)){
        auto span=v.GetObject();auto kind=Str(span,L"kind"),value=Str(span,L"value");
        if(kind==L"text") {
            float size=MeasureToolbarText(value,iconSize*.8f);
            bool tabular=Bool(item,L"clock")||Str(item,L"nativeModule")==L"magic.cpu"||Str(item,L"nativeModule")==L"magic.gpu"||Str(item,L"nativeModule")==L"magic.memory"||Str(item,L"nativeModule")==L"magic.storage"||Str(item,L"nativeModule")==L"magic.network-usage";
            if(tabular){
                com_ptr<IDWriteTextLayout> tl;
                if(SUCCEEDED(p.graphics.text->CreateTextLayout(value.c_str(),static_cast<UINT32>(value.size()),p.graphics.Format(iconSize*.8f,false,500),size+4.f,h,tl.put()))){
                    com_ptr<IDWriteTypography> typo;
                    if(SUCCEEDED(p.graphics.text->CreateTypography(typo.put()))){
                        typo->AddFontFeature({DWRITE_FONT_FEATURE_TAG_TABULAR_FIGURES,1});
                        tl->SetTypography(typo.get(),{0,static_cast<UINT32>(value.size())});
                    }
                    tl->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                    tl->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                    c->DrawTextLayout({x,0.f},tl.get(),p.Color(theme.Ink()),D2D1_DRAW_TEXT_OPTIONS_CLIP);
                }else p.Text(value,{x,0,x+size+.25f,h},iconSize*.8f,theme.Ink(),500);
            }else p.Text(value,{x,0,x+size+.25f,h},iconSize*.8f,theme.Ink(),500);
            x+=size;
        }
        else {auto r=D2D1::RectF(x,y,x+iconSize,y+iconSize);
            if(Str(item,L"nativeModule")==L"magic.user"&&PaintNativeUserAvatar(app,p,r)){}
            else if(kind==L"icon"){auto official=HonorModuleGlyph(item);if(NativeToolbarSvg::Brand(official)&&app.honor.Draw(app.graphics,c,HonorDockFile(item,HonorScheme(app.model.preferences)),r)){}else if(!toolbarSvg.Draw(c,official.empty()?value:official,r,theme.Ink()))toolbarSvg.Draw(c,L"TbDeviceUnknown",r,theme.Ink());}
            else if(!bitmap(row.id,r,false))toolbarSvg.Draw(c,L"FaRegCircleUser",r,theme.Ink());x+=iconSize;}
    }
    auto badge=Str(item,L"badge");if(!badge.empty()){
        float bw=std::max(12.f,MeasureToolbarText(badge,iconSize*.625f));D2D1_RECT_F r{w-bw,0,w,12};
        p.Fill(r,theme.Accent(),iconSize);p.Text(badge,r,iconSize*.625f,theme.OnAccent(),500,DWRITE_TEXT_ALIGNMENT_CENTER);
    }else if(module==L"magic.notifications"&&Bool(item,L"hasNotifications")){
        D2D1_RECT_F dot{w-7.f,2.f,w-1.f,8.f};
        p.Fill(dot,theme.Accent(),3.f);
    }
}
inline void NativeBar::AnimateToolbarOffset(Visual const &visual,float3 offset,bool drop) {
    if(!NativeMotion(app.model)){visual.StopAnimation(L"Offset");visual.Offset(offset);return;}
    auto &compositor=app.graphics.compositor;auto animation=compositor.CreateVector3KeyFrameAnimation();
    if(dock&&!barDrag&&!drop){
        animation.InsertExpressionKeyFrame(0,L"this.StartingValue + Vector3("+std::to_wstring(dockShiftX)+L","+std::to_wstring(dockShiftY)+L",0)");
        animation.SetVector3Parameter(L"destination",offset);animation.SetVector3Parameter(L"shift",{dockShiftX,dockShiftY,0});
        for(int i=1;i<=40;i++){float p=i/40.f,k=NativeInteractionMotion::DockSpring(p);animation.InsertExpressionKeyFrame(p,L"(this.StartingValue + shift) * (1 - "+std::to_wstring(k)+L") + destination * "+std::to_wstring(k),compositor.CreateLinearEasingFunction());}
        animation.Duration(std::chrono::milliseconds(NativeInteractionMotion::DockBodyMs));visual.StartAnimation(L"Offset",animation);return;
    }
    animation.InsertExpressionKeyFrame(0,L"this.StartingValue");
    animation.InsertKeyFrame(1,offset,compositor.CreateCubicBezierEasingFunction(drop?float2{.25f,.1f}:float2{.25f,1},drop?float2{.25f,1}:float2{.5f,1}));
    // Preserve the presented position for this.StartingValue at drop time.
    animation.Duration(std::chrono::milliseconds(250));visual.StartAnimation(L"Offset",animation);
}
inline void NativeBar::ToolbarFade(Visual const &visual,bool entering) {
    auto &compositor=app.graphics.compositor;
    if(!NativeMotion(app.model)){visual.StopAnimation(L"Scale");visual.Scale({1,1,1});visual.StopAnimation(L"Opacity");visual.Opacity(entering?1.f:0.f);return;}
    if(dock&&!barDrag){
        auto scale=NativeInteractionMotion::DockSpringVector(compositor,entering?float3{0,0,1}:float3{1,1,1},entering?float3{1,1,1}:float3{.15f,.15f,1});visual.StartAnimation(L"Scale",scale);
        auto opacity=compositor.CreateScalarKeyFrameAnimation();for(int i=0;i<=40;i++){float p=i/40.f,k=std::clamp(NativeInteractionMotion::DockSpring(p),0.f,1.f);opacity.InsertKeyFrame(p,entering?k:1-k,compositor.CreateLinearEasingFunction());}opacity.Duration(std::chrono::milliseconds(NativeInteractionMotion::DockBodyMs));visual.StartAnimation(L"Opacity",opacity);return;
    }
    auto easing=compositor.CreateCubicBezierEasingFunction({.25f,.1f},{.25f,1});
    auto opacity=compositor.CreateScalarKeyFrameAnimation();opacity.InsertKeyFrame(0,entering?0.f:1.f);opacity.InsertKeyFrame(1,entering?1.f:0.f,easing);opacity.Duration(std::chrono::milliseconds(200));visual.StartAnimation(L"Opacity",opacity);
    auto scale=compositor.CreateVector3KeyFrameAnimation();float from=entering?.4f:1,to=entering?1.f:.4f;scale.InsertKeyFrame(0,{from,from,1});scale.InsertKeyFrame(1,{to,to,1},easing);scale.Duration(std::chrono::milliseconds(200));visual.StartAnimation(L"Scale",scale);
}
inline void NativeBar::SyncToolbarVisuals() {
    std::set<std::wstring> live;auto now=GetTickCount64();size_t bytes=0;for(auto const &[_,v]:toolbarVisuals)bytes+=v.bytes+v.mediaBytes;
    // Axial clipping is installed before any item becomes visible. Keep inward
    // room for magnification, but never expose icons beyond the scroll viewport.
    if(dock&&dockViewportSide!=Str(settings,L"position")){
        dockReflowInsets=nullptr;
        dockViewportClip=nullptr;
        dockViewportSide=Str(settings,L"position");
    }
    auto clip=dock?dockViewportClip:app.graphics.compositor.CreateInsetClip();if(!clip){clip=app.graphics.compositor.CreateInsetClip();dockViewportClip=clip;}
    if(dock){float halo=(iconSize*NativeInteractionMotion::MaxDockGain(DockHoverPercent())+16)*dpi/96+DockHoverLiftPixels();auto side=Str(settings,L"position");if(Vertical()){if(side==L"Left")clip.RightInset(-halo);else clip.LeftInset(-halo);}else{if(side==L"Top")clip.BottomInset(-halo);else clip.TopInset(-halo);}}
    toolbarLayer.Size({width*dpi/96,height*dpi/96});toolbarLayer.Clip(clip);
    bool first=toolbarVisuals.empty();
    Vector3KeyFrameAnimation itemResize{nullptr};
    if(dock&&dockBodyPending&&std::abs(dockItemScaleFrom-1.f)>.001f){
        itemResize=NativeInteractionMotion::DockSpringVector(app.graphics.compositor,{dockItemScaleFrom,dockItemScaleFrom,1},{1,1,1});
        itemResize.StopBehavior(AnimationStopBehavior::SetToFinalValue);
    }
    NativeDockMarkers::Frame markers;
    if (dock) {
        markers.foregroundHwnd = Num(data.GetNamedObject(L"focused", JsonObject{}), L"hwnd");
        markers.show = !Bool(settings, L"showWindowTitle");
        markers.motion = !first && !barDrag && !edge && NativeMotion(app.model);
    }
    for(int i=0;i<static_cast<int>(rows.size());++i){auto const &row=rows[i];if(row.offscreen||Bool(entries[i],L"compoundParent")||(!dock&&row.control==L"bar-separator")||row.control==L"corner")continue;
        auto id=row.id;bool ghost=row.control==L"drag-ghost";if(ghost)id=L"@drag:"+id;live.insert(id);
        auto &v=toolbarVisuals[id];bool fresh=!v.visual;
        float w=row.rect.right-row.rect.left,h=row.rect.bottom-row.rect.top;
        float extra=dock?8.f:!CompoundOwner(entries[i]).empty()?2.f:0.f;int pw=std::max(1,static_cast<int>(std::ceil((w+2*extra)*dpi/96))),ph=std::max(1,static_cast<int>(std::ceil((h+2*extra)*dpi/96)));
        float demand=dock&&NativeMotion(app.model)?DockPose(i,true).scale:1.f;
        auto raster=NativeBarRaster::Fit(pw,ph,demand,NativeBarRaster::Budget-std::min(NativeBarRaster::Budget,bytes-v.bytes));
        size_t size=raster.bytes;
        auto item=entries[i];auto source=dock?Str(item,L"key"):Str(item,L"module");if(source.empty())source=row.id;
        JsonObject ink;for(auto field:{L"label",L"pillState",L"icon",L"imageVersion",L"plugin",L"type",L"separatorVisible",L"hasPlayer",L"playing",L"lyricsText",L"musicDisplayText",L"musicTextLimit",L"musicAutoWidth",L"musicWidthConfigured",L"canPlay",L"canPause",L"canPrevious",L"canNext",L"artist",L"badge",L"trashCount",L"glyph",L"passive",L"squareIcon",L"batteries",L"acLineStatus",L"dockVolume",L"dockMuted",L"dockConnected",L"dockLanguage",L"dockKeyboard",L"dockDnd",L"dockOnline",L"dockWifi",L"batteryPercent",L"bluetoothOn",L"wifiSignal",L"hasNotifications",L"networkStateKnown",L"networkMedium",L"stageManagerEnabled",L"customIcon",L"iconExecutable",L"iconIdentity",L"extensionSession",L"extensionRevision",L"extensionGranted"})if(auto value=item.TryLookup(field))ink.Insert(field,value);
        if(IsDockPin(item))ink.Insert(L"dockPinned",JsonValue::CreateBooleanValue(PresentedDockPin(i)));
        if(dock){auto windows=item.GetNamedArray(L"windows",JsonArray{});Put(ink,L"instances",static_cast<double>(windows.Size()));if(Bool(settings,L"showWindowTitle")&&windows.Size())Put(ink,L"title",Str(windows.GetAt(0).GetObject(),L"title"));}
        std::wstring signature=HonorScheme(app.model.preferences)+std::wstring(ink.Stringify())+L":"+std::to_wstring(pw)+L":"+std::to_wstring(ph)+L":"+std::to_wstring(raster.width)+L":"+std::to_wstring(raster.height)+L":"+std::to_wstring(dpi)+L":"+std::to_wstring(ToolbarItemDark(i))+L":"+std::to_wstring(paintedTransparentToolbar)+L":"+std::to_wstring(paintedFloatingIslands)+L":"+std::to_wstring(Preview70Theme::revision)+L":"+std::to_wstring(dock&&i==focus&&!barDrag)+L":"+std::to_wstring(!dock&&downId==row.id)+L":"+std::to_wstring(!dock&&i==focus?mediaHover:-1)+L":"+std::to_wstring(!dock&&downId==row.id?mediaDown:-1)+L":"+std::wstring(ToolbarContent(item).Stringify());
        if(Str(item,L"nativeModule")==L"magic.user")signature+=L":"+std::to_wstring(app.userAvatarVersion);
        // Official Dock clock is a static asset; its tooltip still follows the minute event.
        if(auto badge=shell.icons.find(Str(item,L"key")+L":badge");badge!=shell.icons.end())signature+=std::to_wstring(reinterpret_cast<UINT_PTR>(badge->second.bitmap.get()));

        if(auto icon=shell.icons.find(dock?Str(item,L"key"):row.id);icon!=shell.icons.end())signature+=std::to_wstring(reinterpret_cast<UINT_PTR>(icon->second.bitmap.get()));
        float3 target{(row.rect.left-extra)*dpi/96,(row.rect.top-extra)*dpi/96,0};
        // Snap resting raster surfaces, retaining continuous drag/animation
        // coordinates. Fractional final placement blurs text and icon pixels.
        if(!ghost){target.x=std::round(target.x);target.y=std::round(target.y);}
        if(fresh){
            auto c=app.graphics.compositor;
            v.group=c.CreateContainerVisual();v.visual=c.CreateSpriteVisual();v.hoverLayer=c.CreateContainerVisual();
            if(dock){
                v.pressLayer=c.CreateContainerVisual();
                v.pressLayer.Children().InsertAtBottom(v.visual);
                v.hoverLayer.Children().InsertAtBottom(v.pressLayer);
            }else v.hoverLayer.Children().InsertAtBottom(v.visual);
            v.group.Children().InsertAtBottom(v.hoverLayer);
            toolbarLayer.Children().InsertAtTop(v.group);v.group.Offset(target);
        }
        if(dock&&ghost&&(fresh||v.retireAt)&&NativeMotion(app.model)){
            // Carry the presented pose into the pointer-following row before
            // the original slot and the grab run the shared return spring.
            auto source=toolbarVisuals.find(row.id);
            if(source!=toolbarVisuals.end()&&source->second.hoverLayer){
                auto const &previous=source->second;
                v.waveGain=previous.hoverGain.target;v.waveGainVelocity=previous.waveGainVelocity;
                auto offset=previous.hoverOffset.At(now)*(96/dpi/std::max(1.f,iconSize));
                v.waveLift=Vertical()?offset.x:offset.y;v.waveLiftVelocity=previous.waveLiftVelocity;
                v.reorderShift=Vertical()?offset.y:offset.x;
                v.reorderShiftVelocity=0;
            }
            if(row.id==downId&&dockReorderPress>0){
                v.pressOffset=dockReorderPress;
                v.pressLayer.Offset({0,dockReorderPress,0});
            }
        }
        if(v.retireAt){v.group.StopAnimation(L"Scale");v.group.Scale({1,1,1});v.group.StopAnimation(L"Opacity");v.group.Opacity(1);}
        v.retireAt=0;v.visual.Size({static_cast<float>(pw),static_cast<float>(ph)});v.group.Size({static_cast<float>(pw),static_cast<float>(ph)});v.group.CenterPoint({pw/2.f,ph/2.f,0});
        if(signature!=v.rasterKey) {
            if(!v.surface||v.surface.Size().Width!=raster.width||v.surface.Size().Height!=raster.height){if(bytes-v.bytes+size>NativeBarRaster::Budget){toolbarLayer.Children().Remove(v.group);bytes-=v.bytes+v.mediaBytes;toolbarVisuals.erase(id);continue;}
                bytes=bytes-v.bytes+size;v.bytes=size;v.surface=app.graphics.composition.CreateDrawingSurface({static_cast<float>(raster.width),static_cast<float>(raster.height)},Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,Windows::Graphics::DirectX::DirectXAlphaMode::Premultiplied);auto brush=app.graphics.compositor.CreateSurfaceBrush(v.surface);brush.Stretch(CompositionStretch::Fill);v.visual.Brush(brush);}
            auto interop=v.surface.as<abiComposition::ICompositionDrawingSurfaceInterop>();com_ptr<ID2D1DeviceContext> c;POINT offset{};
            check_hresult(interop->BeginDraw(nullptr,__uuidof(ID2D1DeviceContext),c.put_void(),&offset));
            float rasterDpiX=dpi*raster.width/pw,rasterDpiY=dpi*raster.height/ph;
            try {c->SetDpi(rasterDpiX,rasterDpiY);c->SetTransform(D2D1::Matrix3x2F::Translation(offset.x*96/rasterDpiX+extra,offset.y*96/rasterDpiY+extra));c->Clear(D2D1::ColorF(0,0));if(dock)PaintDockItem(c.get(),i,Str(item,L"type")==L"Media");else PaintToolbarItem(c.get(),i);check_hresult(interop->EndDraw());}
            catch(...){interop->EndDraw();throw;}v.rasterKey=std::move(signature);++itemRedraws;
        }
        size_t priorMediaBytes=v.mediaBytes;SyncMediaTitle(v,i,extra);bytes=bytes-priorMediaBytes+v.mediaBytes;
        SyncMediaSize(v,i,extra,fresh);
        if(ghost){v.group.StopAnimation(L"Offset");v.group.Offset(target);toolbarLayer.Children().Remove(v.group);toolbarLayer.Children().InsertAtTop(v.group);}
        else if(!fresh){
            if(itemResize)v.group.StartAnimation(L"Scale",itemResize);
            if(itemResize||row.rect.left!=v.rect.left||row.rect.top!=v.rect.top||dockShiftX!=0||dockShiftY!=0)
                AnimateToolbarOffset(v.group,target);
        }
        if(fresh&&!first&&!ghost&&!(dock&&dockReorderHoverBlocked))ToolbarFade(v.group,true);
        float modelOpacity=!ghost&&barDrag&&source==dragId?(dock?.3f:.2f):!ghost&&source==dropId?0.f:1.f;if(modelOpacity!=v.modelOpacity){v.group.StopAnimation(L"Opacity");v.group.Opacity(modelOpacity);v.modelOpacity=modelOpacity;}
        if(dock)SyncDockState(v,i,extra,target,ghost,markers);else if(Str(item,L"type")==L"Extension"){v.group.IsVisible(Bool(item,L"extensionGranted"));SyncExtensionMotion(v,item);if(v.surface)extensionPreparedSessions[row.id]=Str(item,L"extensionSession");}
        v.rect=row.rect;
    }
    for(auto it=toolbarVisuals.begin();it!=toolbarVisuals.end();) {
        auto &v=it->second;if(live.contains(it->first)){++it;continue;}
        if(!v.retireAt){bool ghost=it->first.starts_with(L"@drag:");
            if(ghost&&dropRows.contains(it->first.substr(6))){auto target=std::find_if(rows.begin(),rows.end(),[&](auto const &r){return r.id==it->first.substr(6);});
                if(target!=rows.end()){auto index=static_cast<size_t>(target-rows.begin());float extra=dock?8.f:CompoundOwner(entries[index]).empty()?0.f:2.f;AnimateToolbarOffset(v.group,{std::round((target->rect.left-extra)*dpi/96),std::round((target->rect.top-extra)*dpi/96),0},true);}
                v.retireAt=now+250;
            }else{if(dock&&(dockShiftX!=0||dockShiftY!=0))AnimateToolbarOffset(v.group,{(v.rect.left-8)*dpi/96+dockShiftX,(v.rect.top-8)*dpi/96+dockShiftY,0});ToolbarFade(v.group,false);v.retireAt=now+(dock&&!barDrag?NativeInteractionMotion::DockBodyMs:200);}
            SetTimer(hwnd,97,260,nullptr);
        }
        if(!NativeMotion(app.model)||now>=v.retireAt){toolbarLayer.Children().Remove(v.group);it=toolbarVisuals.erase(it);}else ++it;
    }
    if (dock) SyncDockForeground(markers);
    dockShiftX=dockShiftY=0;
    if(dock)SyncDockHover();else ReportExtensions();
    ULONGLONG next=dropUntil?dropUntil:MAXULONGLONG;for(auto const &[_,v]:toolbarVisuals)if(v.retireAt)next=std::min(next,v.retireAt);
    if(next!=MAXULONGLONG)SetTimer(hwnd,97,static_cast<UINT>(std::clamp<ULONGLONG>(next>now?next-now:1,1,1000)),nullptr);else KillTimer(hwnd,97);

}

inline bool NativeBar::ToolbarItemDark(int index)const{
    if(dock||index<0||index>=static_cast<int>(rows.size()))return dark;
    auto it=toolbarInk.find(rows[index].id);
    return NativeContrastPolicy::ToolbarLight(Bool(app.model.preferences,L"toolbarAdaptiveText",true),
        TransparentToolbar(),dark,it==toolbarInk.end()?std::optional<bool>{}:it->second);
}
inline bool NativeBar::ToolbarSamplingVisible()const{
    return hwnd&&visible&&!edge&&!toolbarOccluded&&!gridSuppressed&&!sessionLocked&&
        IsWindowVisible(hwnd)&&!NativeLowPower(app.model);
}

inline std::optional<RECT> NativeBar::ToolbarColorStrip(HWND &sampleWindow)const{
    sampleWindow=nullptr;
    RECT current{};
    if(!GetWindowRect(hwnd,&current))return {};
    MONITORINFO monitorInfo{sizeof(monitorInfo)};
    auto display=MonitorFromRect(&current,MONITOR_DEFAULTTONULL);
    if(!GetMonitorInfoW(display,&monitorInfo))return {};
    bool above=Str(settings,L"position")==L"Bottom";
    auto adjacent=NativeToolbarBackground::Strip(current,monitorInfo.rcMonitor,above,true);
    if(adjacent){
        // A maximized app can have a small inset between its visible DWM
        // frame and the reserved Bar edge. Sample just inside that frame.
        const LONG tolerance=std::max(2L,std::lround(2*dpi/96));
        const LONG lastRow=monitorInfo.rcMonitor.bottom-1;
        POINT middle{
            adjacent->left+(adjacent->right-adjacent->left)/2,
            above?std::max(monitorInfo.rcMonitor.top,adjacent->bottom-1-tolerance)
                 :std::min(lastRow,adjacent->top+tolerance)
        };
        for(auto candidate:{GetAncestor(GetForegroundWindow(),GA_ROOT),GetAncestor(WindowFromPoint(middle),GA_ROOT)}){
            if(!candidate||candidate==hwnd||candidate==GetShellWindow()||candidate==GetDesktopWindow()||
               MonitorFromWindow(candidate,MONITOR_DEFAULTTONULL)!=display)continue;
            RECT visible{};
            if(!NativeWindowMotion::VisualRect(candidate,visible))continue;
            auto const &work=monitorInfo.rcWork;
            // An overlay Bar does not reserve work area. Use its edge for the adjacent content boundary.
            const LONG contentTop=above?work.top:std::max(work.top,current.bottom);
            const LONG contentBottom=above?std::min(work.bottom,current.top):work.bottom;
            bool fillsContentArea=visible.left<=work.left+tolerance&&visible.right>=work.right-tolerance&&
                visible.top<=contentTop+tolerance&&visible.bottom>=contentBottom-tolerance;
            if(!IsZoomed(candidate)&&!fillsContentArea)continue;
            wchar_t name[48]{};
            GetClassNameW(candidate,name,static_cast<int>(std::size(name)));
            if(!wcscmp(name,L"Progman")||!wcscmp(name,L"WorkerW")||!wcscmp(name,L"MagicCompositionTrialWindow")||
               !wcscmp(name,NativeWindowMotion::ShellBarClass))continue;
            auto strip=NativeToolbarBackground::WindowStrip(*adjacent,monitorInfo.rcMonitor,visible,above,tolerance);
            if(!strip)continue;
            auto coverage=NativeToolbarContrastWork::CheckCoverage(candidate,*strip,static_cast<DWORD>(Num(data,L"hostPid")));
            // Keep the last valid tint through the transient surface. The
            // existing sample timer resumes when the host hides its window.
            if(coverage==NativeToolbarContrastWork::Coverage::HostEffect)return {};
            if(coverage==NativeToolbarContrastWork::Coverage::Clear){
                sampleWindow=candidate;
                return strip;
            }
        }
    }
    return NativeToolbarBackground::Strip(current,monitorInfo.rcMonitor,above);
}

inline bool NativeBar::ToolbarColorStripBlocked(RECT const &strip)const{
    auto overlap=[&](NativePopup const *popup){
        if(!popup||!popup->visible||!popup->hwnd)return false;
        RECT bounds=popup->ContentScreenRect(),intersection{};
        return IntersectRect(&intersection,&bounds,&strip)!=FALSE;
    };
    if(overlap(app.popup.get())||overlap(shell.toast.get()))return true;
    if(app.menus)for(auto const &level:app.menus->levels)if(overlap(level.popup.get()))return true;
    return false;
}

inline void NativeBar::ResetToolbarColor(){
    toolbarTint.Clear(toolbarRoot);
    toolbarColorCapture={};
    toolbarColorCadence={};
    nextToolbarColor=0;
}

inline void NativeBar::StopToolbarSampling(){
    NativeToolbarContrastWork::Cancel(contrastWork);
    if(hwnd&&toolbarSampleTimer)KillTimer(hwnd,NativeToolbarContrast::Timer);
    toolbarSampleTimer=nextToolbarInk=0;
    toolbarContrast.available=false;
    // A Snap drag lowers this bar, then releases its surfaces. Reuse the last
    // per-item foreground on the first frame back, never the sampled pixels.
    const bool resumeInk=toolbarOccluded&&occlusionLower&&!dock&&!sessionLocked&&!gridSuppressed&&
        Bool(app.model.preferences,L"toolbarAdaptiveText",true)&&!NativeLowPower(app.model);
    if(!resumeInk)toolbarInk.clear();
    ResetToolbarColor();
}

inline void NativeBar::ArmToolbarSampling(){
    ULONGLONG due=nextToolbarInk;
    if(nextToolbarColor&&(!due||nextToolbarColor<due))due=nextToolbarColor;
    if(!hwnd||contrastWork||!due){
        if(hwnd&&toolbarSampleTimer)KillTimer(hwnd,NativeToolbarContrast::Timer);
        toolbarSampleTimer=0;
        return;
    }
    if(toolbarSampleTimer==due)return;
    auto now=GetTickCount64();
    auto delay=static_cast<UINT>(std::max<ULONGLONG>(1,due>now?due-now:0));
    toolbarSampleTimer=SetTimer(hwnd,NativeToolbarContrast::Timer,delay,nullptr)?due:0;
}

inline void NativeBar::ScheduleToolbarContrast(){
    if(!hwnd)return;
    if(!ToolbarSamplingVisible()){StopToolbarSampling();return;}
    const bool transparent=TransparentToolbar();
    const bool glass=app.graphics.translucency!=NativeTranslucency::Low&&NativeGlassAvailable();
    const bool ink=dock?glass&&!Bool(settings,L"showWindowTitle")&&std::any_of(entries.begin(),entries.end(),[](auto const &item){return item.GetNamedArray(L"windows",JsonArray{}).Size()>0;}):NativeContrastPolicy::SampleToolbar(Bool(app.model.preferences,L"toolbarAdaptiveText",true),transparent,glass);
    const bool tint=!dock&&!FloatingIslands()&&app.model.desktopRuntime&&!app.model.synthetic&&!transparent&&glass&&
        Bool(app.model.preferences,L"toolbarAdaptiveBackground",true);
    if(contrastWork&&((contrastWork->readInk&&!ink)||(contrastWork->strip&&!tint)))
        NativeToolbarContrastWork::Cancel(contrastWork);
    const auto now=GetTickCount64();
    if(ink){if(!nextToolbarInk)nextToolbarInk=now+(tint?NativeToolbarBackground::FastMs:120);}
    else{nextToolbarInk=0;toolbarContrast.available=false;toolbarInk.clear();}
    if(tint){
        if(!nextToolbarColor)nextToolbarColor=now+NativeToolbarBackground::FastMs;
        if(toolbarTint.sprite)toolbarTint.Resize(static_cast<float>(full.right-full.left),static_cast<float>(full.bottom-full.top),CornerRadius()*dpi/96);
    }else if(nextToolbarColor||toolbarTint.sprite)ResetToolbarColor();
    ArmToolbarSampling();
}

inline void NativeBar::SampleToolbarContrast(){
    KillTimer(hwnd,NativeToolbarContrast::Timer);
    toolbarSampleTimer=0;
    if(!ToolbarSamplingVisible()){StopToolbarSampling();return;}
    if(contrastWork)return;

    auto now=GetTickCount64();
    const bool colorDue=nextToolbarColor&&nextToolbarColor<=now;
    const bool inkDue=nextToolbarInk&&nextToolbarInk<=now+(colorDue?20:0);
    const bool busy=hidingToolbar||BarInteractionHeld()||(dock&&(dockHoverWeight>0||dockEnterAt||dockResizeAt||dockBodyPending));
    std::optional<RECT> strip;
    HWND sampleWindow=nullptr;
    if(colorDue){
        nextToolbarColor=now+NativeToolbarBackground::QuietMs;
        if(!busy){strip=ToolbarColorStrip(sampleWindow);if(strip&&ToolbarColorStripBlocked(*strip))strip.reset();}
    }
    if(inkDue)nextToolbarInk=now+NativeToolbarContrast::Interval;
    if((inkDue&&!busy)||strip)
        contrastWork=NativeToolbarContrastWork::Queue(hwnd,dpi,inkDue&&!busy,strip,toolbarColorCapture,sampleWindow,dock,Vertical());
    ArmToolbarSampling();
}

inline void NativeBar::FinishToolbarContrast(WPARAM identity){
    if(!contrastWork||reinterpret_cast<WPARAM>(contrastWork.get())!=identity||
       !contrastWork->ready.load(std::memory_order_acquire))return;
    auto completed=std::exchange(contrastWork,{});
    if(!ToolbarSamplingVisible()){StopToolbarSampling();return;}
    RECT current{};
    const bool applicable=!completed->cancelled&&!hidingToolbar&&!BarInteractionHeld()&&
        GetWindowRect(hwnd,&current)&&EqualRect(&current,&completed->bounds)&&dpi==completed->dpi&&completed->dock==dock&&(!dock||completed->vertical==Vertical()&&dockHoverWeight==0&&!dockEnterAt&&!dockResizeAt&&!dockBodyPending);
    HWND sampleWindow=nullptr;
    auto strip=applicable&&nextToolbarColor&&completed->background.available?ToolbarColorStrip(sampleWindow):std::nullopt;
    if(strip&&completed->strip&&sampleWindow==completed->sampleWindow&&EqualRect(&*strip,&*completed->strip)&&
       !ToolbarColorStripBlocked(*strip)){
        toolbarColorCapture=completed->background;
        nextToolbarColor=completed->requestedAt+toolbarColorCadence.Observe(toolbarColorCapture.colors);
        try{
            toolbarTint.Apply(app.graphics.compositor,toolbarRoot,visual,toolbarColorCapture.colors,
                static_cast<float>(current.right-current.left),static_cast<float>(current.bottom-current.top),
                CornerRadius()*dpi/96,NativeMotion(app.model),sampleWindow!=nullptr);
        }catch(hresult_error const &){
            ResetToolbarColor();
            // The rendering surface can be rebuilt during a display change.
            // Retry on the existing timer after a quiet interval.
            nextToolbarColor=GetTickCount64()+NativeToolbarBackground::RetryMs;
        }
    }
    bool changed=false;
    if(dock&&applicable&&nextToolbarInk&&completed->dockResult.available){
        POINT origin{};ClientToScreen(hwnd,&origin);std::set<std::wstring> live;
        for(auto const &row:rows){live.insert(row.id);auto found=toolbarVisuals.find(row.id);if(row.offscreen||found==toolbarVisuals.end()||!found->second.runningDot.visual)continue;
            auto const &v=found->second;auto point=NativeDockContrast::MarkerPoint(v.group.Offset(),v.runningDot.visual.Offset(),v.runningDot.hoverLayer?v.runningDot.hoverLayer.Offset():float3{},barHost?barHost.Offset():float3{});
            POINT sample{origin.x+static_cast<LONG>(point.x),origin.y+static_cast<LONG>(point.y)};
            if(GetAncestor(WindowFromPoint(sample),GA_ROOT)!=hwnd)continue;
            auto it=toolbarInk.find(row.id);std::optional<bool> previous;if(it!=toolbarInk.end())previous=it->second;
            bool next=NativeToolbarContrast::Light(completed->dockResult.At({point.x,point.y},{static_cast<float>(current.right-current.left),static_cast<float>(current.bottom-current.top)},Vertical(),dpi),previous);
            if(!previous||*previous!=next){toolbarInk[row.id]=next;changed=true;}
        }
        std::erase_if(toolbarInk,[&](auto const &entry){return !live.contains(entry.first);});
    }
    if(applicable&&nextToolbarInk&&completed->result.available){
        toolbarContrast=completed->result;
        POINT origin{};ClientToScreen(hwnd,&origin);std::set<std::wstring> live;
        for(int i=0;i<static_cast<int>(rows.size());++i){auto const &row=rows[i];live.insert(row.id);if(row.offscreen)continue;
            // A popup/other window covering the bar must not select its ink.
            POINT sample{origin.x+static_cast<LONG>((row.rect.left+row.rect.right)*dpi/192),origin.y+static_cast<LONG>(height*dpi/192)};
            if(GetAncestor(WindowFromPoint(sample),GA_ROOT)!=hwnd)continue;
            auto it=toolbarInk.find(row.id);std::optional<bool> previous;if(it!=toolbarInk.end())previous=it->second;
            bool next=NativeToolbarContrast::Light(toolbarContrast.At(row.rect,width),previous);
            if(!previous||*previous!=next){toolbarInk[row.id]=next;changed=true;}
        }
        std::erase_if(toolbarInk,[&](auto const &entry){return !live.contains(entry.first);});
    }
    ArmToolbarSampling();
    if(changed){SyncToolbarVisuals();}
}
