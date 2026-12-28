#pragma once
// Native rows only; no HTML runtime. Existing capture and command routes stay owned by the adapter.
inline float NativePopup::NotificationDesiredHeight()const{
    return std::max(functionalTop+NativeNotificationLayout::Empty,functionalExtent)+NativeNotificationLayout::Drawer(Bool(Data(),L"quietExpanded"),Bool(Data(),L"quietSchedule"))+NativeNotificationLayout::Footer+8;
}
inline void NativePopup::LayoutNotificationPanel(){
    using namespace NativeNotificationLayout;
    functionalFrames.clear();functionalSections.clear();functionalPinned.clear();notificationPreviewRects.clear();ReadNotificationCaptures();
    functionalTop=58;float left=24,right=width-24,footer=height-54;
    float drawer=Drawer(Bool(Data(),L"quietExpanded"),Bool(Data(),L"quietSchedule"));
    drawer=std::min(drawer,std::max(0.f,footer-functionalTop-56));
    quietDrawer=drawer>0?D2D1::RectF(16,footer-Gap-drawer,width-16,footer-Gap):D2D1_RECT_F{};
    functionalBottom=std::max(functionalTop,drawer>0?quietDrawer.top-Gap:footer-Gap);
    quietScrollMax=std::max(0.f,Drawer(Bool(Data(),L"quietExpanded"),Bool(Data(),L"quietSchedule"))-drawer);
    quietScroll=std::clamp(quietScroll,0.f,quietScrollMax);
    for(auto &row:rows){row.offscreen=true;row.rect={};}
    auto find=[&](std::wstring const&id)->PopupRow*{auto f=std::find_if(rows.begin(),rows.end(),[&](auto const&r){return r.id==id;});return f==rows.end()?nullptr:&*f;};
    auto place=[&](std::wstring const&id,D2D1_RECT_F box,bool pin=true){if(auto r=find(id)){r->rect=box;r->offscreen=false;if(pin)functionalPinned.insert(id);}};
    auto foot=FooterBounds(left,right,footer,width<280?4.f:NativeContextStyle::TextWidth(app.graphics,Ui(L"免打扰",L"Quiet"),13,500));
    place(L"focus",foot.manual);place(L"windows-notifications",foot.windows);place(L"quiet-settings",foot.arrow);
    if(find(L"clear"))place(L"clear",{right-30,20,right,50});
    float y=functionalTop;
    for(auto &row:rows){
        if(functionalPinned.contains(row.id)||row.id==L"notification-settings"||row.id.starts_with(L"quiet-")||row.id.starts_with(L"dismiss:")||row.control==L"capture-preview")continue;
        float h=48;
        if(row.id.starts_with(L"notification:")){
            bool image=captureNoticeRows.contains(row.id);auto meta=NativeCenterMetadata(*this,row.id);
            bool icon=!Str(meta,L"iconUmid").empty()||!Str(meta,L"image").empty(),time=!NativeNoticeClock(meta).empty(),action=find(L"dismiss:"+row.id.substr(13))!=nullptr;
            auto box=Notice({left,y,right,y+80},icon,time,action);
            auto preview=image?NativeNoticePreviewBounds({left,y,right,y+80},true,box.contentTop):D2D1_RECT_F{};
            box=Notice({left,y,right,y+80},icon,time,action,preview);
            auto [title,body]=NativeNoticeText(row.detail);float textWidth=std::max(1.f,box.body.right-box.body.left);
            h=std::max(std::max(80.f,image?box.contentTop+NativePanelLayout::TextVertical*2+std::max(0.f,preview.right-preview.left)*.75f:0.f),NativePanelLayout::TextVertical*2+box.contentTop+NativeNoticeHeight(app.graphics,title,textWidth,NativePanelType::Body,600)+NativeNoticeHeight(app.graphics,body,textWidth,NativePanelType::Body)+(body.empty()?0:NativePanelLayout::NestedGap));
            row.rect={left,y,right,y+h};row.offscreen=false;
            if(image)notificationPreviewRects[row.id]=NativeNoticePreviewBounds(row.rect,true,box.contentTop);
            auto full=Notice(row.rect,icon,time,action,image?notificationPreviewRects[row.id]:D2D1_RECT_F{});
            if(full.action.right>full.action.left)place(L"dismiss:"+row.id.substr(13),full.action,false);
            functionalFrames.push_back({row.rect,row.id});y+=h+Gap;
        }else{row.rect={left,y,right,y+(row.detail.empty()?48.f:70.f)};row.offscreen=false;y=row.rect.bottom+Gap;}
    }
    functionalExtent=std::max(functionalTop+Empty,y);functionalOverflow=std::max(0.f,functionalExtent-functionalBottom);scroll=std::clamp(scroll,0,int(std::ceil(functionalOverflow/56)));float offset=std::min(scroll*56.f,functionalOverflow);
    for(auto &row:rows)if(!row.offscreen&&!functionalPinned.contains(row.id)){row.rect.top-=offset;row.rect.bottom-=offset;row.offscreen=row.rect.bottom<=functionalTop||row.rect.top>=functionalBottom;}
    for(auto &frame:functionalFrames){frame.rect.top-=offset;frame.rect.bottom-=offset;}
    for(auto &[_,box]:notificationPreviewRects){box.top-=offset;box.bottom-=offset;}
    if(drawer>0){
        float top=quietDrawer.top+4-quietScroll,inner=quietDrawer.left+10,r=quietDrawer.right-10;
        place(L"quiet-game",{inner,top+22,r,top+64});place(L"quiet-schedule",{inner,top+64,r,top+106});
        if(Bool(Data(),L"quietSchedule")){
            for(bool end:{false,true}){std::wstring prefix=end?L"quiet-end":L"quiet-start";float yy=top+106+(end?32:0),x=inner+2+29;
                float endX=std::max(x,r-(Num(Data(),L"quietEnd")<Num(Data(),L"quietStart")?28:0));
                place(prefix+L":hour-dec",ClockField(x,endX,yy,0));place(prefix+L":hour",ClockField(x,endX,yy,1));place(prefix+L":hour-inc",ClockField(x,endX,yy,2));
                place(prefix+L":minute-dec",ClockField(x,endX,yy,3));place(prefix+L":minute",ClockField(x,endX,yy,4));place(prefix+L":minute-inc",ClockField(x,endX,yy,5));}
            float x=inner+31,yy=top+170,cell=std::max(0.f,(r-x-12)/7);for(int d=0;d<7;d++)place(L"quiet-day:"+std::to_wstring(d),{x+d*(cell+2),yy+4,x+d*(cell+2)+cell,yy+28});
        }
        float setting=top+106+(Bool(Data(),L"quietSchedule")?96:0);
        place(L"notification-settings",{inner,setting,r,setting+38});
        for(auto &row:rows)if(row.id.starts_with(L"quiet-")&&row.id!=L"quiet-settings"||row.id==L"notification-settings"){
            if(row.rect.right<=row.rect.left)continue;row.offscreen=row.rect.bottom<=quietDrawer.top||row.rect.top>=quietDrawer.bottom;
        }
    }
    LayoutNotificationCaptures();
    if(!quietHold.id.empty()){auto r=find(quietHold.id);if(!r||r->offscreen||!r->enabled)StopQuietHold();}
}
inline void NativePopup::PaintNotificationPanel(ID2D1DeviceContext *c){
    NativePaint p(c,app.graphics,dark);auto&t=p.theme;PaintPanelSurface(c);NativeContour::RoundedLayer panel(app.graphics,c,MaterialBounds(),MaterialRadius());
    p.PanelHeading(Ui(L"通知中心",L"Notifications"),{24,20,std::max(24.f,width-62),48});
    if(quietDrawer.right>quietDrawer.left){
        float radius=NativeContour::NestedRadius(MaterialBounds(),MaterialRadius(),quietDrawer);p.Fill(quietDrawer,t.SectionFilm(),radius);
        NativeContour::RoundedLayer drawer(app.graphics,c,quietDrawer,radius);
        p.Text(Ui(L"免打扰时段",L"Quiet hours"),{quietDrawer.left+10,quietDrawer.top+4-quietScroll,quietDrawer.right-10,quietDrawer.top+26-quietScroll},12,t.MaterialMuted(),600);
        float top=quietDrawer.top+110-quietScroll;
        if(Bool(Data(),L"quietSchedule")){
            for(bool end:{false,true}){float y=top+(end?32:0);p.Text(end?Ui(L"结束",L"End"):Ui(L"开始",L"Start"),{quietDrawer.left+12,y,quietDrawer.left+38,y+32},12,t.MaterialMuted());float x=quietDrawer.left+41,endX=std::max(x,quietDrawer.right-10-(Num(Data(),L"quietEnd")<Num(Data(),L"quietStart")?28:0)),scale=std::clamp((endX-x)/171.f,0.f,1.f);p.Text(L":",{x+83*scale,y+4,x+88*scale,y+28},12,t.MaterialMuted(),400,DWRITE_TEXT_ALIGNMENT_CENTER);}
            p.Text(Ui(L"重复",L"Days"),{quietDrawer.left+12,top+64,quietDrawer.left+38,top+96},12,t.MaterialMuted());
            if(Num(Data(),L"quietEnd")<Num(Data(),L"quietStart"))p.Text(Ui(L"次日",L"+1d"),{std::min(quietDrawer.right-8,quietDrawer.left+41+171*std::clamp((quietDrawer.right-10-28-(quietDrawer.left+41))/171.f,0.f,1.f)+8),top+32,quietDrawer.right-8,top+64},10,t.MaterialMuted());
        }
    }
    // Preserve the existing notification-list separators and scrollbar.
    c->PushAxisAlignedClip({14,functionalTop,width-14,functionalBottom},D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    for(size_t i=1;i<functionalFrames.size();++i){auto b=functionalFrames[i].rect;p.Line(b.left,b.top-7,b.right,b.top-7,t.Edge(),.5f);}
    c->PopAxisAlignedClip();
    for(size_t i=0;i<rows.size();i++){auto const&r=rows[i];if(r.offscreen)continue;auto b=r.rect;auto region=InteractionRegion(int(i));auto paintRegion=region;paintRegion.enabled=true;if(!paintRegion.Valid())continue;NativeInteractionClip rowClip(app.graphics,c,paintRegion);auto content=NativePanelLayout::Content(b);auto ink=r.enabled?t.Ink():t.MaterialMuted();
        bool quiet=r.id.starts_with(L"quiet-")&&r.id!=L"quiet-settings"||r.id==L"notification-settings";
        std::optional<NativeContour::RoundedLayer> drawer;if(quiet)drawer.emplace(app.graphics,c,quietDrawer,NativeContour::NestedRadius(MaterialBounds(),MaterialRadius(),quietDrawer));
        if(r.id==L"clear"){PaintDividerFeedback(p,int(i));p.Icon(L"trash-2",NativePanelIcons::Bounds(b),ink);continue;}
        if(r.id==L"focus"||r.id==L"windows-notifications"||r.id==L"quiet-settings"){
            p.RegionFill(region,r.id==L"focus"&&r.active?t.Accent():r.id==L"quiet-settings"&&r.active?D2D1::ColorF(t.Accent().r,t.Accent().g,t.Accent().b,.13f):t.SectionFilm());PaintDividerFeedback(p,int(i));
            if(r.id==L"focus"){if(b.right-b.left+.01f<NativeContextStyle::TextWidth(app.graphics,r.label,13,500)+34){p.Icon(L"moon",NativePanelIcons::Bounds(b),r.active?t.OnAccent():ink);continue;}p.Icon(L"moon",{b.left+10,b.top+11,b.left+25,b.top+26},r.active?t.OnAccent():ink);p.Text(r.label,{b.left+29,b.top,b.right-4,b.bottom},13,r.active?t.OnAccent():ink,500);}
            else if(r.id==L"quiet-settings")p.Icon(r.active?L"up":L"down",NativePanelIcons::Bounds(b),t.Accent());else if(b.right-b.left<64)p.Icon(L"panel-top",NativePanelIcons::Bounds(b),ink);
            else p.Text(width<280?Ui(L"通知中心",L"Center"):r.label,content,13,ink,500,DWRITE_TEXT_ALIGNMENT_CENTER);continue;
        }
        if(r.id==L"quiet-game"||r.id==L"quiet-schedule"){
            PaintDividerFeedback(p,int(i));p.Icon(r.id==L"quiet-game"?L"gamepad-2":L"clock",{b.left+2,b.top+12,b.left+20,b.top+30},t.MaterialMuted());
            p.Text(r.label,{b.left+28,b.top,b.right-54,b.bottom},14,ink,500);PaintToggle(p,r,{b.right-48,b.top+10.5f,b.right-12,b.top+31.5f});continue;
        }
        if(r.id.starts_with(L"quiet-day:")||r.control==L"notification-step"||r.control==L"text"&&r.id.starts_with(L"quiet-")){
            p.RegionFill(region,r.active?t.Accent():t.Gray(900,.055f));PaintDividerFeedback(p,int(i));
            std::wstring label=r.id.starts_with(L"quiet-day:")?r.label.substr(2):r.control==L"notification-step"?(r.id.ends_with(L"-dec")?L"−":L"+"):(int(r.value)<10?L"0":L"")+std::to_wstring(int(r.value));
            p.Text(label,b,r.id.starts_with(L"quiet-day:")?11:13,r.active?t.OnAccent():ink,500,DWRITE_TEXT_ALIGNMENT_CENTER);if(r.id==quietEditing)PaintEdit(p,r,7);continue;
        }
        if(r.id==L"notification-settings"){p.Line(b.left,b.top,b.right,b.top,t.Edge());PaintDividerFeedback(p,int(i));p.Text(r.label,{b.left,b.top,b.right-20,b.bottom},13,t.MaterialMuted());p.Icon(L"right",{b.right-16,b.top+12,b.right-2,b.top+26},t.MaterialMuted());continue;}
        if(r.id.starts_with(L"dismiss:")){PaintDividerFeedback(p,int(i));p.Icon(L"x",NativePanelIcons::Bounds(b),t.MaterialMuted());continue;}
        if(r.control==L"capture-preview"){PaintCapturePreview(p,r);continue;}
        if(r.id.starts_with(L"notification:")){
            PaintDividerFeedback(p,int(i));auto meta=NativeCenterMetadata(*this,r.id);auto time=NativeNoticeClock(meta);
            bool icon=!Str(meta,L"iconUmid").empty()||!Str(meta,L"image").empty(),action=std::any_of(rows.begin(),rows.end(),[&](auto const&v){return v.id==L"dismiss:"+r.id.substr(13);});
            auto box=NativeNotificationLayout::Notice(b,icon,!time.empty(),action,notificationPreviewRects.contains(r.id)?notificationPreviewRects[r.id]:D2D1_RECT_F{});
            if(icon&&!appearanceIcons.Draw(c,r.id,box.icon))p.Icon(L"notifications",box.icon,t.MaterialMuted());
            auto appTitle=p.CardTextLayout(r.label,box.title,NativePanelType::Body,600,DWRITE_TEXT_ALIGNMENT_LEADING,0,false,1);
            if(appTitle)c->DrawTextLayout(NativePaint::CardTextOrigin(appTitle.get(),box.title),appTitle.get(),p.Color(t.MaterialMuted()),D2D1_DRAW_TEXT_OPTIONS_CLIP);
            if(!time.empty())p.Text(time,box.time,NativePanelType::Caption,t.MaterialMuted(),400,DWRITE_TEXT_ALIGNMENT_TRAILING);
            auto [title,body]=NativeNoticeText(r.detail);float titleHeight=NativeNoticeHeight(app.graphics,title,std::max(1.f,box.body.right-box.body.left),NativePanelType::Body,600);
            float titleTop=box.body.top;
            p.Text(title,{box.body.left,titleTop,box.body.right,titleTop+titleHeight},NativePanelType::Body,ink,600,DWRITE_TEXT_ALIGNMENT_LEADING,0,true);
            if(!body.empty())p.Text(body,{box.body.left,titleTop+titleHeight+NativePanelLayout::NestedGap,box.body.right,box.body.bottom},NativePanelType::Body,ink,400,DWRITE_TEXT_ALIGNMENT_LEADING,0,true);continue;
        }
        p.Text(r.label,content,13,ink,500,DWRITE_TEXT_ALIGNMENT_CENTER,0,true);
    }
    if(std::none_of(rows.begin(),rows.end(),[](auto const&r){return r.id.starts_with(L"notification:")||r.id==L"authorize";})){
        float cy=(functionalTop+functionalBottom)/2;p.Icon(L"bell",{width/2-11,cy-28,width/2+11,cy-6},t.MaterialMuted());p.Text(Ui(L"暂无通知",L"No notifications"),{24,cy+5,width-24,cy+29},14,t.MaterialMuted(),500,DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    if(functionalOverflow>.5f){float view=functionalBottom-functionalTop,thumb=std::max(24.f,view*view/(view+functionalOverflow)),offset=std::min(scroll*56.f,functionalOverflow);float top=functionalTop+(view-thumb)*offset/functionalOverflow;p.Fill({width-16,top,width-13,top+thumb},t.Gray(900,.25f),1.5f);}
}

inline void NativePopup::StopQuietHold(bool finish){
    bool captured=quietHold.owned||!quietHold.id.empty();quietHold.Stop(finish);if(hwnd)KillTimer(hwnd,QuietRepeatTimer);
    if(hwnd&&captured&&GetCapture()==hwnd)ReleaseCapture();
}
inline void NativePopup::BeginQuietInput(PopupRow const&row){
    if(!NotificationDrawer()||row.offscreen||!row.enabled||!NativeNotificationLayout::TimeField(row.id))return;
    CommitQuietInput(true);StopQuietHold(true);quietEditing=row.id;
    auto edit=EnsureInput(row);SetWindowLongPtrW(edit,GWL_STYLE,GetWindowLongPtrW(edit,GWL_STYLE)|ES_NUMBER|ES_CENTER);SendMessageW(edit,EM_SETLIMITTEXT,2,0);
    quietCommitting=true;SetWindowTextW(edit,std::to_wstring(int(row.value)).c_str());quietCommitting=false;Draw();
    if(IsWindowVisible(edit)){SetFocus(edit);SendMessageW(edit,EM_SETSEL,0,-1);}
}
inline void NativePopup::CommitQuietInput(bool save){
    if(quietEditing.empty()||quietCommitting)return;auto id=std::exchange(quietEditing,L"");
    auto found=std::find_if(rows.begin(),rows.end(),[&](auto const&r){return r.id==id;});auto input=edits.find(id);
    if(found==rows.end()||input==edits.end())return;auto row=*found;
    wchar_t text[4]{};GetWindowTextW(input->second,text,4);int number=text[0]?_wtoi(text):int(row.value);number=std::clamp(number,0,id.ends_with(L":hour")?23:59);
    quietCommitting=true;ShowInput(id,false);quietCommitting=false;
    if(save&&visible&&!closing&&!dismissing&&row.enabled&&number!=int(row.value))Command(row,number);
    if(visible&&!closing&&!dismissing)Draw();
}
inline void NativePopup::CancelQuietInput(){CommitQuietInput(false);}
inline bool NativePopup::NormalizeQuietInput(HWND edit){
    if(!NotificationDrawer())return false;
    auto input=std::find_if(edits.begin(),edits.end(),[&](auto const&e){return e.second==edit&&NativeNotificationLayout::TimeField(e.first);});if(input==edits.end())return false;
    if(quietCommitting)return true;
    wchar_t text[4]{};GetWindowTextW(edit,text,4);std::wstring digits;for(wchar_t ch:text)if(ch>=L'0'&&ch<=L'9'&&digits.size()<2)digits+=ch;
    if(digits!=text){quietCommitting=true;SetWindowTextW(edit,digits.c_str());SendMessageW(edit,EM_SETSEL,digits.size(),digits.size());quietCommitting=false;}
    return true;
}
inline bool NativePopup::QuietEditMessage(HWND edit,UINT message,WPARAM key){
    if(!NotificationDrawer())return false;
    auto field=std::find_if(edits.begin(),edits.end(),[&](auto const&e){return e.second==edit&&NativeNotificationLayout::TimeField(e.first);});if(field==edits.end())return false;
    if(message==WM_KEYDOWN&&(key==VK_RETURN||key==VK_ESCAPE)){CommitQuietInput(key==VK_RETURN);SetFocus(hwnd);return true;}
    if(message==WM_CHAR&&(key==VK_RETURN||key==VK_ESCAPE||key>=32&&(key<L'0'||key>L'9')))return true;
    if(message==WM_KILLFOCUS&&quietEditing==field->first&&!quietCommitting)CommitQuietInput(true);
    return false;
}
inline bool NativePopup::QuietPointer(UINT message,WPARAM keys,LPARAM position){
    if(!NotificationDrawer())return false;
    if(message==WM_DESTROY||message==WM_NCDESTROY||message==WM_CANCELMODE||message==WM_DPICHANGED||message==WM_SHOWWINDOW&&!keys||
       message==WM_KEYDOWN&&keys==VK_ESCAPE||message==WM_ACTIVATE&&LOWORD(keys)==WA_INACTIVE&&!InputFamily(reinterpret_cast<HWND>(position))){StopQuietHold(true);if(message==WM_DESTROY||message==WM_NCDESTROY)CancelQuietInput();else CommitQuietInput(true);return false;}
    if(message==WM_CAPTURECHANGED){quietHold.Stop();if(hwnd)KillTimer(hwnd,QuietRepeatTimer);return false;}
    if(message==WM_TIMER&&keys==QuietRepeatTimer){
        auto row=std::find_if(rows.begin(),rows.end(),[&](auto const&r){return r.id==quietHold.id&&r.enabled&&!r.offscreen;});
        if(row==rows.end()||!visible||dismissing||resizeInputsBlocked||GetCapture()!=hwnd){StopQuietHold();return true;}
        if(quietHold.Due(GetTickCount64())){Command(*row);SetTimer(hwnd,QuietRepeatTimer,60,nullptr);}return true;
    }
    if(message==WM_LBUTTONUP&&quietHold.owned){StopQuietHold(true);return true;}
    POINT point{GET_X_LPARAM(position),GET_Y_LPARAM(position)};
    if(message==WM_MOUSEWHEEL)ScreenToClient(hwnd,&point);
    float x=point.x*96/dpi-contentX,y=point.y*96/dpi-contentY;
    if(message==WM_MOUSEMOVE&&!quietHold.id.empty()){
        auto row=std::find_if(rows.begin(),rows.end(),[&](auto const&r){return r.id==quietHold.id;});if(row==rows.end()||!InteractionRegion(int(row-rows.begin())).Contains(x,y))StopQuietHold();return false;
    }
    if(message==WM_MOUSEWHEEL&&quietScrollMax>0&&Inside(quietDrawer,x,y)){
        StopQuietHold(true);CommitQuietInput(true);quietScroll=std::clamp(quietScroll-GET_WHEEL_DELTA_WPARAM(keys)/120.f*32,0.f,quietScrollMax);BuildRows();Draw();return true;
    }
    if(message==WM_LBUTTONDOWN){
        StopQuietHold(true);int index=Hit(point.x*96/dpi,point.y*96/dpi);if(index<0)return false;
        auto row=rows[index];if(row.id!=quietEditing)CommitQuietInput(true);
        if(row.control!=L"notification-step"||!row.enabled||resizeInputsBlocked)return false;
        quietHold.Begin(row.id,GetTickCount64());SetCapture(hwnd);Command(row);if(!SetTimer(hwnd,QuietRepeatTimer,420,nullptr))StopQuietHold();return true;
    }
    if(message==WM_KEYDOWN&&(keys==VK_NEXT||keys==VK_PRIOR)&&focus>=0&&focus<int(rows.size())&&NativeNotificationLayout::DrawerRow(rows[focus].id)){
        quietScroll=std::clamp(quietScroll+(keys==VK_NEXT?64.f:-64.f),0.f,quietScrollMax);BuildRows();Draw();return true;
    }
    return false;
}
