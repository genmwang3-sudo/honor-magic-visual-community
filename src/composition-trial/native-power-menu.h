#pragma once

namespace NativePowerMenu {
inline constexpr float ActionRadius=12;
inline D2D1_RECT_F ValueBounds(D2D1_RECT_F field)
{
    return {field.left+5,field.top+5,field.right-25,field.bottom-5};
}
inline bool Timed(std::wstring_view action)
{
    return action==L"lock" || action==L"sleep" || action==L"restart" || action==L"shutdown";
}

inline ULONGLONG AwakeMilliseconds()
{
    ULONGLONG time{};
    QueryUnbiasedInterruptTime(&time);
    return time / 10'000;
}

inline std::wstring Countdown(ULONGLONG deadline, ULONGLONG now)
{
    if(deadline<=now)return L"";
    auto seconds=(deadline-now+999)/1000;
    auto two=[](ULONGLONG value){return (value<10?std::wstring(L"0"):std::wstring{})+std::to_wstring(value);};
    return (seconds>=3600?std::to_wstring(seconds/3600)+L":":std::wstring{})+
        two(seconds/60%60)+L":"+two(seconds%60);
}

inline UINT CountdownPaintDelay(ULONGLONG deadline,ULONGLONG now)
{
    return deadline>now?static_cast<UINT>((deadline-now-1)%1000+1):0;
}

inline std::wstring HistoryLabel(int minutes, bool compact, bool english)
{
    int hours=minutes/60,remainder=minutes%60;
    if(compact)return std::to_wstring(hours)+L":"+(remainder<10?L"0":L"")+std::to_wstring(remainder);
    std::wstring label;
    if(hours)label=std::to_wstring(hours)+(english?L"h ":L"小时");
    if(remainder)label+=std::to_wstring(remainder)+(english?L"m":hours?L"分":L"分钟");
    return label;
}
}

inline D2D1_SIZE_F NativePopup::PowerMenuSize(RECT const &work,float scale,bool expanded)
{
    float width=std::clamp((work.right-work.left)/scale-20,1.f,380.f);
    float height=std::min(width+(expanded?142.f:0.f),(work.bottom-work.top)/scale-20);
    float budgetHeight=std::floor((8*1024*1024.f)/(4*std::ceil(width*scale)))/scale-.5f;
    return D2D1::SizeF(width,std::max(1.f,std::min(height,budgetHeight)));
}

inline float NativePopup::PowerMenuTop(RECT const &work,float scale)
{
    float available=(work.bottom-work.top)/scale;
    auto closed=PowerMenuSize(work,scale,false),open=PowerMenuSize(work,scale,true);
    // Leave room for the drawer in the original placement. Both directions
    // use this anchor, including on small or heavily scaled displays.
    float top=std::min((available-closed.height)/2,available-open.height-10);
    return std::round(std::max(0.f,top)*scale)/scale;
}

inline float NativePopup::PowerControlRadius(PopupRow const &row)
{
    auto const &action=row.action;
    if(!action.starts_with(L"power-timer-"))return NativePowerMenu::ActionRadius;
    if(action==L"power-timer-submit")return 8;
    if(action==L"power-timer-use"||action==L"power-timer-delete")return 6;
    return 7;
}

inline bool NativePopup::PowerActionOwnsFeedback(PopupRow const &row) const
{
    return !row.action.starts_with(L"power-timer-")&&
        ((!armed.empty()&&row.action==armed)||(!powerTimerSelection.empty()&&row.id==powerTimerSelection));
}

inline D2D1_RECT_F NativePopup::PowerDrawerBounds() const
{
    if(kind==L"@magic/user-menu"){
        auto selected=std::find_if(rows.begin(),rows.end(),[&](auto const &row){return row.action==powerTimerSelection;});
        if(selected==rows.end())return {};
        float top=selected->rect.bottom+4;
        return {22,top,width-22,top+PowerDrawerHeight};
    }
    return {22,height-20-PowerDrawerHeight,width-22,height-20};
}

inline float NativePopup::PowerHeaderBottom() const
{
    if(powerTimerSelection.empty())return 96;
    auto drawer=PowerDrawerBounds();
    if(drawer.top>=250)return 96;
    return drawer.top>=156?62.f:6.f;
}

