#pragma once
#include "native-grid-bar-sizing.h"
namespace NativeGridCount {
inline std::optional<int> Parse(std::wstring_view text){
    if(text.empty()||text.size()>10)return {};
    unsigned long long count=0;
    for(wchar_t ch:text){if(ch<L'0'||ch>L'9')return {};count=count*10+(ch-L'0');if(count>INT_MAX)return {};}
    return count?std::optional(static_cast<int>(count)):std::nullopt;
}
}
// In-place editor uses the desktop's retained surface. No WebView, second
// window, new full-screen texture, polling or continuously running animation.
inline void Window::GridRequest(std::wstring const &action)
{
    if(gridBusy){if(action==L"cancel")gridCancelPending=true;return;}
    JsonObject request;Put(request,L"op",std::wstring(L"grid-settings"));Put(request,L"board",boardId);Put(request,L"action",action);
    if(gridEdit){
        Put(request,L"editId",Str(gridEdit,L"editId"));
        for(auto key:{L"columns",L"rows",L"columnSide",L"rowSide",L"barSizing"})if(auto v=gridEdit.TryLookup(key))request.Insert(key,v);
    }
    gridBusy=true;auto state=providerState;
    app.Request(request,[state,action](JsonObject const &reply){
        auto w=Live(state);if(!w)return;w->gridBusy=false;
        if(!Bool(reply,L"ok")){
            w->gridError=Str(reply,L"error");
            if(action==L"begin"||action==L"cancel"){
                w->gridOpening=false;w->gridEdit=nullptr;w->gridPreview.reset();w->gridControls.clear();w->gridEnabled.clear();w->gridButtons.clear();w->gridCancelPending=false;
                w->focusKey=w->gridPreviousFocus;w->gridPreviousFocus.clear();w->gridBarHidden=false;
            }else if(w->gridEdit)w->gridEdit.Insert(L"canCommit",JsonValue::CreateBooleanValue(false));
            if(w->gridCancelPending){w->gridCancelPending=false;w->GridRequest(L"cancel");return;}
            w->desktopStamp.valid=false;w->Draw();return;
        }
        auto result=reply.GetNamedObject(L"result");
        if(Bool(result,L"closed")){
            w->AnimateGrid(true);w->gridEdit=nullptr;w->gridOpening=false;w->gridPreview.reset();w->gridControls.clear();w->gridEnabled.clear();w->gridButtons.clear();w->gridError.clear();w->gridCancelPending=false;
            w->focusKey=w->gridPreviousFocus;w->gridPreviousFocus.clear();w->gridBarHidden=false;
            w->desktopStamp.valid=false;w->Apply();w->NotifyFocus();return;
        }
        w->gridOpening=false;auto board=w->app.model.Find(w->boardId);
        if(board&&board->pageId==Str(result,L"pageId")){
            Board b=*board;
            auto projection=result.GetNamedObject(L"projection");
            b.originX=static_cast<float>(Num(projection,L"originX"));b.originY=static_cast<float>(Num(projection,L"originY"));
            b.stepX=static_cast<float>(Num(projection,L"stepX",96));b.stepY=b.stepX;
            b.pageId=Str(result,L"pageId");b.gridColumns=static_cast<int>(Num(result,L"columns"));b.gridRows=static_cast<int>(Num(result,L"rows"));b.positions.clear();
            for(auto const &v:result.GetNamedArray(L"placements")){auto p=v.GetObject();b.positions[Str(p,L"key")]={static_cast<int>(Num(p,L"x")),static_cast<int>(Num(p,L"y")),static_cast<int>(Num(p,L"w")),static_cast<int>(Num(p,L"h"))};}
            w->gridPreview=std::move(b);w->gridEdit=result;w->gridError.clear();
        }else{
            // A newer snapshot can supersede a delayed reply. Never combine
            // that page's tiles with coordinates belonging to the stale reply.
            if(!w->gridEdit)w->gridEdit=result;
            w->gridEdit.Insert(L"canCommit",JsonValue::CreateBooleanValue(false));
            w->gridError=L"桌面页面已变化，请取消后重新打开图标设置。";
        }
        if(w->gridCancelPending){w->gridCancelPending=false;w->GridRequest(L"cancel");return;}
        if(action==L"begin")w->focusKey=L"grid:col-plus";
        w->desktopStamp.valid=false;w->Draw();
        if(action==L"begin")w->NotifyFocus();
        if(UiaClientsAreListening()){auto provider=MakeProvider(w->providerState);UiaRaiseStructureChangedEvent(provider,StructureChangeType_ChildrenInvalidated,nullptr,0);provider->Release();}
    });
}
inline void Window::BeginGridEdit()
{
    if(GridEditing()||!folderId.empty())return;
    EndFolderStyleMotion();
    gridSizingTab=false;gridPanelScroll=gridPanelScrollMax=0;gridDockHoverAxis=-FLT_MAX;gridSizeDrag.clear();
    EndRename();ResetPageMotion();ResetFolderAvoidance();marquee=false;MarqueePreview();pressed=false;KillTimer(hwnd,98);
    if(GetCapture()==hwnd)ReleaseCapture();if(interactionHover){interactionHover->Release(root);interactionHover.reset();}
    gridWorkspace=app.model.workspaceVersion;gridPreviousFocus=focusKey;gridOpening=true;gridBarHidden=false;gridError.clear();SetFocus(hwnd);GridRequest(L"begin");Draw(false);
}
inline void Window::GridAction(std::wstring const &key)
{
    if(!gridEdit||gridBusy)return;
    if(key==L"grid:columns"||key==L"grid:rows"){Rename(key);return;}
    if(key==L"grid:done"){if(Bool(gridEdit,L"canCommit"))GridRequest(L"commit");return;}
    if(key==L"grid:cancel"){GridRequest(L"cancel");return;}
    if(gridBarCollapsing)return;
    if(key==L"grid:toggle"){
        if(gridBarHidden){
            gridBarHidden=false;focusKey=gridSizingTab?L"grid:tab-bars":L"grid:col-plus";
            Draw(false);NotifyFocus();
        }else{
            gridBarCollapsing=true;AnimateGrid(false);
        }
        return;
    }
    if(gridBarHidden)return;
    if(key==L"grid:tab-grid"||key==L"grid:tab-bars"){
        gridSizingTab=key==L"grid:tab-bars";gridPanelScroll=0;gridDockHoverAxis=-FLT_MAX;
        focusKey=key;desktopStamp.valid=false;Draw();return;
    }
    if(key==L"grid:dock-show-all"){
        auto sizing=gridEdit.GetNamedObject(L"barSizing",JsonObject{});
        sizing.Insert(L"dockShowAllIcons",JsonValue::CreateBooleanValue(!Bool(sizing,L"dockShowAllIcons")));
        gridEdit.Insert(L"barSizing",sizing);
        GridRequest(L"update");Draw(false);return;
    }
    if(key==L"grid:dock-mode-fixed"||key==L"grid:dock-mode-yield"){
        auto sizing=gridEdit.GetNamedObject(L"barSizing",JsonObject{});
        bool yields=key==L"grid:dock-mode-yield";
        if(Bool(sizing,L"dockHoverYields")!=yields){
            sizing.Insert(L"dockHoverYields",JsonValue::CreateBooleanValue(yields));gridEdit.Insert(L"barSizing",sizing);
            GridRequest(L"update");Draw(false);
        }
        return;
    }
    if(key.starts_with(L"grid:toolbar-")||key.starts_with(L"grid:dock-")){
        if(!key.ends_with(L"-minus")&&!key.ends_with(L"-plus"))return;
        auto sizing=gridEdit.GetNamedObject(L"barSizing",JsonObject{});
        auto range=NativeGridSizingRange::For(key);
        int value=range.Value(sizing),delta=key.ends_with(L"-plus")?range.step:-range.step;
        Put(sizing,range.field,std::clamp(value+delta,range.minimum,range.maximum));
        gridEdit.Insert(L"barSizing",sizing);GridRequest(L"update");Draw(false);return;
    }
    long long cols=static_cast<int>(Num(gridEdit,L"columns")),rows=static_cast<int>(Num(gridEdit,L"rows"));
    if(key==L"grid:col-minus")cols--;else if(key==L"grid:col-plus")cols++;
    else if(key==L"grid:row-minus")rows--;else if(key==L"grid:row-plus")rows++;
    else if(key==L"grid:reset"){cols=14;rows=9;Put(gridEdit,L"columnSide",std::wstring(L"split"));Put(gridEdit,L"rowSide",std::wstring(L"split"));}
    else if(key==L"grid:fill")cols=static_cast<int>(Num(gridEdit,L"fillColumns",cols));
    else if(key.rfind(L"grid:col-side:",0)==0)Put(gridEdit,L"columnSide",key.substr(14));
    else if(key.rfind(L"grid:row-side:",0)==0)Put(gridEdit,L"rowSide",key.substr(14));
    else return;
    if(cols<1||rows<1||cols>INT_MAX||rows>INT_MAX)return;
    Put(gridEdit,L"columns",static_cast<int>(cols));Put(gridEdit,L"rows",static_cast<int>(rows));GridRequest(L"update");
}
inline void Window::GridKey(UINT key)
{
    if(key==VK_ESCAPE){gridSizeDrag.clear();if(GetCapture()==hwnd)ReleaseCapture();GridRequest(L"cancel");return;}
    if(gridBarHidden){
        if(key==VK_SPACE||key==VK_TAB)GridAction(L"grid:toggle");
        else if(key==VK_RETURN)GridAction(L"grid:done");
        return;
    }
    if(key==VK_PRIOR||key==VK_NEXT){gridPanelScroll=std::clamp(gridPanelScroll+(key==VK_NEXT?1:-1)*120.f,0.f,gridPanelScrollMax);desktopStamp.valid=false;Draw();return;}
    if(gridSizingTab&&(key==VK_LEFT||key==VK_RIGHT||key==VK_UP||key==VK_DOWN)){
        // Never change the hidden grid from the Bar/Dock page or from a footer.
        if(focusKey.starts_with(L"grid:toolbar-")||(focusKey.starts_with(L"grid:dock-")&&!focusKey.starts_with(L"grid:dock-mode-"))){
            auto range=NativeGridSizingRange::For(focusKey);
            GridAction(std::wstring(range.prefix)+(key==VK_LEFT||key==VK_DOWN?L"-minus":L"-plus"));
        }
        return;
    }
    if(key==VK_RETURN){GridAction(focusKey==L"grid:columns"||focusKey==L"grid:rows"?focusKey:L"grid:done");return;}
    if(key==VK_LEFT||key==VK_RIGHT){GridAction(key==VK_LEFT?L"grid:col-minus":L"grid:col-plus");return;}
    if(key==VK_UP||key==VK_DOWN){GridAction(key==VK_UP?L"grid:row-minus":L"grid:row-plus");return;}
    if(key==VK_SPACE){GridAction(focusKey);return;}
    if(key==VK_TAB&&!gridControls.empty()){
        auto it=std::find_if(gridControls.begin(),gridControls.end(),[&](auto const &t){return t.key==focusKey;});
        int at=it==gridControls.end()?0:static_cast<int>(it-gridControls.begin())+((GetKeyState(VK_SHIFT)&0x8000)?-1:1);
        int direction=(GetKeyState(VK_SHIFT)&0x8000)?-1:1;
        at=(at+static_cast<int>(gridControls.size()))%static_cast<int>(gridControls.size());
        for(size_t n=0;n<gridControls.size()&&!gridEnabled.contains(gridControls[at].key);n++)at=(at+direction+static_cast<int>(gridControls.size()))%static_cast<int>(gridControls.size());
        focusKey=gridControls[at].key;desktopStamp.valid=false;Draw();NotifyFocus();
    }
}
inline bool Window::GridPointer(UINT message,float x,float y)
{
    if(!GridEditing())return false;
    if(GridSizingPointer(message,x,y))return true;
    if(gridChrome[1].layer&&(message==WM_MOUSEMOVE||message==WM_MOUSELEAVE)){
        auto const &sample=gridChrome[1];auto const &dock=sample.last;
        float px=x*dpi/96,py=y*dpi/96,axis=-FLT_MAX;
        if(message==WM_MOUSEMOVE&&sample.Contains(px,py))
            axis=dock.Vertical()?py-dock.bounds.top:px-dock.bounds.left;
        if(axis!=gridDockHoverAxis){
            if(axis!=-FLT_MAX&&gridDockHoverAxis==-FLT_MAX&&hwnd){
                TRACKMOUSEEVENT tracking{sizeof(tracking),TME_LEAVE,hwnd,0};TrackMouseEvent(&tracking);
            }
            gridDockHoverAxis=axis;SyncGridChrome();
        }
        return true;
    }
    if(gridBarCollapsing&&message==WM_LBUTTONDOWN)return true;
    if(message==WM_LBUTTONDOWN){
        if(GridNumberEditing()&&edit){SaveRename();return true;}
        if(gridLayer&&!gridBarHidden)FinishGridMotion();
        app.inputEpoch++;SetFocus(hwnd);
        for(auto const &button:gridButtons)if(Inside(button.second,x,y)){if(gridEnabled.contains(button.first)){focusKey=button.first;GridAction(button.first);NotifyFocus();}return true;}
        if(!gridBarHidden&&Inside(gridPanel,x,y))return true;
        if(!gridBusy)GridAction(L"grid:toggle");return true;
    }
    return message==WM_LBUTTONUP||message==WM_LBUTTONDBLCLK||message==WM_MOUSEMOVE||message==WM_RBUTTONDOWN||message==WM_RBUTTONUP||message==WM_CONTEXTMENU||message==WM_MOUSEWHEEL||message==WM_MBUTTONDOWN;
}
inline void Window::PaintGridLines(ID2D1DeviceContext *c)
{
    if(!gridPreview)return;
    auto const &b=*gridPreview;NativePaint p(c,app.graphics,Preview70Theme::systemDark);
    bool overflow=Num(gridEdit,L"overflow")>0;
    auto ink=D2D1::ColorF(p.theme.dark?0x0a0e16:0xffffff,.88f);
    // Keep a visible edge when the wallpaper is close to the stroke color.
    auto surface=p.theme.dark?D2D1::ColorF(0xffffff,.08f):D2D1::ColorF(0,.04f);
    constexpr float stroke=1.5f;
    float right=b.originX+b.gridColumns*b.stepX;
    com_ptr<ID2D1Factory> factory;c->GetFactory(factory.put());
    com_ptr<ID2D1StrokeStyle> dashed;
    auto style=D2D1::StrokeStyleProperties();
    style.dashStyle=D2D1_DASH_STYLE_CUSTOM;
    float pattern[]={4/stroke,3/stroke};
    check_hresult(factory->CreateStrokeStyle(style,pattern,2,dashed.put()));
    auto draw=[&](Place const &slot,D2D1_COLOR_F edge,bool fill){
        auto r=NativeDesktopPlacement::Cell(b,slot);
        if(r.right-r.left<.5f||r.bottom-r.top<.5f)return;
        float radius=NativeDesktopPlacement::GridRadius(r);
        if(fill)p.Fill(r,surface,radius);
        NativeCornerGeometry::StrokeRounded(c,NativeContour::Inset(r,radius,stroke/2),p.Color(edge),stroke,dashed.get());
    };
    // Keep dense drafts bounded by visible pixels. Subpixel cells are sampled
    // as grid lines; saved counts and hit geometry keep their exact values.
    if(static_cast<long long>(b.gridColumns)*b.gridRows<=8192&&b.stepX>=3&&b.stepY>=3){
        int x0=std::max(0,static_cast<int>(std::floor(-b.originX/b.stepX))),y0=std::max(0,static_cast<int>(std::floor(-b.originY/b.stepY)));
        int x1=static_cast<int>(std::min<double>(b.gridColumns,std::ceil((width-b.originX)/b.stepX))),
            y1=static_cast<int>(std::min<double>(b.gridRows,std::ceil((height-b.originY)/b.stepY)));
        for(int y=y0;y<y1;y++)for(int x=x0;x<x1;x++)draw({x,y,1,1},ink,true);
    }else{
        auto lines=[&](bool vertical){double step=vertical?b.stepX:b.stepY,origin=vertical?b.originX:b.originY;
            double count=vertical?b.gridColumns:b.gridRows,limit=vertical?width:height;
            if(!(step>0)||!std::isfinite(step))return;
            double stride=std::max(1.,std::ceil(8/step));
            double first=std::max(0.,std::ceil(-origin/step/stride)*stride),last=std::min(count,std::floor((limit-origin)/step));
            for(double index=first;index<=last;index+=stride){float v=static_cast<float>(origin+index*step);
                if(vertical)p.Line(v,std::max(0.f,b.originY),v,std::min(height,b.originY+b.gridRows*b.stepY),ink,1);
                else p.Line(std::max(0.f,b.originX),v,std::min(width,right),v,ink,1);}
        };lines(true);lines(false);
    }
    auto occupied=ink;occupied.a=1.f;
    for(auto const &[key,slot]:b.positions)
        if(overflow||slot.w>1||slot.h>1)draw(slot,overflow?p.theme.Danger():occupied,false);
    // Bands represent the true workspace margins; their preview width is 90%.
    float leftEdge=b.originX-static_cast<float>(Num(gridEdit,L"paddingX")),rightEdge=leftEdge+static_cast<float>(Num(gridEdit,L"workspaceWidth"));
    p.Fill({leftEdge,0,b.originX,height},D2D1::ColorF(0x3987db,.10f),0);
    p.Fill({right,0,rightEdge,height},D2D1::ColorF(0x3987db,.10f),0);
    auto stripe=p.Color(D2D1::ColorF(0x3987db,.22f));
    c->PushAxisAlignedClip({leftEdge,0,b.originX,height},D2D1_ANTIALIAS_MODE_ALIASED);
    for(float y=-width;y<height+width;y+=12)c->DrawLine({leftEdge,y},{b.originX,y+b.originX-leftEdge},stripe,1);
    c->PopAxisAlignedClip();c->PushAxisAlignedClip({right,0,rightEdge,height},D2D1_ANTIALIAS_MODE_ALIASED);
    for(float y=-width;y<height+width;y+=12)c->DrawLine({right,y},{rightEdge,y+rightEdge-right},stripe,1);
    c->PopAxisAlignedClip();
}
inline D2D1_RECT_F Window::GridPanelBounds()const {
    D2D1_RECT_F space{0,0,width,height};
    MONITORINFO monitor{sizeof(monitor)};POINT origin{};
    if(hwnd&&GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&monitor)&&ClientToScreen(hwnd,&origin)){
        float units=96/dpi;
        D2D1_RECT_F work{std::max(0.f,(monitor.rcWork.left-origin.x)*units),std::max(0.f,(monitor.rcWork.top-origin.y)*units),
            std::min(width,(monitor.rcWork.right-origin.x)*units),std::min(height,(monitor.rcWork.bottom-origin.y)*units)};
        if(work.right>work.left&&work.bottom>work.top)space=work;
    }
    float w=std::min(620.f,std::max(1.f,space.right-space.left-24));
    // Both tabs share the same work-area center and panel envelope.
    float h=80+NativeGridSizingBodyHeight(w<580)+42;
    if(!gridError.empty()||gridEdit&&!Str(gridEdit,L"warning").empty())h+=22;
    h=std::min(h,std::max(1.f,space.bottom-space.top-24));
    float x=(space.left+space.right)/2,y=(space.top+space.bottom)/2;
    return {x-w/2,y-h/2,x+w/2,y+h/2};
}
inline void Window::PaintGridEditor(ID2D1DeviceContext *c,D2D1_RECT_F bounds)
{
    gridButtons.clear();gridControls.clear();gridEnabled.clear();
    if(!GridEditing()||gridBarHidden)return;
    NativePaint p(c,app.graphics,Preview70Theme::systemDark);
    gridPanel=bounds;float left=bounds.left,top=bounds.top,w=bounds.right-left,h=bounds.bottom-top;bool narrow=w<580;
    bool glass=!NativeLowPower(app.model)&&(gridBackdrop||materialPreview);
    p.Material(gridPanel,NativeMaterial::Panel,glass,16);
    if(!gridEdit){p.Text(gridError.empty()?L"正在读取桌面图标设置…":gridError,{left+16,top+8,left+w-16,top+40},13,p.theme.Ink());return;}
    auto number=[](double n){wchar_t text[40];swprintf_s(text,L"%.1f",n);return std::wstring(text);};
    auto integer=[&](wchar_t const *key){return std::to_wstring(static_cast<int>(Num(gridEdit,key)));};
    NativeGridEditorControls controls{*this,p};
    auto button=[&](std::wstring id,std::wstring label,D2D1_RECT_F rect,bool enabled=true,bool chosen=false,bool clear=false){controls.Button(std::move(id),std::move(label),rect,enabled,chosen,clear);};
    p.Text(L"桌面图标设置",{left+16,top+12,left+w-180,top+38},17,p.theme.Ink(),600);
    button(L"grid:cancel",L"取消",{left+w-150,top+10,left+w-84,top+36},true,false,true);
    button(L"grid:done",L"完成",{left+w-76,top+10,left+w-16,top+36},Bool(gridEdit,L"canCommit"),true);
    button(L"grid:tab-grid",L"图标网格",{left+16,top+43,left+(w-8)/2,top+71},true,!gridSizingTab);
    button(L"grid:tab-bars",Bool(gridEdit,L"primaryDisplay",true)?L"Bar 与 Dock · 主屏":L"Bar 与 Dock · 副屏",{left+(w+8)/2,top+43,left+w-16,top+71},true,gridSizingTab);
    auto warning=gridError.empty()?Str(gridEdit,L"warning"):gridError;
    float bodyTop=top+80,bodyBottom=gridPanel.bottom-(warning.empty()?42:64);
    float bodyHeight=gridSizingTab?NativeGridSizingBodyHeight(narrow):(narrow?365.f:205.f);
    gridPanelScrollMax=std::max(0.f,bodyHeight-std::max(1.f,bodyBottom-bodyTop));gridPanelScroll=std::clamp(gridPanelScroll,0.f,gridPanelScrollMax);
    controls.body=true;controls.clip={left+8,bodyTop,left+w-8,std::max(bodyTop,bodyBottom)};c->PushAxisAlignedClip(controls.clip,D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    if(gridSizingTab){PaintNativeGridSizing(*this,controls,left,bodyTop-gridPanelScroll,w);}
    else{
    ReleaseGridSliders();
    top=bodyTop-52-gridPanelScroll;
    auto stepper=[&](bool column,float y){
        float x=left+48,control=180;auto key=column?L"columns":L"rows";
        p.Text(column?L"列数":L"行数",{left+16,y,left+44,y+27},13,p.theme.Muted(),500);
        p.Fill({x,y,x+control,y+28},p.theme.Raised(),7);
        button(column?L"grid:col-minus":L"grid:row-minus",L"−",{x,y,x+36,y+28},Num(gridEdit,key)>1,false,true);
        button(column?L"grid:columns":L"grid:rows",integer(key),{x+36,y,x+control-36,y+28},true,false,true);
        button(column?L"grid:col-plus":L"grid:row-plus",L"+",{x+control-36,y,x+control,y+28},Num(gridEdit,key)<INT_MAX,false,true);
        auto side=Str(gridEdit,column?L"columnSide":L"rowSide");
        std::vector<std::pair<std::wstring,std::wstring>> sides=column?std::vector<std::pair<std::wstring,std::wstring>>{{L"split",L"两侧"},{L"left",L"左侧"},{L"right",L"右侧"}}:std::vector<std::pair<std::wstring,std::wstring>>{{L"split",L"两端"},{L"top",L"顶部"},{L"bottom",L"底部"}};
        float sx=x;for(auto const &[value,label]:sides){button(std::wstring(column?L"grid:col-side:":L"grid:row-side:")+value,label,{sx,y+34,sx+control/3,y+60},true,side==value);sx+=control/3;}
    };
    stepper(true,top+52);stepper(false,top+126);
    float statsX=narrow?left+16:left+270,statsY=narrow?top+226:top+52,dy=narrow?17.f:22.f,valueX=statsX+64;
    if(!narrow)p.Line(left+248,top+48,left+248,top+h-40,p.theme.Gray(900,.12f));
    auto stat=[&](std::wstring label,std::wstring value,bool strong=false){p.Text(label,{statsX,statsY,valueX-4,statsY+dy},11.5f,p.theme.Muted());p.Text(value,{valueX,statsY,left+w-16,statsY+dy},11.5f,p.theme.Ink(),strong?600:400);statsY+=dy;};
    stat(L"网格",integer(L"columns")+L" × "+integer(L"rows"),true);
    stat(L"格子",number(Num(gridEdit,L"cell"))+L" DIP",true);
    stat(L"图标",number(Num(gridEdit,L"icon"))+L" DIP · 字号 "+number(Num(gridEdit,L"font")));
    stat(L"可用区",integer(L"workspaceWidth")+L" × "+integer(L"workspaceHeight")+L" · 缩放 "+std::to_wstring(static_cast<int>(Num(gridEdit,L"scale")*100))+L"%（只读）");
    stat(L"真实边距",number(Num(gridEdit,L"paddingX"))+L" / "+number(Num(gridEdit,L"paddingY")));
    stat(L"预留边距",number(width*.05+Num(gridEdit,L"paddingX")*.9)+L" / "+number(height*.05+Num(gridEdit,L"paddingY")*.9));
    stat(L"占用",integer(L"usedColumns")+L" 列 × "+integer(L"usedRows")+L" 行 · "+integer(L"pageCount")+L" 页（共用行列）");
    stat(L"增量",L"+1 列 → "+integer(L"nextColumnCell")+L" DIP · +1 行 → "+integer(L"nextRowCell")+L" DIP");
    button(L"grid:reset",L"恢复 14 × 9",{left+16,top+197,left+124,top+221},true,false,true);
    if(Num(gridEdit,L"fillColumns")>Num(gridEdit,L"columns"))button(L"grid:fill",L"加到 "+integer(L"fillColumns")+L" 列",{left+130,top+197,left+236,top+221},true,false,true);
    }
    c->PopAxisAlignedClip();controls.body=false;
    float footer=gridPanel.bottom-32;
    if(!warning.empty()&&!Str(gridEdit,L"warningPageId").empty())warning=L"第 "+std::to_wstring(static_cast<int>(Num(gridEdit,L"pageIndex",1)))+L" 页 · "+warning;
    if(!warning.empty())p.Text(warning,{left+16,footer-22,left+w-16,footer},10.5f,D2D1::ColorF(0xe35845),400,DWRITE_TEXT_ALIGNMENT_LEADING,0,true);
    p.Line(left,footer-5,left+w,footer-5,p.theme.Gray(900,.10f));
    p.Text(gridSizingTab?(gridPanelScrollMax>0?L"实时预览 · 完成保存 · Esc 取消 · 滚轮查看":L"实时预览 · 完成保存 · Esc 取消"):(narrow?L"Enter 完成 · Esc 取消 · 滚轮查看":L"← → 调列数 · ↑ ↓ 调行数 · Enter 完成 · Esc 取消 · 滚轮查看"),{left+16,footer,left+w-16,gridPanel.bottom-4},10.5f,p.theme.Muted(),400,DWRITE_TEXT_ALIGNMENT_LEADING,0,true);
}
