#pragma once
// Finite in-place editor scene. One bounded panel raster; desktop pixels are reused.
inline void NativeBar::SetGridSuppressed(bool value){
    if(gridSuppressed==value)return;
    gridSuppressed=value;
    if(value){
        gridWasEdge=edge;edge=true;
        if(!hwnd)return;
        shell.HidePreview(this);
        if(menuOpen){Menus(app).Close(false);menuOpen=false;}
        for(auto timer:{91,92,93,96,99,105})KillTimer(hwnd,timer);
        showPending=hidePending=false;
        HideBarTooltip();
        // Keep a registered AppBar in the Shell's work-area layout. Its
        // composition and hit testing are still hidden during the preview.
        if(reserved&&barHost)barHost.IsVisible(false);else ShowWindow(hwnd,SW_HIDE);
        Release();ReportExtensions();SyncTopEdgeWindows();
        return;
    }
    if(!hwnd||app.stopping)return;
    if(barHost)barHost.IsVisible(true);
    if(ToolbarAutoHide()){shell.ScheduleGeometry();return;}
    if(!visible||toolbarOccluded){shell.ScheduleGeometry();return;}
    if(!gridWasEdge||Str(settings,L"hideMode")==L"Never")Reveal();else Hide(false);
}
inline void Window::SyncGridBars(bool suppress){
    if(!app.shell)return;
    for(auto const &[id,bar]:app.shell->bars){
        auto board=bar->PageBoard();if(!board||board->id!=boardId)continue;
        if(!bar->dock){bar->SetGridSuppressed(suppress&&gridSizingTab&&gridEdit);continue;}
        if(suppress&&!gridDockLayer&&pageLayer){
            bar->ClearDockHover();bar->ResetDockBodyMotion();auto c=app.graphics.compositor;gridDockLayer=c.CreateContainerVisual();pageLayer.Children().InsertAtTop(gridDockLayer);
            auto b=app.model.Find(boardId);gridDockLayer.Offset({static_cast<float>(bar->full.left-(b?b->x:0)),static_cast<float>(bar->full.top-(b?b->y:0)),0});gridDockLayer.Size({bar->width*bar->dpi/96,bar->height*bar->dpi/96});
            auto copy=[&](SpriteVisual const &source,float3 offset){if(!source||!source.Brush())return;auto v=c.CreateSpriteVisual();v.Size(source.Size());v.Offset(offset+source.Offset());v.Brush(source.Brush());gridDockLayer.Children().InsertAtTop(v);};
            size_t bytes=bar->surfaceBytes;for(auto const &[key,item]:bar->toolbarVisuals)bytes+=item.bytes;
            if(bytes<=8*1024*1024&&estimatedSurfaceBytes+bytes<=SurfaceLimit){
                auto copyMark = [&](NativeDockMarkers::Mark const &mark, float3 center) {
                    if (!mark.visual || mark.style.opacity <= 0) return;
                    auto snapshot = c.CreateSpriteVisual();
                    snapshot.AnchorPoint({.5f, .5f});
                    snapshot.Size(mark.style.size);
                    if(mark.circular)snapshot.Clip(NativeDockMarkers::Mark::CircleClip(c,mark.style.size));
                    snapshot.Offset(center);
                    snapshot.Opacity(mark.style.opacity);
                    snapshot.Brush(c.CreateColorBrush(mark.style.color));
                    gridDockLayer.Children().InsertAtTop(snapshot);
                };
                copy(bar->materialVisual,{});
                copy(bar->visual,{});
                for (auto const &[key, item] : bar->toolbarVisuals) {
                    auto offset = item.group ? item.group.Offset() : float3{};
                    copy(item.visual, offset);
                    if (item.runningDot.visual) copyMark(item.runningDot, offset + item.runningDot.visual.Offset());
                }
                copyMark(bar->dockForeground.line, bar->dockForeground.point);
                gridDockBytes=bytes;
            }
            if(!gridDockLayer.Children().Count()){NativeMorphFrame placeholder;Preview70Theme theme{Preview70Theme::systemDark};auto size=gridDockLayer.Size();placeholder.Create(app.graphics,gridDockLayer,{size.x,size.y},{size.x,size.y},12*dpi/96,theme.Material(NativeMaterial::Dock,false),theme.dark,nullptr,dpi/96);}
            // Geometry stays tied to the actual Dock body, never its enlarged hover HWND.
        }
        bar->SetGridSuppressed(suppress);
    }
}
inline std::array<Window::GridChromeGeometry,2> Window::GridChromeLayout()const{
    float deviceScale=dpi/96;
    RECT screen{0,0,std::max(1L,std::lround(width*deviceScale)),std::max(1L,std::lround(height*deviceScale))};
    auto shellData=app.shell?app.shell->authoritative:nullptr;
    auto initialSizing=shellData?ShellObject(shellData,L"initialBarSizing"):nullptr;
    auto sizing=gridEdit?ShellObject(gridEdit,L"barSizing"):nullptr;
    std::array<GridChromeGeometry,2> result;
    LONG toolbarReserve=0;
    for(size_t index=0;index<result.size();++index){
        bool dock=index==1;
        NativeBar const *owner=nullptr;
        if(app.shell)for(auto const &[key,bar]:app.shell->bars)
            if(bar->monitor==boardId&&bar->dock==dock){owner=bar.get();break;}
        auto settings=owner?owner->settings:shellData?ShellObject(shellData,dock?L"dockSettings":L"toolbarSettings"):JsonObject{};
        auto &item=result[index];
        item.side=Str(settings,L"position");
        if(item.side.empty())item.side=dock?L"Bottom":L"Top";
        RECT area=dock?NativeBarSizing::DockArea(screen,result[0].side,toolbarReserve):screen;
        auto axis=item.Vertical()?area.bottom-area.top:area.right-area.left;
        auto cross=item.Vertical()?area.right-area.left:area.bottom-area.top;
        bool primary=Bool(gridEdit,L"primaryDisplay",owner?owner->primary:true);
        int fallback=NativeBarSizing::Pixels(app.model.preferences,initialSizing,dock,primary);
        int pixels=static_cast<int>(Num(sizing,dock?L"dockPixels":L"toolbarPixels",fallback));
        auto metrics=NativeBarSizing::Resolve(app.model.preferences,settings,dock,static_cast<float>(cross),pixels);
        auto mode=Str(settings,L"mode");
        float length=owner&&owner->contentLength>0?owner->contentLength:312.f;
        bool fit=dock&&Bool(sizing,L"dockShowAllIcons",Bool(app.model.preferences,L"dockShowAllIcons"))&&
            NativeBarSizing::FitDock(metrics,settings,static_cast<float>(axis),length);
        int span=fit?std::max(1L,axis):std::max(1L,axis-2*metrics.margin);
        if(dock&&!fit&&mode!=L"FullWidth")span=std::clamp(static_cast<int>(std::lround(length*metrics.scale)),1,span);
        item.bounds=NativeBarSizing::Place(area,dock,item.side,item.Vertical()?metrics.body:span,
            item.Vertical()?span:metrics.body,metrics.margin);
        item.scale=metrics.scale;
        item.icon=static_cast<float>(Num(settings,dock?L"size":L"itemSize",dock?40:16))*metrics.scale;
        item.gap=static_cast<float>(Num(settings,L"spaceBetweenItems",8))*metrics.scale;
        item.radius=dock?(metrics.margin>0||mode!=L"FullWidth"?16*metrics.scale:0):metrics.margin>0?metrics.body*.3f:0;
        if(dock&&mode!=L"FullWidth"&&length*metrics.scale<=span+.5f){
            auto const &r=item.bounds;
            auto room=item.Vertical()?std::min(r.top-area.top,area.bottom-r.bottom):std::min(r.left-area.left,area.right-r.right);
            item.yieldRoom=std::max(0.f,(room-4)/metrics.scale);
        }
        if(!dock)toolbarReserve=metrics.Reservation();
    }
    return result;
}
inline void Window::GridChromeVisual::Clear(){
    if(iconsLayer&&iconsLayer.Parent())iconsLayer.Parent().Children().Remove(iconsLayer);
    if(layer&&layer.Parent())layer.Parent().Children().Remove(layer);
    layer=iconsLayer=nullptr;
    bodyContour=nullptr;
    hoverTransforms=hoverGeometry=nullptr;
    hoverOutset={};hoverIcons={};
    for(auto &shape:shapes)shape=nullptr;
    for(auto &brush:brushes)brush=nullptr;
}
inline bool Window::GridChromeVisual::Contains(float x,float y)const{
    auto const &body=last.bounds;
    auto now=GetTickCount64();
    float outset=hoverOutset.At(now);
    float ax=last.Vertical()?0:outset,ay=last.Vertical()?outset:0;
    if(Inside({body.left-ax,body.top-ay,body.right+ax,body.bottom+ay},x,y))return true;
    return std::any_of(hoverIcons.begin(),hoverIcons.end(),[&](auto const &icon){
        auto box=icon.At(now);
        return box.z>0&&Inside({box.x,box.y,box.x+box.z,box.y+box.w},x,y);
    });
}
inline void Window::GridChromeVisual::Sync(Compositor const &c,ContainerVisual const &root,Visual const &panel,
    GridChromeGeometry const &geometry,bool dock,bool useDark,int percent,float axis,bool example,bool yields,bool motion,int liftPixels){
    bool fresh=!layer;
    size_t countShapes=dock?shapes.size():1;
    if(fresh){
        layer=c.CreateShapeVisual();
        root.Children().InsertBelow(layer,panel);
        if(dock){iconsLayer=c.CreateShapeVisual();root.Children().InsertBelow(iconsLayer,panel);}
        for(size_t i=0;i<countShapes;++i){
            if(i)shapes[i]=c.CreateRoundedRectangleGeometry();else bodyContour=NativeCornerGeometry::Shape{c};
            brushes[i]=c.CreateColorBrush();
            auto item=c.CreateSpriteShape(i?shapes[i].as<CompositionGeometry>():bodyContour.Geometry());item.FillBrush(brushes[i]);(i?iconsLayer:layer).Shapes().Append(item);
        }
    }
    if(fresh||dark!=useDark){
        Preview70Theme theme{useDark};
        auto material=theme.Material(dock?NativeMaterial::Dock:NativeMaterial::Bar,false);
        material.a=std::max(.70f,material.a);
        brushes[0].Color(NativeMorphFrame::Color(material));
        const uint32_t sampleColors[]{0x4187e9,0x42a4b7,0x8799e6,0x379866,0x8769c2,0xc78550,0x547ca0};
        for(size_t i=1;i<countShapes;++i)
            brushes[i].Color(NativeMorphFrame::Color(D2D1::ColorF(sampleColors[i-1],useDark?.80f:.72f)));
        dark=useDark;
    }
    bool geometryChanged=fresh||!EqualRect(&last.bounds,&geometry.bounds)||last.side!=geometry.side||
        last.icon!=geometry.icon||last.gap!=geometry.gap||last.radius!=geometry.radius||last.scale!=geometry.scale||
        last.yieldRoom!=geometry.yieldRoom||bodyContour.generation!=NativeCornerPolicy::Generation();
    bool reset=geometryChanged||hoverMotion!=motion;
    if(!reset&&hoverPercent==percent&&hoverLift==liftPixels&&hoverAxis==axis&&hoverExample==example&&hoverYields==yields)return;
    last=geometry;hoverPercent=percent;hoverLift=liftPixels;hoverAxis=axis;hoverExample=example;hoverYields=yields;hoverMotion=motion;
    auto const &body=geometry.bounds;
    float w=static_cast<float>(body.right-body.left),h=static_cast<float>(body.bottom-body.top);
    auto rect=[&](size_t index,float x,float y,float width,float height,float rounding){
        if(index){shapes[index].Offset({x,y});shapes[index].Size({width,height});shapes[index].CornerRadius({rounding,rounding});}
        else {bodyContour.Offset({x,y});bodyContour.Set({width,height},rounding);}
    };
    if(geometryChanged){
        layer.Offset({static_cast<float>(body.left),static_cast<float>(body.top),0});
        layer.Size({w,h});
        rect(0,0,0,w,h,std::min(geometry.radius,std::min(w,h)/2));
    }
    if(!dock)return;
    // Use the same logical hover geometry as the live Dock. The preview layer
    // itself stays in physical desktop pixels while its panel is being edited.
    bool vertical=geometry.Vertical();
    float scale=geometry.scale,span=(vertical?h:w)/scale,cross=(vertical?w:h)/scale;
    float icon=geometry.icon/scale,gap=geometry.gap/scale;
    float edge=std::max(1.f,std::min({icon,cross*.74f,span*.85f})),spacing=edge+std::max(2/scale,gap);
    int count=std::clamp(static_cast<int>((span-edge)/spacing)+1,1,static_cast<int>(shapes.size()-1));
    float start=(span-(count-1)*spacing-edge)/2,across=(cross-edge)/2;
    bool overDock=axis!=-FLT_MAX;
    float pointer=overDock?axis/scale:start+(count/2)*spacing+edge/2;
    if(yields&&!percent)percent=NativeInteractionMotion::LegacyDockHoverPercent;
    std::array<NativeInteractionMotion::DockYieldSlot,7> slots{};
    for(int i=0;i<count;++i){
        float along=start+i*spacing,center=along+edge/2;
        auto pose=NativeInteractionMotion::Dock(edge,edge,pointer,center,icon,geometry.side,overDock||example,
            percent,yields?FLT_MAX:std::min(center,span-center),liftPixels/scale);
        slots[i]={along,along+edge,pose};
    }
    float room=yields?NativeInteractionMotion::DockOutsetRoom(icon,percent,geometry.yieldRoom):0;
    float spread=yields?NativeInteractionMotion::YieldDockSlots({slots.data(),static_cast<size_t>(count)},span,vertical,room).value_or(0):0;
    auto now=GetTickCount64();
    bool animate=motion&&!reset;
    if(animate&&!hoverTransforms){
        hoverTransforms=NativeInteractionMotion::DockHoverAnimations(c);
        hoverGeometry=NativeInteractionMotion::DockHoverAnimations(c,true);
    }
    auto transforms=animate?hoverTransforms:nullptr;
    auto geometryEffects=animate?hoverGeometry:nullptr;
    bool attached=NativeInteractionMotion::AttachDockHover(layer,transforms);
    if(attached&&!transforms)layer.StopAnimation(L"Scale");
    if(geometryChanged)layer.CenterPoint({w/2,h/2,0});
    if(hoverOutset.Set(spread*scale,now,animate)||reset){
        float bodyScale=1+2*spread/span;
        layer.Scale(vertical?float3{1,bodyScale,1}:float3{bodyScale,1,1});
    }

    // Keep the icon canvas fixed across pointer and mode changes. Moving
    // its origin would jump all icons before their individual animations.
    float axial=std::ceil(NativeInteractionMotion::DockOutsetRoom(icon,NativeInteractionMotion::MaxDockHoverPercent,geometry.yieldRoom)*scale);
    float lift=std::ceil(edge*NativeInteractionMotion::MaxDockGain(NativeInteractionMotion::MaxDockHoverPercent)*scale)+NativeInteractionMotion::MaxDockLiftPixels+2;
    float xMin=vertical?(geometry.side==L"Right"?-lift:0):-axial;
    float yMin=vertical?-axial:(geometry.side==L"Bottom"?-lift:0);
    if(geometryChanged){
        iconsLayer.Offset({body.left+xMin,body.top+yMin,0});
        iconsLayer.Size({w+(vertical?lift:2*axial),h+(vertical?2*axial:lift)});
    }
    for(size_t i=0;i<slots.size();++i){
        auto &shape=shapes[i+1];
        if(NativeInteractionMotion::AttachDockHover(shape,geometryEffects)&&!geometryEffects){
            for(auto property:{L"Offset",L"Size",L"CornerRadius"})shape.StopAnimation(property);
        }
        float4 box{};
        if(i<static_cast<size_t>(count)){
            auto const &slot=slots[i];
            float x=vertical?across:slot.first,y=vertical?slot.first:across;
            auto placed=NativeInteractionMotion::Bounds({x,y,x+edge,y+edge},slot.pose);
            float size=edge*slot.pose.scale*scale;
            box={body.left+placed.left*scale,body.top+placed.top*scale,size,size};
        }
        if(!hoverIcons[i].Set(box,now,animate)&&!reset)continue;
        rect(i+1,box.z>0?box.x-body.left-xMin:0,box.w>0?box.y-body.top-yMin:0,box.z,box.w,box.z*.24f);
    }
}
inline void Window::SyncGridChrome(){
    if(!gridLayer||!root)return;
    bool sizing=gridSizingTab&&gridEdit;
    if(gridDockLayer)gridDockLayer.IsVisible(!sizing);
    if(!sizing){for(auto &bar:gridChrome)bar.Clear();return;}
    auto geometry=GridChromeLayout();
    auto &compositor=app.graphics.compositor;
    auto draft=gridEdit.GetNamedObject(L"barSizing",JsonObject{});
    gridChrome[0].Sync(compositor,root,gridLayer,geometry[0],false,Preview70Theme::systemDark);
    gridChrome[1].Sync(compositor,root,gridLayer,geometry[1],true,Preview70Theme::systemDark,
        static_cast<int>(Num(draft,L"dockHoverPercent")),gridDockHoverAxis,
        focusKey.starts_with(L"grid:dock-hover-")||focusKey.starts_with(L"grid:dock-lift-")||focusKey.starts_with(L"grid:dock-mode-"),
        Bool(draft,L"dockHoverYields"),NativeMotion(app.model),
        static_cast<int>(Num(draft,L"dockHoverLiftPixels",NativeInteractionMotion::DefaultDockLiftPixels)));
}
inline void Window::ReleaseGridScene(bool restoreBars){
    ReleaseGridSliders();
    for(auto &bar:gridChrome)bar.Clear();
    if(hwnd)KillTimer(hwnd,109);if(gridLayer&&gridLayer.Parent())gridLayer.Parent().Children().Remove(gridLayer);
    gridLayer=nullptr;gridVisual=nullptr;gridSurface=nullptr;gridBackdrop=nullptr;gridSurfaceBytes=0;gridSurfaceKey.clear();gridSceneReady=false;
    if(gridDockLayer&&gridDockLayer.Parent())gridDockLayer.Parent().Children().Remove(gridDockLayer);gridDockLayer=nullptr;gridDockBytes=0;
    if(pageLayer){pageLayer.StopAnimation(L"Scale");pageLayer.Scale(GridEditing()&&!gridClosing?float3{.9f,.9f,1}:float3{1,1,1});}
    if(restoreBars)SyncGridBars(false);gridClosing=gridBarCollapsing=false;estimatedSurfaceBytes=static_cast<size_t>(rootPixelWidth)*rootPixelHeight*4+(panelSurface?static_cast<size_t>(panelPixelWidth)*panelPixelHeight*4:0)+outgoingPageBytes;
}
inline void Window::FinishGridMotion(){
    if(hwnd)KillTimer(hwnd,109);if(gridClosing){ReleaseGridScene();return;}
    if(gridBarCollapsing){
        gridBarCollapsing=false;gridBarHidden=true;focusKey.clear();
        SyncGridScene();NotifyFocus();
    }
    if(pageLayer){pageLayer.StopAnimation(L"Scale");pageLayer.Scale(GridEditing()?float3{.9f,.9f,1}:float3{1,1,1});}
    if(gridLayer){
        float unit=dpi/96;
        gridLayer.StopAnimation(L"Scale");gridLayer.StopAnimation(L"Opacity");gridLayer.StopAnimation(L"Offset");
        gridLayer.Offset({gridPanel.left*unit,gridPanel.top*unit,0});
        gridLayer.Scale({1,1,1});gridLayer.Opacity(1);
    }
}
inline void Window::AnimateGrid(bool close){
    gridClosing=close;
    if(!pageLayer||!gridLayer||!NativeMotion(app.model)||!hwnd){FinishGridMotion();return;}
    namespace Motion=NativeInteractionMotion::FluidPanel;
    KillTimer(hwnd,109);
    auto const &c=app.graphics.compositor;
    bool dismiss=close||gridBarCollapsing;
    if(!gridBarCollapsing){
        pageLayer.CenterPoint({width*dpi/192,height*dpi/192,0});
        Motion::Vector(c,pageLayer,L"Scale",close?float3{1,1,1}:float3{.9f,.9f,1},close);
    }
    if(!gridBarHidden){
        const float unit=dpi/96;
        auto size=gridLayer.Size();
        Motion::Play(c,gridLayer,{gridPanel.left*unit,gridPanel.top*unit,0},{size.x/2,size.y,0},unit,dismiss);
    }
    if(!SetTimer(hwnd,109,(dismiss?Motion::CloseMs:Motion::OpenMs)+16,nullptr))FinishGridMotion();
}
inline void Window::SyncGridScene(){
    if(gridClosing||gridBarCollapsing)return;
    if(!GridEditing()){if(gridSceneReady||gridLayer)ReleaseGridScene();return;}
    if(!root||!pageLayer||!hwnd)return;
    auto &g=app.graphics;auto c=g.compositor;
    if(!gridLayer){
        gridLayer=c.CreateContainerVisual();gridLayer.IsVisible(false);root.Children().InsertAtTop(gridLayer);
        gridVisual=c.CreateSpriteVisual();gridLayer.Children().InsertAtTop(gridVisual);
    }
    SyncGridBars(true);
    SyncGridChrome();
    size_t base=static_cast<size_t>(rootPixelWidth)*rootPixelHeight*4+
        (panelSurface?static_cast<size_t>(panelPixelWidth)*panelPixelHeight*4:0)+outgoingPageBytes+gridDockBytes;
    if(gridBarHidden){
        ReleaseGridSliders();
        gridLayer.IsVisible(false);ReleaseNativeGlass(gridLayer,gridBackdrop);
        if(gridSurface)gridVisual.Brush(nullptr);
        gridSurface=nullptr;gridSurfaceBytes=0;gridSurfaceKey.clear();estimatedSurfaceBytes=base;
        gridButtons.clear();gridControls.clear();gridEnabled.clear();gridPanelScrollMax=0;
        return;
    }
    bool entering=!gridLayer.IsVisible();
    auto bounds=GridPanelBounds();
    float scale=dpi/96,w=bounds.right-bounds.left,h=bounds.bottom-bounds.top;
    if(entering||bounds.left!=gridPanel.left||bounds.top!=gridPanel.top){
        gridLayer.StopAnimation(L"Offset");
        gridLayer.Offset({bounds.left*scale,bounds.top*scale,0});
    }
    gridPanel=bounds;
    float2 size{w*scale,h*scale};
    if(gridLayer.Size()!=size){
        gridLayer.Size(size);gridVisual.Size(size);gridLayer.CenterPoint({size.x/2,size.y,0});
    }
    bool dark=Preview70Theme::systemDark;
    float blur=NativeGlassMaterial::FitBlur(NativeLiquidGlass::Preferred(g,NativeMaterial::Panel,dark),6.f,8*1024*1024,
        [&](float candidate){return NativeLiquidGlass::Estimate(g,size.x,size.y,scale,candidate);});
    bool glass=SyncNativeGlass(g,hwnd,gridLayer,gridBackdrop,{0,0,w,h},scale,16,NativeMaterial::Panel,
        blur>0&&!NativeLowPower(app.model)&&!sessionPaused,gridVisual,blur,dark);
    auto key=(gridEdit?std::wstring(gridEdit.Stringify()):L"loading")+gridError+focusKey+std::to_wstring(width)+L":"+std::to_wstring(height)+L":"+std::to_wstring(dpi)+L":"+std::to_wstring(gridBusy)+L":"+std::to_wstring(glass)+L":"+std::to_wstring(Preview70Theme::revision);
    if(key!=gridSurfaceKey){
        size_t budget=base<SurfaceLimit?std::min<size_t>(8*1024*1024,SurfaceLimit-base):0;if(budget<4096){ReleaseGridScene();return;}
        float raster=std::min(scale,std::sqrt((budget-2048)/std::max(1.f,w*h*4)));int pw=std::max(1,static_cast<int>(std::floor(w*raster))),ph=std::max(1,static_cast<int>(std::floor(h*raster)));size_t bytes=static_cast<size_t>(pw)*ph*4;
        if(!gridSurface||gridSurfaceBytes!=bytes){gridSurface=g.composition.CreateDrawingSurface({static_cast<float>(pw),static_cast<float>(ph)},Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,Windows::Graphics::DirectX::DirectXAlphaMode::Premultiplied);auto brush=c.CreateSurfaceBrush(gridSurface);brush.Stretch(CompositionStretch::Fill);gridVisual.Brush(brush);gridSurfaceBytes=bytes;}
        auto interop=gridSurface.as<abiComposition::ICompositionDrawingSurfaceInterop>();com_ptr<ID2D1DeviceContext> dc;POINT offset{};check_hresult(interop->BeginDraw(nullptr,__uuidof(ID2D1DeviceContext),dc.put_void(),&offset));bool ended=false;
        try{dc->SetDpi(raster*96,raster*96);dc->SetTransform(D2D1::Matrix3x2F::Translation(offset.x/raster-gridPanel.left,offset.y/raster-gridPanel.top));dc->Clear(D2D1::ColorF(0,0));PaintGridEditor(dc.get(),gridPanel);auto result=interop->EndDraw();ended=true;check_hresult(result);}catch(...){if(!ended)interop->EndDraw();throw;}
        gridSurfaceKey=key;estimatedSurfaceBytes=base+gridSurfaceBytes;
    }
    gridSceneReady=true;
    if(entering){gridLayer.IsVisible(true);AnimateGrid(false);}
}