inline JsonObject NativePopup::PowerTimerState(std::wstring const &action) const
{
    return Data().GetNamedObject(L"powerTimers",JsonObject{}).GetNamedObject(action,JsonObject{});
}

inline void NativePopup::LayoutPowerMenu()
{
    if(!Data().HasKey(L"rows"))return;
    auto body=PowerDrawerBounds();
    const bool expanded=!powerTimerSelection.empty();
    float gridBottom=expanded?body.top-14:height-36;
    float minimumTop=PowerHeaderBottom()+8;
    float gridTop=std::clamp(gridBottom-208,minimumTop,116.f);
    float tileHeight=std::clamp((gridBottom-gridTop-8)/2,18.f,100.f);
    float tileWidth=(width-60)/3;
    const size_t count=rows.size();
    for(size_t i=0;i<count;++i){
        auto &row=rows[i];
        float left=22+(i%3)*(tileWidth+8),top=gridTop+(i/3)*(tileHeight+8);
        row.rect={left,top,left+tileWidth,top+tileHeight};
        row.offscreen=false;
    }
    LayoutPowerTimers();
}

inline void NativePopup::LayoutPowerTimers()
{
    if(!Data().HasKey(L"powerTimers"))return;
    bool user=kind==L"@magic/user-menu";
    auto add=[&](std::wstring id,std::wstring label,std::wstring action,D2D1_RECT_F rect,bool enabled=true){
        PopupRow row;
        row.id=row.key=std::move(id);row.label=std::move(label);row.action=std::move(action);row.rect=rect;row.enabled=enabled;
        row.offscreen=user&&(rect.bottom<=100||rect.top>=height-20);
        rows.push_back(std::move(row));
    };
    const size_t count=rows.size();
    for(size_t i=0;i<count;++i){
        auto action=rows[i].action,label=rows[i].label;
        if(!NativePowerMenu::Timed(action))continue;
        auto rect=rows[i].rect;
        float top=rect.top+(user?3.f:4.f);
        add(L"power-timer-open:"+action,Ui(L"定时",L"Timer · ")+label,L"power-timer-open",
            {rect.right-30,top,rect.right-4,top+26});
        rows.back().handle=std::move(action);
    }
    auto hideFields=[&]{
        ShowInput(L"power-timer-hour",false);
        ShowInput(L"power-timer-minute",false);
    };
    if(powerTimerSelection.empty()){hideFields();return;}
    auto body=PowerDrawerBounds();
    if(body.bottom<=body.top){hideFields();return;}

    auto state=PowerTimerState(powerTimerSelection);
    bool running=Num(state,L"minutes")>0;
    int minutes=running?static_cast<int>(Num(state,L"minutes")):powerTimerDraft;
    float left=body.left+12,right=body.right-12,top=body.top;
    add(L"power-timer-close",Ui(L"收起定时",L"Close timer"),L"power-timer-close",{right-26,top+6,right,top+32});

    float fieldWidth=(right-left-16)/3;
    auto field=[&](wchar_t const *id,std::wstring label,int value,float x){
        add(id,std::move(label),L"power-timer-field",{x,top+40,x+fieldWidth,top+74},!running);
        auto &row=rows.back();row.value=value;
        if(!running)row.control=L"text";
        if(running||!hwnd||!visible||measurement){
            ShowInput(id,false);
            return;
        }
        if(!EditInView(row)){
            ShowInput(id,false);
            return;
        }

        bool create=!edits.contains(id);
        auto edit=EnsureInput(row);
        if(create||powerTimerFill)SetWindowTextW(edit,std::to_wstring(value).c_str());
        float scale=dpi/96;
        auto r=NativePowerMenu::ValueBounds(row.rect);
        auto pixel=[scale](float dip){return static_cast<int>(std::lround(dip*scale));};
        int leftPx=pixel(contentX+r.left),topPx=pixel(contentY+r.top);
        PlaceInput(id,leftPx,topPx,std::max(1,pixel(contentX+r.right)-leftPx),
            std::max(1,pixel(contentY+r.bottom)-topPx),!opening&&!closing&&!resizeInputsBlocked);
    };
    field(L"power-timer-hour",Ui(L"小时",L"Hours"),minutes/60,left);
    field(L"power-timer-minute",Ui(L"分钟",L"Minutes"),minutes%60,left+fieldWidth+8);
    powerTimerFill=false;

    add(L"power-timer-submit",running?Ui(L"取消定时",L"Cancel timer"):Ui(L"启动定时",L"Start timer"),
        L"power-timer-submit",{right-fieldWidth,top+40,right,top+74});

    auto history=state.GetNamedArray(L"history",JsonArray{});
    const unsigned shown=std::min(3u,history.Size());
    float chipWidth=(right-left-12)/3;
    for(unsigned i=0;i<shown;++i){
        int delay=static_cast<int>(history.GetNumberAt(i));
        if(delay<1||delay>1439)continue;
        auto key=std::to_wstring(delay);
        float x=left+i*(chipWidth+6);
        auto label=NativePowerMenu::HistoryLabel(delay,chipWidth<84,english);
        add(L"power-timer-use:"+key,label,L"power-timer-use",{x,top+101,x+chipWidth-19,top+125},!running);
        rows.back().value=delay;
        add(L"power-timer-delete:"+key,Ui(L"删除 ",L"Remove ")+label,L"power-timer-delete",
            {x+chipWidth-19,top+101,x+chipWidth,top+125});
        rows.back().value=delay;
    }
}

