#pragma once
inline int CheckPanelEdges(std::wstring const &output){
    std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.synthetic=true;app.model.saverKnown=true;app.model.saverActive=false;
    int checks=0,images=0;size_t peakShadow=0;
    auto expect=[&](bool ok,char const *why){++checks;if(!ok){std::ofstream(std::filesystem::path(output)/L"failure.txt")<<checks<<" "<<why;throw std::runtime_error(why);}};
    struct Pixels{UINT width=0,height=0;std::vector<BYTE> data;BYTE At(int x,int y,int channel=3)const{return data[(static_cast<size_t>(y)*width+x)*4+channel];}};
    auto read=[&](std::wstring const &file){Pixels out;com_ptr<IWICBitmapDecoder> decoder;check_hresult(app.graphics.wic->CreateDecoderFromFilename(file.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnLoad,decoder.put()));com_ptr<IWICBitmapFrameDecode> frame;check_hresult(decoder->GetFrame(0,frame.put()));check_hresult(frame->GetSize(&out.width,&out.height));com_ptr<IWICFormatConverter> convert;check_hresult(app.graphics.wic->CreateFormatConverter(convert.put()));check_hresult(convert->Initialize(frame.get(),GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom));out.data.resize(static_cast<size_t>(out.width)*out.height*4);check_hresult(convert->CopyPixels(nullptr,out.width*4,static_cast<UINT>(out.data.size()),out.data.data()));return out;};
    auto notice=[&](NativePopup &p,bool dark){p.kind=L"@magic/notifications";p.dark=dark;p.generic=true;p.materialPreview=true;p.width=340;p.height=900;
        p.packet=JsonObject::Parse(LR"({"data":{"rows":[{"id":"focus","label":"免打扰 · 开","active":true},{"id":"clear","label":"清除全部"},{"id":"notification:owned-chat","label":"应用消息","detail":"设计讨论 · 5 条消息\n这是一条合成通知，用于查看深色描边和外部阴影。"},{"id":"dismiss:owned-chat","label":"清除此通知"},{"id":"notification:owned-capture","label":"截图工具","detail":"屏幕截图已复制到剪贴板\n这是一条合成通知，没有读取或修改系统剪贴板。"},{"id":"dismiss:owned-capture","label":"清除此通知"},{"id":"notification-settings","label":"通知设置"}]}})");
        p.BuildRows();p.height=p.FunctionalHeight({0,0,2000,2000},p.dpi/96);p.BuildRows();
    };
    for(bool dark:{false,true})for(float dpi:{96.f,120.f,144.f,192.f,288.f}){
        float scale=dpi/96;auto suffix=std::wstring(dark?L"dark-":L"light-")+std::to_wstring(static_cast<int>(dpi));
        auto color=NativeContour::Band(NativeContour::Kind::Surface,dark),inner=NativeContour::Band(NativeContour::Kind::Inner,dark);
        expect(dark?color.r<.1f&&inner.r<.1f:color.r>.99f&&inner.r>.99f,"Surface and inner outlines do not follow theme");
        auto selection=NativeContour::Band(NativeContour::Kind::Selection,dark);expect(selection.r>.99f,"Desktop selection lost its accepted white edge");
        NativePopup p(app);p.dpi=dpi;notice(p,dark);
        AppearancePng(app.graphics,output+L"/notifications-"+suffix+L".png",p.width,p.height,dpi,[&](auto dc){dc->Clear(D2D1::ColorF(0x70b5eb));p.PaintPreview70(dc);});++images;
        auto noticePixels=read(output+L"/notifications-"+suffix+L".png");
        // Grain intentionally differs at adjacent positions. Compare each
        // blank probe to the exact same pixel of its own material underlay.
        auto underlayPath=output+L"/notifications-material-"+suffix+L".png";
        AppearancePng(app.graphics,underlayPath,p.width,p.height,dpi,[&](auto dc){dc->Clear(D2D1::ColorF(0x70b5eb));p.PaintPanelSurface(dc);});++images;auto underlay=read(underlayPath);
        for(auto const &group:p.functionalFrames){int y=static_cast<int>((group.rect.top+34)*scale),outside=static_cast<int>((group.rect.left-2)*scale),inside=static_cast<int>((group.rect.left+1)*scale);
            for(int channel=0;channel<4;++channel)for(int x:{outside,inside})expect(noticePixels.At(x,y,channel)==underlay.At(x,y,channel),"Notification body regained a nested rounded frame or fill");
        }
        if(p.functionalFrames.size()>1){int x=static_cast<int>((p.width/2)*scale),y=static_cast<int>((p.functionalFrames[1].rect.top-7)*scale);bool line=false;
            for(int dy=-1;dy<=1;++dy)for(int channel=0;channel<3;++channel)line|=noticePixels.At(x,y+dy,channel)!=noticePixels.At(x,y-static_cast<int>(3*scale),channel);
            expect(line,"Notification groups lost their horizontal separator");
        }
        auto clear=std::find_if(p.rows.begin(),p.rows.end(),[](auto const &r){return r.id==L"clear";});expect(clear!=p.rows.end()&&clear->label==L"清除全部"&&clear->rect.right-clear->rect.left==30,"Compact clear action lost its name or target");
        auto const &first=p.functionalFrames.front().rect;expect(std::abs((first.left-10)-(p.width-10-first.right))<.001f&&first.left==24,"Notification side insets differ");
        expect(std::abs(NativePanelIcons::Bounds(clear->rect).right-first.right)<.001f,"Clear glyph is inset from the shared trailing edge");
        for(auto const &r:p.rows)if(r.id.starts_with(L"dismiss:"))expect(std::abs(NativePanelIcons::Bounds(r.rect).right-first.right)<.001f,"Dismiss glyph does not align with clear");
        expect(NativeLucideAssets::Svg.contains(NativePanelIcons::CompactAction(L"clear")),"Clear action does not use the embedded icon pack");
        D2D1_RECT_F r{20,20,200,120};float radius=14;
        auto file=output+L"/shadow-"+suffix+L".png";AppearancePng(app.graphics,file,220,140,dpi,[&](auto dc){NativePaint paint(dc,app.graphics,dark);paint.PanelShadow(r,radius);});++images;auto shadow=read(file);
        int middle=static_cast<int>(70*scale),last=0;
        for(int x=static_cast<int>(11*scale);x<static_cast<int>(19*scale);++x){int a=shadow.At(x,middle);expect(a+1>=last,"Exterior falloff contains a second ring or an opacity jump");last=a;}
        expect(last>0&&last<64,"Panel shadow is absent or too opaque");
        for(int y=static_cast<int>(36*scale);y<static_cast<int>(104*scale);y+=std::max(1,static_cast<int>(7*scale)))for(int x=static_cast<int>(22*scale);x<static_cast<int>(198*scale);x+=std::max(1,static_cast<int>(9*scale)))expect(shadow.At(x,y)==0,"Shadow darkens the translucent panel interior");
        // Compare the full material with and without shadow. Its interior alpha
        // and RGB must remain exactly unchanged, including on a blue backdrop.
        auto body=[&](bool shade){auto name=output+L"/material-"+suffix+(shade?L"-shadow.png":L"-plain.png");AppearancePng(app.graphics,name,220,140,dpi,[&](auto dc){dc->Clear(D2D1::ColorF(0x70b5eb));NativePaint paint(dc,app.graphics,dark);if(shade)paint.PanelShadow(r,radius);paint.Material(r,NativeMaterial::Panel,true,radius);});++images;return read(name);};
        auto plain=body(false),shaded=body(true);for(int channel=0;channel<4;++channel)expect(plain.At(static_cast<int>(100*scale),middle,channel)==shaded.At(static_cast<int>(100*scale),middle,channel),"Panel opacity/color changed with exterior shadow");
        auto card=[&](bool legacy){auto name=output+L"/card-shadow-"+suffix+(legacy?L"-before.png":L"-after.png");AppearancePng(app.graphics,name,260,190,dpi,[&](auto dc){dc->SetTransform(D2D1::Matrix3x2F::Translation(30,30));NativePaint paint(dc,app.graphics,dark);
            if(legacy){for(int i=22;i>0;--i){float spread=i*.65f;paint.Fill({-spread,6-spread,200+spread,100+6+spread},D2D1::ColorF(0,dark?.012f:.0045f),24+spread);}}
            else NativeSurfaceShadow::Card(paint,200,100,24,false);
        });++images;return read(name);};
        auto before=card(true),after=card(false);int nearY=static_cast<int>(134*scale),cx=static_cast<int>(130*scale);
        expect(after.At(cx,nearY)<before.At(cx,nearY),"Card inner shadow did not become lighter");
        int oldTail=0,newTail=0;for(int y=static_cast<int>(130*scale);y<static_cast<int>(158*scale);++y){if(before.At(cx,y)>1)oldTail=y;if(after.At(cx,y)>1)newTail=y;}
        expect(newTail>oldTail,"Card shadow falloff did not extend beyond the previous tail");
        auto root=app.graphics.compositor.CreateContainerVisual();NativeMorphFrame frame;frame.Create(app.graphics,root,{360*scale,500*scale},{220*scale,160*scale},14*scale,D2D1::ColorF(dark?0x242629:0xffffff,.7f),dark,nullptr,scale);
        expect(frame.shadow.Create(app.graphics,frame.root,frame.clip.Size(),14,scale,dark,8*1024*1024),"Retained popup shadow could not be created");peakShadow=std::max(peakShadow,frame.shadow.bytes);
        expect(frame.shadow.visual.Brush().as<CompositionNineGridBrush>().IsCenterHollow()&&frame.shadow.visual.Scale().x==1&&frame.rim.Shapes().Size()==3,"Resize shadow fills glass or duplicates the outline");
        expect(frame.shadow.visual.Size()==frame.shadow.Bounds(frame.clip.Size()),"Resize shadow has no matching bounds on its first frame");
        auto edge=frame.edge.Color();expect(dark?edge.R<32:edge.R==255,"Animated frame uses a different outline theme");
        frame.Animate(app.graphics.compositor,{340*scale,280*scale},14*scale,D2D1::ColorF(0xffffff,.6f),220);
        expect(bool(frame.clip.TryGetAnimationController(L"Size"))&&bool(frame.shadow.visual.TryGetAnimationController(L"Size")),"Panel and shadow do not both animate their bounds");frame.Release();expect(!frame.shadow.visual&&frame.shadow.bytes==0&&root.Children().Count()==0,"Resize shadow resources survived release");
        NativePanelShadowVisual denied;expect(!denied.Create(app.graphics,root,{100,100},14,scale,dark,0)&&root.Children().Count()==0,"Shadow exceeded the transition's remaining surface budget");
        auto shadowBytes=NativePopupResize::ShadowBytes(p),budget=NativePopupResize::RasterBudget;
        constexpr size_t firstImage=2*1024*1024,secondImage=3*1024*1024;
        expect(shadowBytes>0&&!NativePopupResize::Fits(p,firstImage,secondImage,secondImage),"Resize can still spend the shadow reserve on foreground textures");
        expect(NativePopupResize::Fits(p,firstImage-shadowBytes,secondImage,secondImage),"Resize with exactly enough shadow headroom was rejected");
        expect(app.graphics.panelShadowMaskBytes<=NativePanelShadow::CacheLimit&&app.graphics.panelShadowMasks.size()<=NativePanelShadow::CacheEntries,"Shadow mask cache is unbounded");
    }
    // A compositor-only size change reuses the mask. A panel repaint also uses
    // the same immutable source for different widths and heights.
    {com_ptr<ID2D1DeviceContext> dc;check_hresult(app.graphics.d2d->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,dc.put()));NativePanelShadow::Atlas atlas{14,2};auto first=NativePanelShadow::Mask(app.graphics,dc.get(),atlas,false);auto count=app.graphics.panelShadowMasks.size();expect(first==NativePanelShadow::Mask(app.graphics,dc.get(),atlas,false)&&count==app.graphics.panelShadowMasks.size(),"Identical panels reallocate their shadow masks");
        for(int i=0;i<24;++i){NativePanelShadow::Atlas varied{8+i*1.25f,1+(i%5)*.5f};expect(NativePanelShadow::Mask(app.graphics,dc.get(),varied,i%2)!=nullptr&&app.graphics.panelShadowMasks.size()<=NativePanelShadow::CacheEntries&&app.graphics.panelShadowMaskBytes<=NativePanelShadow::CacheLimit,"Mixed-DPI/radius cache did not evict its oldest masks");}
        NativePanelShadow::Atlas bounded{64,8};expect(bounded.scale<8&&bounded.side<=512&&NativePanelShadow::Mask(app.graphics,dc.get(),bounded,false),"Extreme-DPI soft shadow did not preserve the bounded density fallback");
        auto bytes=app.graphics.panelShadowMaskBytes;NativePanelShadow::Atlas denied{64,8};denied.side=513;
        expect(!NativePanelShadow::Mask(app.graphics,dc.get(),denied,false)&&app.graphics.panelShadowMaskBytes==bytes,"Oversized shadow mask bypassed its hard limit");
    }
    for(bool dark:{false,true}){
        AppearancePng(app.graphics,output+(dark?L"/card-shadow-comparison-dark.png":L"/card-shadow-comparison-light.png"),680,280,192,[&](auto dc){dc->Clear(D2D1::ColorF(dark?0x3b4b5c:0xdce8f2));
            for(int k=0;k<2;++k){float x=40+k*340.f;dc->SetTransform(D2D1::Matrix3x2F::Translation(x,45));NativePaint p(dc,app.graphics,dark);
                if(k==0){for(int i=22;i>0;--i){float spread=i*.65f;p.Fill({-spread,6-spread,280+spread,160+6+spread},D2D1::ColorF(0,dark?.012f:.0045f),24+spread);}}
                else NativeSurfaceShadow::Card(p,280,160,24,false);
                p.Fill({0,0,280,160},NativeCardSurface::Background(dark),24);NativeContour::Draw(dc,{0,0,280,160},24,NativeContour::Kind::Surface,.5f,dark);
                p.Text(k==0?L"原有阴影":L"柔化后的阴影",{20,54,260,96},19,p.theme.Ink(),500,DWRITE_TEXT_ALIGNMENT_CENTER);
                p.Text(k==0?L"靠近边框更深":L"内圈更浅 · 向外延伸",{0,180,280,210},13,p.theme.Ink(),400,DWRITE_TEXT_ALIGNMENT_CENTER);
            }
        });++images;
    }
    app.graphics.Trim();expect(app.graphics.panelShadowMasks.empty()&&app.graphics.panelShadowMaskBytes==0,"GPU trim retained shadow masks");
    app.model.saverActive=true;NativePopup saver(app);saver.dpi=192;notice(saver,true);
    AppearancePng(app.graphics,output+L"/notifications-dark-saver.png",saver.width,saver.height,192,[&](auto dc){dc->Clear(D2D1::ColorF(0x70b5eb));saver.PaintPreview70(dc);});++images;
    expect(app.graphics.panelShadowMasks.empty(),"Energy Saver still creates panel shadow resources");
    std::ofstream(std::filesystem::path(output)/L"checks.json")<<"{\"allPass\":true,\"checks\":"<<checks<<",\"images\":"<<images<<",\"peakRetainedShadowBytes\":"<<peakShadow<<",\"maskCacheLimit\":"<<NativePanelShadow::CacheLimit<<",\"formalDesktopLoaded\":false,\"visibleWindowsCreated\":false,\"realNotificationsRead\":false,\"clipboardChanged\":false}";
    return 0;
}
