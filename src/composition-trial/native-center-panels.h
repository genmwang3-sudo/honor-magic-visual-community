#pragma once
// Seelen/preview70 organization, painted by the current native host. Only rows
// offered by the adapter invoke commands; device disclosure is local UI state.
inline JsonObject NativeCenterMetadata(NativePopup const &popup,std::wstring const &id)
{
    for(auto const &value:popup.Data().GetNamedArray(L"rows")){auto item=value.GetObject();if(Str(item,L"id")==id)return item;}return JsonObject{};
}
#include "native-notice-text.h"
namespace NativeCenterTile {
inline constexpr float LabelTop=38;
// Reserve two caption lines even when a short status changes to a longer label.
inline constexpr float Height=LabelTop+3*NativePanelType::Caption+NativePanelLayout::TextVertical;
inline D2D1_RECT_F LabelBounds(D2D1_RECT_F tile)
{
    auto box=NativePanelLayout::Content(tile,NativePanelLayout::CompactPadding);
    box.top=std::min(box.bottom,tile.top+LabelTop);
    return box;
}
inline void PaintLabel(NativePaint &paint,std::wstring const &label,D2D1_RECT_F tile,D2D1_COLOR_F ink)
{
    auto box=LabelBounds(tile);
    auto layout=paint.CardTextLayout(label,box,NativePanelType::Caption,500,DWRITE_TEXT_ALIGNMENT_CENTER,0,true,2);
    if(layout)paint.c->DrawTextLayout(NativePaint::CardTextOrigin(layout.get(),box),layout.get(),
        paint.Color(ink),D2D1_DRAW_TEXT_OPTIONS_CLIP);
}
}
inline void NativePopup::LayoutCenterPanel()
{
    if(NotificationDrawer()){LayoutNotificationPanel();return;}
    functionalFrames.clear();functionalSections.clear();functionalPinned.clear();
    auto textWidth=[&](std::wstring const &text,float size,int weight=500){com_ptr<IDWriteTextLayout> layout;check_hresult(app.graphics.text->CreateTextLayout(text.c_str(),static_cast<UINT32>(text.size()),app.graphics.Format(size,false,weight),4096,100,layout.put()));DWRITE_TEXT_METRICS m{};check_hresult(layout->GetMetrics(&m));return m.widthIncludingTrailingWhitespace;};
    float focusWidth=0,clearWidth=0;
    if(kind==L"@magic/notifications")for(auto const &r:rows){if(r.id==L"focus")focusWidth=std::min(width-48,textWidth(r.label,NativePanelType::Body)+20);if(r.id==L"clear")clearWidth=NativePanelIcons::ActionSize;}
    float actionsWidth=focusWidth+clearWidth+(focusWidth&&clearWidth?8:0);
    bool stackedHeader=kind==L"@magic/notifications"&&actionsWidth>width-48-textWidth(Ui(L"通知中心",L"Notifications"),NativePanelType::Title,NativePanelType::TitleWeight)-12;float headerY=stackedHeader?54.f:20.f;
    bool editing=ControlCenterEditing(),modern=ControlCenterHome();
    float left=24,right=width-24,y=stackedHeader?90.f:58.f;
    functionalTop=y;functionalBottom=std::max(y+32,height-(editing?16.f:62.f));
    auto place=[&](PopupRow &r,D2D1_RECT_F rect,bool pin=false){r.rect=rect;r.offscreen=false;if(pin)functionalPinned.insert(r.id);};
    for(auto &r:rows){r.offscreen=true;r.rect={-100,-100,-90,-90};}
    bool quick=kind==L"@magic/quick-settings";
    if(quick){
        bool devices=std::any_of(rows.begin(),rows.end(),[](auto const &r){return r.id.starts_with(L"default:");});
        if(!devices)quickDevices=false;
        if(quickDevices){
            for(auto &r:rows)if(r.id.starts_with(L"default:")){place(r,{left,y,right,y+52});functionalFrames.push_back({r.rect,L""});y+=56;}
        }else{
            if(modern){
                auto rowFor=[&](std::wstring_view id)->PopupRow*{
                    auto row=std::find_if(rows.begin(),rows.end(),[&](auto const &r){return r.id==id;});
                    return row==rows.end()?nullptr:&*row;
                };
                auto section=[&](std::wstring_view id,float rowHeight){
                    if(auto row=rowFor(id)){place(*row,{left,y,right,y+rowHeight});y+=rowHeight+6;}
                };
                auto grid=[&](bool catalog,int columns,float rowHeight){
                    auto ordered=CenterRows(catalog,true);
                    float cell=(right-left-(columns-1)*6)/columns;
                    for(int slot=0;slot<static_cast<int>(ordered.size());++slot){
                        float x=left+slot%columns*(cell+6),top=y+slot/columns*(rowHeight+6);
                        place(rows[ordered[slot]],{x,top,x+cell,top+rowHeight});
                    }
                    if(!ordered.empty())y+=((static_cast<int>(ordered.size())+columns-1)/columns)*(rowHeight+6);
                };
                if(auto edit=rowFor(L"center:edit"))place(*edit,NativePanelLayout::HeaderAction(MaterialBounds()),true);
                float tileStart=y;
                if(editing)section(L"center:added",26);
                section(L"center:empty",44);
                grid(false,4,NativeCenterTile::Height);
                if(editing){
                    section(L"center:available",29);
                    section(L"center:full",36);
                    grid(true,width<300?1:2,44);
                }else if(y>tileStart)
                    functionalFrames.push_back({{left,tileStart,right,y},L""});
            }else{
                constexpr int columns=4;int count=0;float cell=(right-left-(columns-1)*8)/columns,tileHeight=NativeCenterTile::Height;std::vector<PopupRow*> tiles;
                for(auto &r:rows){
                    bool tile=r.control==L"toggle"&&!r.id.starts_with(L"mute:")||r.id==L"quick-network"||r.id==L"quick-bluetooth"||r.id==L"display-settings"||r.id==L"focus-settings";
                    if(tile)tiles.push_back(&r);
                }
                std::stable_partition(tiles.begin(),tiles.end(),[](auto r){return NativeConnectionRow(*r)||r->id==L"quick-network"||r->id==L"quick-bluetooth";});
                    for(auto r:tiles){float x=left+(count%columns)*(cell+8),top=y+(count/columns)*(tileHeight+8);place(*r,{x,top,x+cell,top+tileHeight});if(count%columns==0)functionalFrames.push_back({{left,top,right,top+tileHeight},L""});++count;}
                if(count)y+=std::ceil(count/static_cast<float>(columns))*(tileHeight+8)+4;
            }
            if(!editing){
                for(auto &r:rows)if(r.control==L"range"){
                    place(r,{left,y,right,y+64});functionalFrames.push_back({r.rect,L""});y+=72;
                }
                for(auto &r:rows)if(r.id.starts_with(L"mute:")){
                    auto target=L"volume:"+r.id.substr(5);auto range=std::find_if(rows.begin(),rows.end(),[&](auto const &v){return v.id==target;});
                    if(range!=rows.end()&&!range->offscreen){auto track=RangeTrack(*range);float cy=(track.top+track.bottom)/2;place(r,{range->rect.left+6,cy-14,range->rect.left+36,cy+14});}
                }
                // Keep unrecognized offered controls reachable rather than dropping them.
                for(auto &r:rows)if(r.offscreen&&r.control!=L"center-edit"&&!r.id.starts_with(L"default:")&&r.id!=L"quick-settings"&&r.id!=L"quick-power"&&r.id!=L"system-power"&&r.id!=L"power"&&r.id!=L"quick-back"){
                    place(r,{left,y,right,y+40});functionalFrames.push_back({r.rect,L""});y+=48;
                }
                if(devices){PopupRow selector;selector.key=selector.id=L"@layout:quick-devices";selector.action=L"quick-devices";selector.label=Ui(L"选择输出设备",L"Choose sound output");
                    auto current=std::find_if(rows.begin(),rows.end(),[](auto const &r){return r.id.starts_with(L"default:")&&(r.active||!r.detail.empty());});
                    if(current!=rows.end())selector.detail=current->label;place(selector,{left,y,right,y+42});functionalFrames.push_back({selector.rect,L""});rows.push_back(std::move(selector));y+=50;}
            }
        }
        if(!editing)for(auto &r:rows){
            if(r.id==L"quick-settings")place(r,{right-34,height-50,right,height-18},true);
            else if(r.id==L"quick-power"||r.id==L"system-power")place(r,{right-76,height-50,right-42,height-18},true);
            else if(r.id==L"power"||r.id==L"quick-back")place(r,{left,height-50,right-86,height-18},true);
        }
        if(quickDevices){PopupRow back;back.key=back.id=L"@layout:quick-back";back.action=L"quick-devices";back.label=Ui(L"返回控制中心",L"Back to Control Center");place(back,{left,20,left+32,48},true);rows.push_back(std::move(back));}
    }else{
        ReadNotificationCaptures();
        float cardTop=-1;D2D1_RECT_F notice{};bool hasClear=std::any_of(rows.begin(),rows.end(),[](auto const&r){return r.id==L"clear";});
        // Align the visible 16-DIP trailing glyph with the text/separator edge;
        // its larger hit target keeps 7 DIP of invisible breathing room.
        float trailing=right+(NativePanelIcons::ActionSize-NativePanelIcons::Size)/2;
        auto close=[&](){if(cardTop>=0){functionalFrames.push_back({{left,cardTop,right,y},L""});y+=10;cardTop=-1;}};
        for(auto &r:rows){
            if(r.id==L"focus"){float end=hasClear?trailing-clearWidth-8:right,start=std::max(left,end-focusWidth);place(r,{start,headerY,end,headerY+30},true);continue;}
            if(r.id==L"clear"){place(r,{trailing-clearWidth,headerY,trailing,headerY+30},true);continue;}
            if(r.id==L"notification-settings"){place(r,{left,height-50,left+76,height-18},true);continue;}
            if(r.id==L"windows-notifications"){place(r,{left+84,height-50,right,height-18},true);continue;}
            if(r.id.starts_with(L"notification:")){
                close();cardTop=y;auto [title,body]=NativeNoticeText(r.detail);
                bool preview=captureNoticeRows.contains(r.id);
                auto content=NativePanelLayout::Content({left,y,right,y+80});
                float textRight=preview?NativeCaptureBounds({left,y,right,y+80}).left-NativePanelLayout::NestedGap:content.right;
                float w=textRight-content.left;
                float h=NativePanelLayout::TextVertical*2+32+NativeNoticeHeight(app.graphics,title,w,NativePanelType::Body,600)+NativeNoticeHeight(app.graphics,body,w,NativePanelType::Body)+(body.empty()?0:NativePanelLayout::NestedGap);
                place(r,{left,y,right,y+std::max(80.f,h)});notice=r.rect;y=r.rect.bottom+4;continue;
            }
            if(r.id.starts_with(L"dismiss:")&&notice.right){float end=notice.right-NativePanelLayout::TextPadding+(NativePanelIcons::ActionSize-NativePanelIcons::Size)/2;place(r,{end-NativePanelIcons::ActionSize,notice.top+4,end,notice.top+4+NativePanelIcons::ActionSize});continue;}
            if(!r.id.starts_with(L"action:")&&r.control!=L"text"&&r.control!=L"password")close();
            float h=r.control==L"text"||r.control==L"password"?64:!r.detail.empty()?64:34;place(r,{left+8,y,right-8,y+h});y+=h+6;
        }close();
        bool content=std::any_of(rows.begin(),rows.end(),[&](auto const &r){return !functionalPinned.contains(r.id)&&!r.offscreen;});
        if(!content)y=functionalTop+88; // Deliberate empty body, with a centered empty-state message.
    }
    functionalExtent=std::max(functionalTop,y);functionalOverflow=std::max(0.f,functionalExtent-functionalBottom);
    int maximum=static_cast<int>(std::ceil(functionalOverflow/56));scroll=std::clamp(scroll,0,maximum);float offset=std::min(scroll*56.f,functionalOverflow);
    for(auto &r:rows)if(!r.offscreen&&!functionalPinned.contains(r.id)){r.rect.top-=offset;r.rect.bottom-=offset;r.offscreen=r.rect.bottom<=functionalTop||r.rect.top>=functionalBottom;}
    for(auto &frame:functionalFrames){frame.rect.top-=offset;frame.rect.bottom-=offset;}
    if(kind==L"@magic/notifications")LayoutNotificationCaptures();
}
inline void NativePopup::PaintCenterTile(NativePaint &p,int index,D2D1_RECT_F b,bool floating,bool feedback)
{
    auto const &r=rows[index];
    auto &t=p.theme;
    auto ink=r.enabled?t.Ink():t.MaterialMuted();
    bool editing=ControlCenterEditing();
    if(floating||editing)p.Fill(b,floating?t.Raised():t.SectionFilm(),InteractionRegion(index).radius);
    if(feedback)PaintDividerFeedback(p,index);
    auto icon=[&](std::wstring const &key,D2D1_RECT_F rect,D2D1_COLOR_F color){p.Icon(NativePanelIcons::Key(key),NativePanelIcons::Bounds(rect),color);};
    auto iconKey=NativePanelIcons::Key(Str(NativeCenterMetadata(*this,r.id),L"centerIcon"));
    if(!NativeLucideAssets::Svg.contains(iconKey))iconKey=L"layout-grid";
    if(r.control==L"center-catalog"){
        float cy=(b.top+b.bottom)/2;
        icon(L"grip-vertical",{b.left+6,cy-7,b.left+18,cy+7},t.MaterialMuted());
        p.c->FillEllipse({{b.left+32,cy},13,13},p.Color(t.SectionFilm()));
        icon(iconKey,{b.left+24,cy-8,b.left+40,cy+8},t.Ink());
        p.Text(r.label,{b.left+50,b.top,b.right-25,b.bottom},NativePanelType::Caption,t.Ink(),500);
        icon(L"plus",{b.right-23,cy-8,b.right-7,cy+8},t.Accent());
        return;
    }
    float cx=(b.left+b.right)/2;
    p.c->FillEllipse({{cx,b.top+22},14,14},p.Color(r.active?t.Accent():t.SectionFilm()));
    icon(iconKey,{cx-8,b.top+14,cx+8,b.top+30},r.active?t.OnAccent():(editing?t.Ink():ink));
    NativeCenterTile::PaintLabel(p,r.label,b,editing?t.Ink():ink);
    if(editing){
        auto remove=CenterRemoveRect(b);
        p.Fill(remove,t.Raised(),12);
        icon(L"minus",remove,t.MaterialMuted());
    }
}