inline void NativePopup::PowerTimerTick(bool redraw)
{
    if(redraw)StopPowerTimerPaint();
    if(!visible||dismissing||closing||!hwnd||!PowerTimerPanel()){
        StopPowerTimerPaint();
        return;
    }
    auto states=Data().GetNamedObject(L"powerTimers",JsonObject{});
    const auto now=NativePowerMenu::AwakeMilliseconds();
    UINT delay=0;
    auto include=[&](std::wstring const &action){
        auto timer=states.TryLookup(action);
        if(!timer||timer.ValueType()!=JsonValueType::Object)return;
        auto next=NativePowerMenu::CountdownPaintDelay(
            static_cast<ULONGLONG>(Num(timer.GetObject(),L"deadline")),now);
        if(next&&(!delay||next<delay))delay=next;
    };
    for(auto const &row:rows)if(!row.offscreen&&NativePowerMenu::Timed(row.action))include(row.action);
    if(!powerTimerSelection.empty()){
        auto drawer=PowerDrawerBounds();
        if(drawer.bottom>drawer.top&&(kind!=L"@magic/user-menu"||(drawer.top+33>100&&drawer.top+8<height-16)))
            include(powerTimerSelection);
    }
    if(!delay)StopPowerTimerPaint();
    else if(powerTimerPaintAt!=now+delay){
        if(SetTimer(hwnd,PowerTimerPaint,delay,nullptr))powerTimerPaintAt=now+delay;
        else StopPowerTimerPaint();
    }
    if(redraw)Draw();
}

inline void NativePopup::FocusPowerMenu()
{
    if(!hwnd)return;
    HWND focusWindow=GetFocus();
    if(InputFamily(GetForegroundWindow()))SetActiveWindow(hwnd);
    if(IsChild(hwnd,focusWindow)||InputFamily(focusWindow))SetFocus(hwnd);
}

inline void NativePopup::SetPowerTimerDrawer(std::wstring action)
{
    // The numeric hosts can deactivate while the owned drawer is relaid out.
    struct Disclosure {bool &active,previous;~Disclosure(){active=previous;}};
    Disclosure disclosure{powerDrawerUpdating,std::exchange(powerDrawerUpdating,true)};
    if(action==powerTimerSelection)action.clear();
    if(resizeMotion)FinishResize();
    JsonObject update;
    Put(update,L"token",token);
    update.Insert(L"data",Data());
    Put(update,PowerDrawerRequest,action);
    Update(update);
}

