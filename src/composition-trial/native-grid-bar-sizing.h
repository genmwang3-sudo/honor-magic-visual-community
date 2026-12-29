#pragma once
struct NativeGridSizingRange {
    wchar_t const *prefix,*field;
    int minimum,maximum,defaultValue,step;
    int Value(JsonObject const &sizing)const{
        double value=Num(sizing,field,defaultValue);
        if(value==0&&minimum>0)return defaultValue;
        return static_cast<int>(std::clamp(value,static_cast<double>(minimum),static_cast<double>(maximum)));
    }
    static bool IsSlider(std::wstring_view id){
        return id==L"grid:toolbar-range"||id==L"grid:dock-range"||id==L"grid:dock-hover-range"||id==L"grid:dock-lift-range";
    }
    static NativeGridSizingRange For(std::wstring_view id){
        if(id.starts_with(L"grid:dock-lift-"))return {L"grid:dock-lift",L"dockHoverLiftPixels",0,
            NativeInteractionMotion::MaxDockLiftPixels,NativeInteractionMotion::DefaultDockLiftPixels,1};
        if(id.starts_with(L"grid:dock-hover-"))return {L"grid:dock-hover",L"dockHoverPercent",NativeInteractionMotion::MinDockHoverPercent,
            NativeInteractionMotion::MaxDockHoverPercent,NativeInteractionMotion::LegacyDockHoverPercent,1};
        if(id.starts_with(L"grid:dock-"))return {L"grid:dock",L"dockPixels",32,160,64,2};
        return {L"grid:toolbar",L"toolbarPixels",24,96,40,2};
    }
};
inline constexpr float NativeGridSizeCardHeight=184,NativeGridHoverRowHeight=226,NativeGridStackedCardOffset=196;
inline float NativeGridSizingBodyHeight(bool narrow){
    return NativeGridSizeCardHeight+NativeGridHoverRowHeight+(narrow?NativeGridStackedCardOffset:0);
}
// Slider drags update the in-place sample. Only release sends a draft update;
// the desktop shell and saved preferences change when Done completes.
struct NativeGridEditorControls {
    Window &window;NativePaint &paint;bool body=false;D2D1_RECT_F clip{};
    void Button(std::wstring id,std::wstring label,D2D1_RECT_F rect,bool enabled=true,bool chosen=false,bool clear=false){
        if(!clear)paint.Fill(rect,chosen?paint.theme.Accent():paint.theme.Raised(),7);
        if(id==window.focusKey)paint.Interaction(NativeRegion(rect,window.gridPanel,7),false,false,true);
        paint.Text(label,{rect.left+3,rect.top+3,rect.right-3,rect.bottom-2},12,chosen?D2D1::ColorF(0xffffff):enabled?paint.theme.Ink():paint.theme.Muted(),500,DWRITE_TEXT_ALIGNMENT_CENTER);
        if(body){rect.left=std::max(rect.left,clip.left);rect.right=std::min(rect.right,clip.right);rect.top=std::max(rect.top,clip.top);rect.bottom=std::min(rect.bottom,clip.bottom);if(rect.right<=rect.left||rect.bottom<=rect.top)return;}
        window.gridButtons.push_back({id,rect});Tile t;t.key=id;t.name=label;
        if(id==L"grid:columns"||id==L"grid:rows")t.name=std::wstring(id==L"grid:columns"?L"输入列数 ":L"输入行数 ")+label;
        else if(id==L"grid:dock-hover-range")t.name=L"Dock 悬停大小";
        else if(id==L"grid:dock-lift-range")t.name=L"Dock 上移高度";
        else if(id.starts_with(L"grid:toolbar-")||id==L"grid:dock-range"||id==L"grid:dock-minus"||id==L"grid:dock-plus"){t.name=std::wstring(id.starts_with(L"grid:dock-")?L"底部 Dock ":L"顶部 Bar ")+(id.ends_with(L"-range")?L"高度滑块":id.ends_with(L"-minus")?L"减小高度":id.ends_with(L"-plus")?L"增大高度":label);}
        window.gridControls.push_back(t);if(enabled&&!window.gridBusy)window.gridEnabled.insert(id);
    }
};
inline void PaintNativeGridSizing(Window &window,NativeGridEditorControls &controls,float left,float top,float width){
    auto &p=controls.paint;auto sizing=window.gridEdit.GetNamedObject(L"barSizing",JsonObject{});bool narrow=width<580;
    float cardWidth=narrow?width-32:(width-48)/2;
    auto drawRange=[&](NativeGridSizingRange range,D2D1_RECT_F rect){
        auto id=std::wstring(range.prefix)+L"-range";
        controls.Button(id,L"",rect,true,false,true);
        D2D1_RECT_F centers{rect.left+NativeSlider::Radius,rect.top,rect.right-NativeSlider::Radius,rect.bottom};
        float value=(range.Value(sizing)-range.minimum)/static_cast<float>(range.maximum-range.minimum);
        if(!window.gridLayer||window.materialPreview){p.Slider(centers,value);return;}
        auto clip=controls.clip;
        for(auto bounds:{&centers,&clip}){
            bounds->left-=window.gridPanel.left;bounds->right-=window.gridPanel.left;
            bounds->top-=window.gridPanel.top;bounds->bottom-=window.gridPanel.top;
        }
        auto &app=window.app;
        window.gridSliders[id].Sync(app.graphics.compositor,window.gridLayer,centers,clip,window.dpi/96,
            value,true,id==window.gridSizeDrag,NativeMotion(app.model),p.theme.SectionFilm(),p.theme.Accent());
    };
    for(int index=0;index<2;++index){
        bool dock=index==1;float x=left+16+(narrow?0:index*(cardWidth+16)),y=top+(narrow?index*NativeGridStackedCardOffset:0);
        auto range=NativeGridSizingRange::For(dock?L"grid:dock-range":L"grid:toolbar-range");
        int value=range.Value(sizing);
        p.Fill({x,y,x+cardWidth,y+NativeGridSizeCardHeight+(dock?NativeGridHoverRowHeight:0)},p.theme.Gray(900,.035f),10);
        p.Text(dock?L"底部 Dock":L"顶部 Bar",{x+12,y+8,x+cardWidth-12,y+30},14,p.theme.Ink(),600);
        p.Text(L"固定像素 · 不随系统缩放或分辨率改变",{x+12,y+36,x+cardWidth-12,y+64},10.5f,p.theme.Muted());
        p.Text(L"目标高度",{x+12,y+75,x+84,y+101},12,p.theme.Muted());
        controls.Button(std::wstring(range.prefix)+L"-minus",L"−",{x+92,y+73,x+126,y+103},value>range.minimum);
        p.Text(std::to_wstring(value)+L" px",{x+128,y+74,x+cardWidth-50,y+104},15,p.theme.Ink(),600,DWRITE_TEXT_ALIGNMENT_CENTER);
        controls.Button(std::wstring(range.prefix)+L"-plus",L"+",{x+cardWidth-46,y+73,x+cardWidth-12,y+103},value<range.maximum);
        drawRange(range,{x+12,y+111,x+cardWidth-12,y+145});
        p.Text(std::to_wstring(range.minimum)+L"–"+std::to_wstring(range.maximum)+L" px",{x+12,y+151,x+cardWidth-12,y+177},10.5f,p.theme.Muted());
        if(dock){
            auto hover=NativeGridSizingRange::For(L"grid:dock-hover-range");
            p.Line(x+12,y+181,x+cardWidth-12,y+181,p.theme.Gray(900,.10f));
            p.Text(L"悬停大小",{x+12,y+188,x+cardWidth-72,y+216},12,p.theme.Ink(),500);
            p.Text(std::to_wstring(hover.Value(sizing))+L"%",{x+cardWidth-64,y+188,x+cardWidth-12,y+216},14,p.theme.Ink(),600,DWRITE_TEXT_ALIGNMENT_TRAILING);
            drawRange(hover,{x+12,y+218,x+cardWidth-12,y+253});
            auto lift=NativeGridSizingRange::For(L"grid:dock-lift-range");
            p.Text(L"上移高度",{x+12,y+252,x+cardWidth-72,y+280},12,p.theme.Ink(),500);
            p.Text(std::to_wstring(lift.Value(sizing))+L" px",{x+cardWidth-64,y+252,x+cardWidth-12,y+280},14,p.theme.Ink(),600,DWRITE_TEXT_ALIGNMENT_TRAILING);
            drawRange(lift,{x+12,y+280,x+cardWidth-12,y+315});
            bool yields=Bool(sizing,L"dockHoverYields");
            float middle=x+cardWidth/2;
            controls.Button(L"grid:dock-mode-fixed",L"固定槽位",{x+12,y+324,middle-3,y+354},true,!yields);
            controls.Button(L"grid:dock-mode-yield",L"邻位让位",{middle+3,y+324,x+cardWidth-12,y+354},true,yields);
            controls.Button(L"grid:dock-show-all",L"显示全部图标",{x+12,y+362,x+cardWidth-12,y+393},
                true,Bool(sizing,L"dockShowAllIcons"));
        }
    }
}
inline bool Window::GridSizingPointer(UINT message,float x,float y){
    if(!gridSizeDrag.empty()){
        if(message==WM_CAPTURECHANGED){
            auto id=std::exchange(gridSizeDrag,L"");
            if(auto slider=gridSliders.find(id);slider!=gridSliders.end())
                slider->second.Target(slider->second.displayedTarget,false,slider->second.allowMotion);
            return false;
        }
        if(message==WM_MOUSEMOVE||message==WM_LBUTTONUP){
            auto found=std::find_if(gridButtons.begin(),gridButtons.end(),[&](auto const &b){return b.first==gridSizeDrag;});
            bool changed=false;
            if(found!=gridButtons.end()&&gridEdit){
                auto range=NativeGridSizingRange::For(gridSizeDrag);
                auto rect=found->second;
                rect.left+=NativeSlider::Radius;rect.right-=NativeSlider::Radius;
                float fraction=NativeSlider::Fraction(rect,x);
                int value=range.minimum+static_cast<int>(std::lround(fraction*(range.maximum-range.minimum)));
                auto sizing=gridEdit.GetNamedObject(L"barSizing",JsonObject{});
                changed=range.Value(sizing)!=value;
                if(changed){Put(sizing,range.field,value);gridEdit.Insert(L"barSizing",sizing);}
            }
            if(message==WM_LBUTTONUP){
                auto id=std::exchange(gridSizeDrag,L"");
                if(GetCapture()==hwnd)ReleaseCapture();
                if(auto slider=gridSliders.find(id);slider!=gridSliders.end())
                    slider->second.Target(slider->second.displayedTarget,false,slider->second.allowMotion);
                GridRequest(L"update");Draw(false);
            }else if(changed)Draw(false);
            else if(auto slider=gridSliders.find(gridSizeDrag);slider!=gridSliders.end())
                slider->second.Target(slider->second.displayedTarget,true,slider->second.allowMotion);
            return true;
        }
    }
    if(!gridSizingTab||gridBarHidden||gridBarCollapsing||gridBusy||message!=WM_LBUTTONDOWN)return false;
    for(auto const &button:gridButtons)if(NativeGridSizingRange::IsSlider(button.first)&&gridEnabled.contains(button.first)&&Inside(button.second,x,y)){
        gridSizeDrag=button.first;focusKey=button.first;SetCapture(hwnd);
        GridSizingPointer(WM_MOUSEMOVE,x,y);SyncGridChrome();return true;
    }
    return false;
}