inline void NativePopup::PaintCenterPanel(ID2D1DeviceContext *c)
{
    if(NotificationDrawer()){PaintNotificationPanel(c);return;}
    NativePaint p(c,app.graphics,dark);auto &t=p.theme;bool quick=kind==L"@magic/quick-settings";
    PaintPanelSurface(c);
    std::optional<NativeContour::RoundedLayer> contentClip;
    if(!quick)contentClip.emplace(app.graphics,c,MaterialBounds(),MaterialRadius());
    float titleRight=width-24;
    if(ControlCenterHome()&&!quickDevices)titleRight-=44;
    if(!quick)for(auto const &r:rows)if(!r.offscreen&&r.rect.top<32&&(r.id==L"focus"||r.id==L"clear"))titleRight=std::min(titleRight,r.rect.left-8);
    p.PanelHeading(quick?(quickDevices?Ui(L"声音输出",L"Sound output"):Ui(L"控制中心",L"Control Center")):Ui(L"通知中心",L"Notifications"),
        {quickDevices?62.f:24.f,20,std::max(quickDevices?62.f:24.f,titleRight),48});
    auto icon=[&](std::wstring const &key,D2D1_RECT_F rect,D2D1_COLOR_F color){p.Icon(NativePanelIcons::Key(key),NativePanelIcons::Bounds(rect),color);};
    bool editing=ControlCenterEditing();
    auto paint=[&](int i){
        auto const &r=rows[i];if(r.offscreen)return;
        auto b=r.rect;auto ink=r.enabled||r.control==L"label"?t.Ink():t.MaterialMuted();
        auto feedback=[&](){PaintDividerFeedback(p,i);};
        if(r.control==L"center-edit"){
            feedback();
            icon(editing?L"check":L"pencil-line",b,ink);return;
        }
        if(r.id==L"center:added"||r.id==L"center:available"){
            p.Text(r.label,b,NativePanelType::Body,t.Ink(),600);
            if(!r.detail.empty())p.Text(r.detail,b,NativePanelType::Caption,t.MaterialMuted(),500,DWRITE_TEXT_ALIGNMENT_TRAILING);
            return;
        }
        if(r.id==L"center:empty"||r.id==L"center:full"){
            if(r.enabled)feedback();
            p.Text(r.label,b,NativePanelType::Body,t.MaterialMuted(),500,DWRITE_TEXT_ALIGNMENT_CENTER);return;
        }
        if(r.control==L"center-tile"||r.control==L"center-catalog"){
            if(centerDrag&&centerDrag->moving&&!centerDrag->waiting&&centerDrag->module==r.handle){
                auto film=t.Accent();film.a=.14f;p.Fill(b,film,10);return;
            }
            if(!resizePainting&&centerDrag&&centerDrag->shifts.contains(r.id))return;
            PaintCenterTile(p,i,b,false,true);
            return;
        }
        if(r.action==L"quick-devices"){
            if(quickDevices){feedback();icon(L"left",{b.left+6,b.top+4,b.left+26,b.top+24},ink);return;}
            feedback();icon(L"volume",{b.left+9,b.top+11,b.left+29,b.top+31},ink);
            p.Text(r.detail.empty()?r.label:r.detail,{b.left+38,b.top,b.right-26,b.bottom},NativePanelType::Body,ink);icon(L"right",{b.right-24,b.top+12,b.right-6,b.top+30},t.MaterialMuted());return;
        }
        if(quick&&(r.id==L"quick-settings"||r.id==L"quick-power"||r.id==L"system-power")){feedback();icon(NativePanelIcons::CompactAction(r.id),b,ink);return;}
        if(!quick&&r.id==L"focus"){p.Fill(b,r.active?t.Accent():t.SectionFilm(),InteractionRegion(i).radius);feedback();p.Text(r.label,{b.left+6,b.top,b.right-6,b.bottom},NativePanelType::Body,r.active?t.OnAccent():ink,500,DWRITE_TEXT_ALIGNMENT_CENTER,1);return;}
        if(!quick&&r.id==L"clear"){feedback();icon(NativePanelIcons::CompactAction(r.id),b,ink);return;}
        if(!quick&&r.id==L"notification-settings"){feedback();p.Text(r.label,b,NativePanelType::Body,ink);return;}
        if(!quick&&r.id==L"windows-notifications"){feedback();p.Text(r.label,b,NativePanelType::Body,ink,400,DWRITE_TEXT_ALIGNMENT_TRAILING);return;}
        if(r.id.starts_with(L"dismiss:")){feedback();icon(NativePanelIcons::CompactAction(r.id),b,t.MaterialMuted());return;}
        if(r.control==L"capture-preview"){PaintCapturePreview(p,r);feedback();return;}
        if(!quick&&r.id.starts_with(L"notification:")){
            auto meta=NativeCenterMetadata(*this,r.id);auto time=NativeNoticeClock(meta);feedback();
            auto content=NativePanelLayout::Content(b);
            auto image=D2D1::RectF(content.left,b.top+8,content.left+18,b.top+26);if(!appearanceIcons.Draw(c,r.id,image))icon(L"notifications",image,t.MaterialMuted());
            float right=captureNoticeRows.contains(r.id)?NativeCaptureBounds(b).left-NativePanelLayout::NestedGap:content.right;
            p.Text(r.label,{content.left+28,b.top+4,right-(time.empty()?36.f:80.f),b.top+30},NativePanelType::Body,t.MaterialMuted(),600);
            if(!time.empty())p.Text(time,{right-82,b.top+6,right-40,b.top+32},NativePanelType::Caption,t.MaterialMuted(),400,DWRITE_TEXT_ALIGNMENT_TRAILING);
            auto [title,body]=NativeNoticeText(r.detail);float th=NativeNoticeHeight(app.graphics,title,right-content.left,NativePanelType::Body,600),titleTop=content.top+32;
            p.Text(title,{content.left,titleTop,right,titleTop+th},NativePanelType::Body,ink,600,DWRITE_TEXT_ALIGNMENT_LEADING,0,true);
            if(!body.empty())p.Text(body,{content.left,titleTop+th+NativePanelLayout::NestedGap,right,content.bottom},NativePanelType::Body,ink,400,DWRITE_TEXT_ALIGNMENT_LEADING,0,true);return;
        }
        if(quick&&r.control==L"range"){
            auto title=r.label;auto split=title.find(L" · ");if(split!=title.npos)title.resize(split);
            p.Text(title,{b.left+12,b.top+2,b.right-12,b.top+28},NativePanelType::Body,t.MaterialMuted());
            bool hasMute=r.id.starts_with(L"volume:")&&std::any_of(rows.begin(),rows.end(),[&](auto const &v){return v.id==L"mute:"+r.id.substr(7);});
            auto track=RangeTrack(r);float cy=(track.top+track.bottom)/2;
            if(!hasMute)icon(r.id.starts_with(L"brightness")?L"brightness":L"volume",{b.left+11,cy-10,b.left+31,cy+10},ink);
            PaintRange(p,r);p.Text(r.enabled?std::to_wstring(static_cast<int>(std::round(r.value*100)))+L"%":L"不可用",{b.right-40,cy-14,b.right,cy+14},NativePanelType::Body,t.MaterialMuted(),400,DWRITE_TEXT_ALIGNMENT_TRAILING);return;
        }
        if(quick&&r.id.starts_with(L"mute:")){feedback();icon(r.value>.5?L"SpeakerMute":L"Speaker",{b.left+5,b.top+4,b.right-5,b.bottom-4},ink);return;}
        if(quick&&r.id.starts_with(L"default:")){
            feedback();float cy=(b.top+b.bottom)/2;c->FillEllipse({{b.left+18,cy},14,14},p.Color(r.active?t.Accent():t.SectionFilm()));icon(L"volume",{b.left+10,cy-8,b.left+26,cy+8},r.active?t.OnAccent():ink);
            auto content=NativePanelLayout::RowContent(b,{b.left+4,b.top,b.left+32,b.bottom},r.active?D2D1::RectF(b.right-26,b.top+17,b.right-8,b.top+35):D2D1_RECT_F{},2);
            p.Text(r.label,{content.left,b.top+3,content.right,r.detail.empty()?b.bottom-3:b.top+27},NativePanelType::Body,ink,r.active?600:400);
            if(!r.detail.empty())p.Text(r.detail,{content.left,b.top+27,content.right,b.bottom-3},NativePanelType::Body,t.MaterialMuted());
            if(r.active)icon(L"check",{b.right-26,b.top+17,b.right-8,b.top+35},t.Accent());return;
        }
        bool tile=quick&&(r.control==L"toggle"||r.id==L"quick-network"||r.id==L"quick-bluetooth"||r.id==L"display-settings"||r.id==L"focus-settings");
        if(tile){
            bool active=r.active||(r.control==L"toggle"&&r.value>.5);feedback();auto color=active?t.OnAccent():ink;
            auto key=r.id,label=r.label;while(!label.empty()&&(label.front()==L'●'||label.front()==L'○'||label.front()==L' '))label.erase(label.begin());
            if(key.find(L"Bluetooth")!=key.npos||key.find(L"bluetooth")!=key.npos)key=L"bluetooth";
            else if(key.find(L"WiFi")!=key.npos||key.find(L"network")!=key.npos||key==L"wifi")key=L"wifi";
            else if(key==L"display-settings")key=L"brightness";else if(key==L"focus-settings")key=L"night";else if(key==L"night")key=L"eye";
            float cx=(b.left+b.right)/2;c->FillEllipse({{cx,b.top+22},14,14},p.Color(active?t.Accent():t.SectionFilm()));icon(key,{cx-8,b.top+14,cx+8,b.top+30},color);
            NativeCenterTile::PaintLabel(p,label,b,ink);return;
        }
        if(r.control==L"toggle"){if(!quick)p.RegionFill(InteractionRegion(i),t.SectionFilm());feedback();PaintLabelToggle(p,r,b);return;}
        if(r.control==L"text"||r.control==L"password"){feedback();p.Text(r.label,{b.left+6,b.top,b.right-6,b.top+24},NativePanelType::Body,t.MaterialMuted());return;}
        if(!quick)p.RegionFill(InteractionRegion(i),t.SectionFilm());feedback();p.Text(r.label,{b.left+8,b.top,b.right-8,r.detail.empty()?b.bottom:b.top+28},NativePanelType::Body,ink,500,DWRITE_TEXT_ALIGNMENT_CENTER);
        if(!r.detail.empty())p.Text(r.detail,{b.left+8,b.top+28,b.right-8,b.bottom-4},NativePanelType::Body,t.MaterialMuted(),400,DWRITE_TEXT_ALIGNMENT_CENTER,0,true);
    };
    if(quick){float footerTop=height;for(auto const &r:rows)if(!r.offscreen&&functionalPinned.contains(r.id)&&r.rect.top>=functionalBottom)footerTop=std::min(footerTop,r.rect.top);
        if(footerTop<height)p.Line(24,footerTop-7,width-24,footerTop-7,t.Edge(),.5f);}
    for(int i=0;i<static_cast<int>(rows.size());++i)if(functionalPinned.contains(rows[i].id))paint(i);
    c->PushAxisAlignedClip({14,functionalTop,width-14,functionalBottom},D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    if(quick)for(size_t i=1;i<functionalFrames.size();++i){auto const &a=functionalFrames[i-1].rect,&b=functionalFrames[i].rect;float y=(a.bottom+b.top)/2;p.Line(b.left,y,b.right,y,t.Edge(),.5f);}
    else for(size_t i=1;i<functionalFrames.size();++i){auto const &b=functionalFrames[i].rect;p.Line(b.left,b.top-7,b.right,b.top-7,t.Edge(),.5f);}
    for(int i=0;i<static_cast<int>(rows.size());++i)if(!functionalPinned.contains(rows[i].id))paint(i);
    if(!quick&&std::none_of(rows.begin(),rows.end(),[](auto const &r){return r.id.starts_with(L"notification:")||r.id==L"authorize";})){
        float cy=(functionalTop+functionalBottom)/2;icon(L"notifications",{width/2-15,cy-32,width/2+15,cy-2},t.MaterialMuted());
        p.Text(Ui(L"暂无通知",L"No notifications"),{22,cy+8,width-22,cy+34},NativePanelType::Body,t.MaterialMuted(),500,DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    if(functionalOverflow>.5f){float view=functionalBottom-functionalTop,thumb=std::max(24.f,view*view/(view+functionalOverflow)),offset=std::min(scroll*56.f,functionalOverflow);float top=functionalTop+(view-thumb)*offset/functionalOverflow;p.Fill({width-16,top,width-13,top+thumb},t.Gray(900,.25f),1.5f);}
    c->PopAxisAlignedClip();
    // The floating card belongs above the scrollable controls and the header.
    // In reduced motion or when no retained surface fits, paint it here.
    if(centerDrag&&centerDrag->moving&&!centerDrag->waiting&&!centerDrag->floating){
        for(int i=0;i<static_cast<int>(rows.size());++i)if(rows[i].handle==centerDrag->module){
            PaintCenterTile(p,i,CenterFloatingBounds(rows[i].rect),true,false);
            break;
        }
    }
}