inline void NativePopup::ApplyPowerTimerDrawer(std::wstring action)
{
    FocusPowerMenu();
    bool resize=powerTimerSelection.empty()!=action.empty();
    powerTimerSelection=std::move(action);
    armed.clear();armedUntil=0;
    if(hwnd)KillTimer(hwnd,82);
    status.clear();
    auto state=PowerTimerState(powerTimerSelection);
    auto history=state.GetNamedArray(L"history",JsonArray{});
    powerTimerDraft=history.Size()?static_cast<int>(history.GetNumberAt(0)):30;
    powerTimerFill=true;

    if(hwnd&&resize&&kind==L"@magic/power-menu"){
        MONITORINFO monitor{sizeof(monitor)};
        if(GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&monitor))
            height=PowerMenuSize(monitor.rcWork,dpi/96,!powerTimerSelection.empty()).height;
    }
    interactionVisual.Release(popupRoot);
    hover=focus=-1;
}

inline bool NativePopup::ActivatePowerTimer(PopupRow const &row)
{
    auto const &action=row.action;
    if(action==L"power-timer-open"){SetPowerTimerDrawer(row.handle);return true;}
    if(action==L"power-timer-close"){SetPowerTimerDrawer(L"");return true;}
    if(action==L"power-timer-field"){
        if(auto edit=edits.find(row.id);edit!=edits.end()&&IsWindowVisible(edit->second))SetFocus(edit->second);
        return true;
    }
    if(action==L"power-timer-use"){
        powerTimerDraft=static_cast<int>(row.value);powerTimerFill=true;
        status.clear();BuildRows();Draw();
        return true;
    }
    if(action!=L"power-timer-submit"&&action!=L"power-timer-delete")return false;
    if(!NativePowerMenu::Timed(powerTimerSelection))return true;
    auto command=row;
    command.id=L"power-timer:"+powerTimerSelection;
    if(action==L"power-timer-delete"){
        Command(command,row.value,0,L"forget");return true;
    }
    if(Num(PowerTimerState(powerTimerSelection),L"minutes")>0){
        Command(command,-1,0,L"cancel");return true;
    }

    auto read=[&](wchar_t const *id,int maximum,int fallback){
        auto edit=edits.find(id);if(edit==edits.end())return fallback;
        wchar_t text[3]{};
        int length=GetWindowTextW(edit->second,text,static_cast<int>(std::size(text)));
        int n=0;
        for(int i=0;i<length;++i){
            if(text[i]<L'0'||text[i]>L'9')return -1;
            n=n*10+text[i]-L'0';
        }
        return n<=maximum?n:-1;
    };
    int hours=read(L"power-timer-hour",23,powerTimerDraft/60);
    int minutes=read(L"power-timer-minute",59,powerTimerDraft%60);
    if(hours<0||minutes<0||(hours==0&&minutes==0)){
        status=Ui(L"请输入 1 分钟至 23 小时 59 分钟",L"Enter 1 min to 23 h 59 min");Draw();return true;
    }
    status.clear();
    powerTimerDraft=hours*60+minutes;
    Command(command,powerTimerDraft,0,L"start");
    return true;
}

inline void NativePopup::PaintPowerTimerDrawer(NativePaint &p,ULONGLONG now)
{
    if(powerTimerSelection.empty())return;
    auto drawer=PowerDrawerBounds();
    if(drawer.bottom<=drawer.top)return;
    auto &t=p.theme;
    p.Fill(drawer,t.SectionFilm(),NativePowerMenu::ActionRadius);
    auto title=std::find_if(rows.begin(),rows.end(),[&](auto const &row){return row.action==powerTimerSelection;});
    p.Text(Ui(L"定时",L"Timer · ")+(title!=rows.end()?title->label:L""),{drawer.left+12,drawer.top+7,drawer.left+133,drawer.top+33},
        NativePanelType::Body,t.Ink(),600);
    auto countdown=NativePowerMenu::Countdown(static_cast<ULONGLONG>(Num(PowerTimerState(powerTimerSelection),L"deadline")),now);
    auto header=countdown.empty()?Ui(L"未启动",L"Inactive"):Ui(L"剩余 ",L"Remaining ")+countdown;
    p.Text(header,{drawer.left+118,drawer.top+8,drawer.right-44,drawer.top+33},11,
        countdown.empty()?t.MaterialMuted():t.Accent(),500,DWRITE_TEXT_ALIGNMENT_TRAILING);
    bool hasHistory=std::any_of(rows.begin(),rows.end(),[](auto const &row){return row.action==L"power-timer-use";});
    p.Text(status.empty()?Ui(L"历史设定",L"Recent timers"):status,
        {drawer.left+12,drawer.top+79,drawer.right-12,drawer.top+100},11,status.empty()?t.MaterialMuted():t.Danger(),500);
    if(!hasHistory)p.Text(Ui(L"暂无历史记录",L"No recent timers"),
        {drawer.left+12,drawer.top+102,drawer.right-12,drawer.top+124},11,t.MaterialMuted());
}

inline void NativePopup::PaintPowerTimerControl(NativePaint &p,int index,ULONGLONG now)
{
    auto const &row=rows[index];
    auto r=row.rect;
    auto &t=p.theme;
    bool hot=index==hover;
    auto region=InteractionRegion(index);
    auto accentFilm=t.Accent();accentFilm.a=dark?.24f:.11f;
    auto dangerFilm=t.Danger();dangerFilm.a=dark?.27f:.14f;
    auto iconAt=[&](std::wstring const &icon,float size,D2D1_COLOR_F color){
        float x=(r.left+r.right-size)/2,y=(r.top+r.bottom-size)/2;
        p.Icon(icon,{x,y,x+size,y+size},color);
    };
    if(row.action==L"power-timer-open"){
        bool selected=row.handle==powerTimerSelection;
        bool active=selected||Num(PowerTimerState(row.handle),L"deadline")>now;
        if(active||hot)p.Fill(r,accentFilm,region.radius);
        auto icon=kind==L"@magic/user-menu"?(selected?L"chevron-up":L"chevron-down"):L"clock";
        iconAt(icon,14,active||hot?t.Accent():t.MaterialMuted());
    }else if(row.action==L"power-timer-close"){
        if(hot)p.Fill(r,t.Film(true),region.radius);
        iconAt(L"close",14,t.MaterialMuted());
    }else if(row.action==L"power-timer-field"){
        PaintEdit(p,row,region.radius);
        auto input=edits.find(row.id);
        // The retained resize raster supplies the digits while the native
        // edit is hidden. A live field must leave that area clear, including
        // the final material painted just before its editor is shown again.
        if(input==edits.end()||resizePainting||!EditInView(row)){
            std::wstring value=std::to_wstring(static_cast<int>(row.value));
            if(row.enabled&&input!=edits.end()){
                wchar_t text[3]{};
                GetWindowTextW(input->second,text,static_cast<int>(std::size(text)));
                value=text;
            }
            p.Text(value,NativePowerMenu::ValueBounds(r),13,t.Ink(),400,DWRITE_TEXT_ALIGNMENT_CENTER);
        }
        p.Text(row.id==L"power-timer-hour"?Ui(L"时",L"h"):Ui(L"分",L"m"),
            {r.right-25,r.top,r.right-5,r.bottom},13,t.MaterialMuted(),400,DWRITE_TEXT_ALIGNMENT_CENTER);
    }else if(row.action==L"power-timer-submit"){
        bool running=Num(PowerTimerState(powerTimerSelection),L"minutes")>0;
        p.Fill(r,running?dangerFilm:t.Accent(),region.radius);
        p.Text(row.label,r,12,running?t.Danger():t.OnAccent(),600,DWRITE_TEXT_ALIGNMENT_CENTER);
    }else if(row.action==L"power-timer-use"){
        auto pill=r;pill.right+=19;
        p.Fill(pill,hot?accentFilm:t.Film(false),region.radius);
        p.Text(row.label,r,11,row.enabled?t.Ink():t.MaterialMuted(),500,DWRITE_TEXT_ALIGNMENT_CENTER);
    }else if(row.action==L"power-timer-delete"){
        if(hot)p.Fill(r,dangerFilm,region.radius);
        iconAt(L"close",10,hot?t.Danger():t.MaterialMuted());
    }
    if(index==focus&&region.Valid()){
        auto edge=t.Accent();edge.a=dark?.75f:.63f;
        NativeCornerGeometry::StrokeRounded(p.c,NativeContour::Inset(r,region.radius,.6f),p.Color(edge),1.2f);
    }
}

inline void NativePopup::PaintPowerMenu(ID2D1DeviceContext *c)
{
    NativePaint p(c,app.graphics,dark);auto &t=p.theme;
    PaintPanelSurface(c);
    float headerBottom=PowerHeaderBottom();
    if(headerBottom>6){
        bool compact=headerBottom<96;
        auto avatar=compact?D2D1::RectF(24,18,56,50):D2D1::RectF(24,26,72,74);
        float radius=(avatar.right-avatar.left)/2;
        c->FillEllipse({{avatar.left+radius,avatar.top+radius},radius,radius},p.Color(t.Accent()));
        if(!PaintNativeUserAvatar(app,p,avatar))p.Icon(L"user",{avatar.left+8,avatar.top+8,avatar.right-8,avatar.bottom-8},t.OnAccent());
        float textLeft=avatar.right+16;
        p.Text(Ui(L"再见，",L"Goodbye, ")+Str(Account(),L"name"),
            {textLeft,compact?16.f:28.f,width-24,compact?38.f:52.f},NativePanelType::Title,t.Ink(),600);
        p.Text(L"Magic 视界社区版",{textLeft,compact?38.f:54.f,width-24,compact?54.f:76.f},NativePanelType::Body,t.Gray(700));
        p.Line(24,headerBottom,width-24,headerBottom,t.Gray(100));
    }

    auto now=NativePowerMenu::AwakeMilliseconds();
    auto accentFilm=t.Accent();accentFilm.a=dark?.24f:.11f;
    auto dangerFilm=t.Danger();dangerFilm.a=dark?.27f:.14f;
    PaintPowerTimerDrawer(p,now);

    for(size_t i=0;i<rows.size();++i){
        auto const &row=rows[i];auto r=row.rect;
        if(row.offscreen)continue;
        bool hot=static_cast<int>(i)==hover,focused=static_cast<int>(i)==focus;
        auto region=InteractionRegion(static_cast<int>(i));
        auto focusOutline=[&](D2D1_COLOR_F edge){
            if(!focused||!region.Valid())return;
            edge.a=dark?.75f:.63f;
            NativeCornerGeometry::StrokeRounded(c,NativeContour::Inset(r,region.radius,.6f),p.Color(edge),1.2f);
        };
        if(!row.action.starts_with(L"power-timer-")){
            int confirmation=armed==row.action?ConfirmationSeconds():0;
            if(confirmation||row.id==powerTimerSelection){
                p.Fill(r,confirmation?dangerFilm:accentFilm,region.radius);
                focusOutline(confirmation?t.Danger():t.Accent());
            }else{
                if(materialPreview&&hot)p.Fill(r,t.Film(true),region.radius);
                focusOutline(t.Accent());
            }
            auto ink=confirmation?t.Danger():t.Ink();
            float cx=(r.left+r.right)/2,iconTop=r.top+(r.bottom-r.top)*.29f;
            float iconSize=std::min(24.f,(r.bottom-r.top)*.28f);
            if(!appearanceIcons.Draw(c,row.id,{cx-iconSize/2,iconTop,cx+iconSize/2,iconTop+iconSize},p.Color(ink)))
                p.Icon(row.id,{cx-iconSize/2,iconTop,cx+iconSize/2,iconTop+iconSize},ink);
            auto label=confirmation?Ui(L"再次点击确认 · ",L"Confirm · ")+std::to_wstring(confirmation):row.label;
            p.Text(label,{r.left+3,iconTop+iconSize+2,r.right-3,r.bottom-5},confirmation?11.f:13.f,ink,600,DWRITE_TEXT_ALIGNMENT_CENTER);
            if(NativePowerMenu::Timed(row.id)){
                auto badge=NativePowerMenu::Countdown(static_cast<ULONGLONG>(Num(PowerTimerState(row.id),L"deadline")),now);
                if(!badge.empty()){
                    D2D1_RECT_F chip{r.left+4,r.top+5,r.right-32,r.top+22};
                    p.Fill(chip,accentFilm,5);
                    p.Text(badge,chip,10,t.Accent(),600,DWRITE_TEXT_ALIGNMENT_CENTER);
                }
            }
            continue;
        }

        PaintPowerTimerControl(p,static_cast<int>(i),now);
    }
}
