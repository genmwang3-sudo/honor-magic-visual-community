#pragma once
#include "native-chinese-calendar.h"
// Calendar rows, paint, hit tests and UIA all consume one geometry plan.
// Only visible-paint timer 81 is used. Tools are authoritative in the host.
inline JsonObject NativePopup::CalendarState()const{return Data().GetNamedObject(L"clockTools",JsonObject{});}
inline std::wstring NativePopup::CalendarView()const{
    auto value=Str(CalendarState(),L"view");return value==L"countdown"||value==L"stopwatch"?value:L"calendar";
}
inline double NativePopup::CalendarCountdown()const{
    auto state=CalendarState();LARGE_INTEGER tick{};QueryPerformanceCounter(&tick);
    return NativeCalendarLayout::Remaining(Num(state,L"countdownMs"),Bool(state,L"countdownRunning"),Num(state,L"sampleQpc"),Num(state,L"frequency"),static_cast<double>(tick.QuadPart));
}
inline double NativePopup::CalendarStopwatch()const{
    auto state=CalendarState();LARGE_INTEGER tick{};QueryPerformanceCounter(&tick);
    return NativeCalendarLayout::StopwatchValue(Num(state,L"stopwatchMs"),Bool(state,L"stopwatchRunning"),Num(state,L"sampleQpc"),Num(state,L"frequency"),static_cast<double>(tick.QuadPart));
}
inline NativeCalendarLayout::Plan NativePopup::CalendarPlan()const{
    auto n=CalendarView()==L"stopwatch"?CalendarState().GetNamedArray(L"laps",JsonArray{}).Size():0;
    return {width,height,n?std::min(112.f,n*28.f+8):0};
}
inline float NativePopup::CalendarHeight()const{
    auto state=CalendarState();float extra=CalendarView()==L"stopwatch"?std::min(112.f,state.GetNamedArray(L"laps",JsonArray{}).Size()*28.f+8):0;
    if(state.GetNamedArray(L"laps",JsonArray{}).Size()==0)extra=0;
    return std::min(calendarMaxHeight,NativeCalendarLayout::BaseHeight+extra);
}
inline void NativePopup::CalendarAdd(std::wstring id,std::wstring label,std::wstring action,D2D1_RECT_F box,bool enabled,bool active,std::wstring control){
    PopupRow row;row.key=row.id=std::move(id);row.label=std::move(label);row.action=std::move(action);row.rect=box;row.enabled=enabled;row.active=active;row.control=std::move(control);rows.push_back(std::move(row));
}
inline void NativePopup::BuildCalendarRows(){
    height=CalendarHeight();ResizeCalendar();auto plan=CalendarPlan();
    auto view=CalendarView();auto state=CalendarState();bool pending=calendarPendingUntil!=0;
    auto button=[&](std::wstring id,std::wstring text,D2D1_RECT_F rect,bool enabled=true,bool active=false){
        bool available=enabled&&(!pending||CalendarTab(id));
        CalendarAdd(std::move(id),std::move(text),L"clock-command",rect,available,active);
    };
    SYSTEMTIME now{};GetLocalTime(&now);wchar_t time[24]{};
    swprintf_s(time,NativeCommunityClockSeconds(Data())?L"%02u:%02u:%02u":L"%02u:%02u",now.wHour,now.wMinute,now.wSecond);
    CalendarAdd(L"clock:time",time,L"",NativePanelLayout::HeaderValue(width),false,false,L"label");
    wchar_t date[128]{};GetDateFormatEx(english?L"en-US":L"zh-CN",DATE_LONGDATE,&now,nullptr,date,128,nullptr);
    CalendarAdd(L"clock:date",date,L"",{20,74,width-20,94},false,false,L"label");
    bool seconds=NativeCommunityClockSeconds(Data());
    button(L"clock:seconds",Ui(L"显示秒（社区版）",L"Show seconds (community)"),NativePanelLayout::HeaderToggle(width),true,seconds);
    rows.back().control=L"toggle";rows.back().value=seconds?1:0;
    if(view==L"calendar"){
        CalendarAdd(L"previous",Ui(L"上个月 / 上一年",L"Previous month / year"),L"previous",{18,plan.Y(100),50,plan.Y(134)});
        CalendarAdd(L"heading",CalendarHeadingText(),L"mode",{54,plan.Y(100),width-54,plan.Y(134)});
        CalendarAdd(L"next",Ui(L"下个月 / 下一年",L"Next month / year"),L"next",{width-50,plan.Y(100),width-18,plan.Y(134)});
        if(yearMode){
            for(int m=1;m<=12;++m){
                float cell=(width-36)/3,x=18+(m-1)%3*cell,y=plan.Y(148)+(m-1)/3*(plan.Y(206)-plan.Y(148));
                CalendarAdd(L"month:"+std::to_wstring(m),std::to_wstring(m)+Ui(L"月",L""),L"month",{x,y,x+cell-4,y+plan.Y(198)-plan.Y(148)});
                rows.back().id=std::to_wstring(m);
            }
        }else{
            int lead=NativeCalendarLayout::Lead(year,month,firstWeekday),days=NativeCalendarLayout::Days(year,month);
            float total=((lead+days+6)/7)*plan.dayHeight;
            calendarGridOffset=std::clamp(calendarGridOffset,0.f,std::max(0.f,total-(plan.gridBottom-plan.gridTop)));
            for(int d=1;d<=days;++d){
                CalendarAdd(L"day:"+std::to_wstring(year)+L"-"+std::to_wstring(month)+L"-"+std::to_wstring(d),std::to_wstring(d),L"day",plan.Day(lead+d-1,calendarGridOffset),true,d==selectedDay&&year==selectedYear&&month==selectedMonth);
                auto &r=rows.back();r.id=std::to_wstring(d);r.offscreen=r.rect.top<plan.gridTop-.1f||r.rect.bottom>plan.gridBottom+.1f;
            }
        }
    }else if(view==L"countdown"){
        bool running=Bool(state,L"countdownRunning")&&CalendarCountdown()>0;
        if(running)CalendarAdd(L"clock:cd-display",NativeCalendarLayout::Countdown(CalendarCountdown()),L"",{22,plan.Y(144),width-22,plan.Y(292)},false,false,L"label");
        if(!running){
            for(bool hours:{true,false}){
                auto id=hours?L"clock:cd-hours":L"clock:cd-minutes";
                CalendarAdd(id,hours?Ui(L"倒计时小时",L"Countdown hours"):Ui(L"倒计时分钟",L"Countdown minutes"),L"clock-field",plan.Field(hours),!pending,false,L"text");
            }
        }
        int i=0;for(auto item:{std::pair{L"clock:cd-minus5",L"−5"},std::pair{L"clock:cd-minus1",L"−1"},std::pair{L"clock:cd-plus1",L"+1"},std::pair{L"clock:cd-plus5",L"+5"}}){
            float slot=(width-36-18)/4,x=18+i++*(slot+6);
            button(item.first,std::wstring(item.second)+Ui(L" 分",L" min"),{x,plan.Y(322),x+slot,plan.Y(356)},!running);
        }
        button(L"clock:cd-toggle",running?Ui(L"暂停",L"Pause"):CalendarCountdown()>0&&CalendarCountdown()!=1500000?Ui(L"继续",L"Resume"):Ui(L"开始",L"Start"),{18,plan.Y(372),width/2-4,plan.Y(410)},true,true);
        button(L"clock:cd-reset",Ui(L"重置",L"Reset"),{width/2+4,plan.Y(372),width-18,plan.Y(410)});
    }else{
        bool running=Bool(state,L"stopwatchRunning");
        CalendarAdd(L"clock:sw-display",NativeCalendarLayout::Stopwatch(CalendarStopwatch()),L"",{22,plan.Y(144),width-22,plan.Y(292)},false,false,L"label");
        int i=0;for(auto item:{std::pair{L"clock:sw-toggle",running?Ui(L"暂停",L"Pause"):CalendarStopwatch()>0?Ui(L"继续",L"Resume"):Ui(L"开始",L"Start")},std::pair{L"clock:sw-lap",Ui(L"计次",L"Lap")},std::pair{L"clock:sw-reset",Ui(L"重置",L"Reset")}}){
            float slot=(width-36-16)/3,x=18+i++*(slot+8);
            button(item.first,item.second,{x,plan.Y(372),x+slot,plan.Y(410)},item.first!=std::wstring(L"clock:sw-lap")||running,item.first==std::wstring(L"clock:sw-toggle"));
        }
        auto laps=state.GetNamedArray(L"laps",JsonArray{});float top=plan.Y(418),bottom=height-82,space=std::max(0.f,bottom-top);
        int shown=std::max(0,static_cast<int>(space/28)),count=static_cast<int>(laps.Size());
        calendarLapOffset=std::clamp(calendarLapOffset,0,std::max(0,count-shown));
        for(int n=calendarLapOffset;n<std::min(count,calendarLapOffset+shown);++n){
            auto lap=laps.GetObjectAt(n);auto number=std::to_wstring(static_cast<int>(Num(lap,L"number")));
            CalendarAdd(L"clock:lap:"+number,Ui(L"第 ",L"Lap ")+number+Ui(L" 次",L"")+L"    "+NativeCalendarLayout::Stopwatch(Num(lap,L"ms")),L"clock-lap",{width*.13f,top+(n-calendarLapOffset)*28,width*.87f,top+(n-calendarLapOffset+1)*28},false,false,L"label");
        }
    }
    button(L"clock:calendar",Ui(L"今天",L"Today"),plan.Tab(0),true,view==L"calendar");
    button(L"clock:countdown",Ui(L"倒计时",L"Timer"),plan.Tab(1),true,view==L"countdown");
    button(L"clock:stopwatch",Ui(L"秒表",L"Stopwatch"),plan.Tab(2),true,view==L"stopwatch");
    CalendarAdd(L"settings",Ui(L"日期和时间设置",L"Date and time settings"),L"date-settings",plan.Tab(3));
    for(auto const &[id,_]:edits)if(id.starts_with(L"clock:cd-")&&std::none_of(rows.begin(),rows.end(),[&](auto const&r){return r.id==id&&r.control==L"text";}))ShowInput(id,false);
    PlaceCalendarInputs();ScheduleCalendar();
}
inline void NativePopup::PlaceCalendarInputs(){
    if(kind!=L"@magic/calendar-popup"||!hwnd||!visible||measurement)return;
    long long minutes=static_cast<long long>(CalendarCountdown()/60000);
    auto plan=CalendarPlan();
    auto field=plan.Field(true);float size=std::clamp((field.bottom-field.top-8)*.70f,12.f,42.f);
    int pixels=static_cast<int>(std::lround(size*dpi/96));
    if(calendarFontPixels!=pixels){
        for(auto const &[id,edit]:edits)if(id.starts_with(L"clock:cd-"))SendMessageW(edit,WM_SETFONT,reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)),FALSE);
        if(calendarFont)DeleteObject(calendarFont);
        calendarFont=CreateFontW(-pixels,0,0,0,FW_LIGHT,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,NativeUiFont::Family().c_str());calendarFontPixels=pixels;
    }
    for(auto const&r:rows)if(r.action==L"clock-field"){
        auto edit=EnsureInput(r);SetWindowLongPtrW(edit,GWL_STYLE,GetWindowLongPtrW(edit,GWL_STYLE)|ES_NUMBER|ES_CENTER);SendMessageW(edit,EM_SETLIMITTEXT,2,0);
        if(!calendarDirty&&!composingInputs.contains(edit)){
            auto text=NativeCalendarLayout::Two(r.id.ends_with(L"hours")?minutes/60:minutes%60);
            calendarFilling=true;SetWindowTextW(edit,text.c_str());calendarFilling=false;
        }
        auto b=r.rect;auto px=[&](float x){return static_cast<int>(std::lround(x*dpi/96));};
        PlaceInput(r.id,px(contentX+b.left+2),px(contentY+b.top+4),std::max(1,px(b.right-b.left-4)),std::max(1,px(b.bottom-b.top-8)),!opening&&!dismissing&&!resizeInputsBlocked,calendarFont);
        EnableWindow(edit,r.enabled);
    }
}
inline float NativePopup::CalendarTextSize(std::wstring const&text,float maximum,float available){
    for(float size:{maximum,48.f,44.f,40.f,36.f,32.f,28.f,24.f,20.f,16.f,13.f}){
        if(size>maximum)continue;com_ptr<IDWriteTextLayout> layout;
        if(SUCCEEDED(app.graphics.text->CreateTextLayout(text.c_str(),static_cast<UINT32>(text.size()),app.graphics.Format(size,false),4096,200,layout.put()))){
            DWRITE_TEXT_METRICS metric{};layout->GetMetrics(&metric);if(metric.widthIncludingTrailingWhitespace<=available)return size;
        }
    }return 13;
}
inline void NativePopup::PaintCalendar(ID2D1DeviceContext*c){
    NativePaint p(c,app.graphics,dark);auto&t=p.theme;PaintPanelSurface(c);auto plan=CalendarPlan();auto view=CalendarView();
    SYSTEMTIME now{};GetLocalTime(&now);wchar_t text[128]{};
    swprintf_s(text,NativeCommunityClockSeconds(Data())?L"%02u:%02u:%02u":L"%02u:%02u",now.wHour,now.wMinute,now.wSecond);
    auto timeBounds=NativePanelLayout::HeaderValue(width);p.Text(text,timeBounds,CalendarTextSize(text,40,timeBounds.right-timeBounds.left),t.Ink(),600);
    GetDateFormatEx(english?L"en-US":L"zh-CN",0,&now,english?L"ddd, MMM d":L"M'月'd'日' dddd",text,128,nullptr);
    auto note=Str(Data(),L"clockError");if(note.empty())note=Str(CalendarState(),L"note");
    if(Bool(CalendarState(),L"countdownRunning")&&CalendarCountdown()<=0)note=Ui(L"计时结束",L"Timer finished");
    if(calendarTimedOut)note=Ui(L"未收到回执，请重新打开面板确认",L"No reply; reopen to confirm");
    p.Text(view==L"calendar"&&!note.empty()?note:std::wstring(text),{20,74,width-20,94},13,t.MaterialMuted());
    if(view==L"calendar"&&!yearMode){wchar_t const*zh=L"日一二三四五六";wchar_t const*en[]={L"Su",L"Mo",L"Tu",L"We",L"Th",L"Fr",L"Sa"};
        for(int i=0;i<7;++i)p.Text(english?en[(firstWeekday+i)%7]:std::wstring(1,zh[(firstWeekday+i)%7]),plan.Week(i),12,t.MaterialMuted(),500,DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    bool running=Bool(CalendarState(),L"countdownRunning")&&CalendarCountdown()>0;
    auto value=view==L"countdown"?NativeCalendarLayout::Countdown(CalendarCountdown()):NativeCalendarLayout::Stopwatch(CalendarStopwatch());
    for(int i=0;i<static_cast<int>(rows.size());++i){
        auto const&r=rows[i];if(r.offscreen||r.id==L"clock:time"||r.id==L"clock:date")continue;auto b=r.rect;
        if(r.id==L"clock:seconds"){
            auto slots=NativePanelLayout::HeaderToggleContent(width);PaintToggle(p,r,slots.toggle,true);p.Label(Ui(L"秒",L"sec"),slots.label,12,t.MaterialMuted());continue;
        }
        if(r.id==L"clock:cd-display"||r.id==L"clock:sw-display"){
            if(r.id==L"clock:cd-display"&&!running)continue;
            p.Text(value,b,CalendarTextSize(value,54,b.right-b.left),t.Ink(),300,DWRITE_TEXT_ALIGNMENT_CENTER);continue;
        }
        if(r.action==L"clock-field"){NativeInputChrome::Paint(p,b,NativeMetrics::PanelRadius,edits.contains(r.id)&&GetFocus()==edits.at(r.id));continue;}
        if(r.action==L"clock-lap"){p.Text(r.label,b,12,t.MaterialMuted(),500,DWRITE_TEXT_ALIGNMENT_CENTER);continue;}
        auto ink=!r.enabled?t.MaterialMuted():r.active?t.OnAccent():t.Ink();
        auto surface=InteractionRegion(i);surface.enabled=!r.offscreen;
        if(r.id.starts_with(L"clock:")&&r.active)p.RegionFill(surface,t.Accent());
        else if(r.id.starts_with(L"clock:")||r.key==L"settings")p.RegionFill(surface,t.SectionFilm());
        if(!r.id.starts_with(L"clock:")&&r.active)p.RegionFill(surface,t.Accent());
        p.Interaction(InteractionRegion(i),false,materialPreview&&i==hover,i==focus);
        if(r.key==L"previous"||r.key==L"next")p.Icon(r.key==L"previous"?L"chevron-left":L"chevron-right",{b.left+7,b.top+7,b.right-7,b.bottom-7},ink);
        else if(r.key==L"settings")p.Icon(L"settings",{b.left+12,b.top+9,b.right-12,b.bottom-9},ink);
        else if(r.action==L"day"&&!english){
            if(!r.active&&year==now.wYear&&month==now.wMonth&&_wtoi(r.id.c_str())==now.wDay)ink=t.Accent();
            using NativeChineseCalendar::DayMark;
            auto info=NativeChineseCalendar::Lookup(year,month,_wtoi(r.id.c_str()));
            float split=(b.top+b.bottom)/2.f+2.f,tag=info.mark==DayMark::None?0.f:11.f;
            if(info.sublabel.empty())p.Text(r.label,b,14.f,ink,500,DWRITE_TEXT_ALIGNMENT_CENTER);
            else{
                p.Text(r.label,{b.left,b.top,b.right-tag,split},13.5f,ink,500,DWRITE_TEXT_ALIGNMENT_CENTER);
                p.Text(info.sublabel,{b.left,split-1.f,b.right,b.bottom},9.f,r.active?t.OnAccent():info.isHighlight?t.Accent():t.MaterialMuted(),400,DWRITE_TEXT_ALIGNMENT_CENTER);
            }
            if(info.mark!=DayMark::None){
                bool rest=info.mark==DayMark::Rest;
                D2D1_COLOR_F color=t.Danger();
                if(r.active)color=t.OnAccent();else if(rest)color=D2D1::ColorF(dark?0x52c77c:0x2e9e5b);
                p.Text(std::wstring(rest?L"休":L"班"),{b.right-12,b.top+1,b.right,b.top+14},8.5f,color,600,DWRITE_TEXT_ALIGNMENT_CENTER);
            }
        }else {
            if(r.action==L"day"&&!r.active&&year==now.wYear&&month==now.wMonth&&_wtoi(r.id.c_str())==now.wDay)ink=t.Accent();
            p.Text(r.label,b,r.key==L"heading"?14.f:r.action==L"day"?15.f:12.5f,ink,r.key==L"heading"?600:500,DWRITE_TEXT_ALIGNMENT_CENTER);
        }
    }
    if(view==L"countdown"&&!running){
        auto a=plan.Field(true),b=plan.Field(false);
        p.Text(Ui(L"时",L"h"),{a.right, a.top,a.right+28,a.bottom},13,t.MaterialMuted(),400,DWRITE_TEXT_ALIGNMENT_CENTER);
        p.Text(Ui(L"分",L"m"),{b.right,b.top,width-14,b.bottom},13,t.MaterialMuted(),400,DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    if(view!=L"calendar"&&!note.empty())p.Text(note,{18,height-78,width-18,height-56},12,t.MaterialMuted(),400,DWRITE_TEXT_ALIGNMENT_CENTER);
}
inline void NativePopup::ScheduleCalendar(){
    if(!hwnd)return;KillTimer(hwnd,81);if(kind!=L"@magic/calendar-popup"||!visible||dismissing||measurement)return;
    SYSTEMTIME now{};GetLocalTime(&now);auto view=CalendarView();auto state=CalendarState();
    auto delay=NativeCalendarLayout::Delay(true,NativeCommunityClockSeconds(Data()),view==L"stopwatch"&&Bool(state,L"stopwatchRunning"),view==L"countdown"&&Bool(state,L"countdownRunning"),CalendarCountdown(),now.wMilliseconds,now.wSecond);
    if(calendarPendingUntil)delay=std::min(delay,250u);
    SetTimer(hwnd,81,delay,nullptr);
}
inline void NativePopup::CalendarTick(){
    if(kind!=L"@magic/calendar-popup"||!visible||dismissing)return;
    bool expired=Bool(CalendarState(),L"countdownRunning")&&CalendarCountdown()<=0;
    if(calendarPendingUntil&&GetTickCount64()>=calendarPendingUntil){calendarPendingUntil=0;calendarQueuedTab.clear();calendarTimedOut=true;BuildRows();}
    if(expired!=calendarExpired){calendarExpired=expired;BuildRows();}
    SYSTEMTIME now{};GetLocalTime(&now);wchar_t time[32]{},date[128]{};
    swprintf_s(time,NativeCommunityClockSeconds(Data())?L"%02u:%02u:%02u":L"%02u:%02u",now.wHour,now.wMinute,now.wSecond);
    GetDateFormatEx(english?L"en-US":L"zh-CN",DATE_LONGDATE,&now,nullptr,date,128,nullptr);
    for(auto&r:rows)if(r.id==L"clock:time")r.label=time;else if(r.id==L"clock:date")r.label=date;else if(r.id==L"clock:sw-display")r.label=NativeCalendarLayout::Stopwatch(CalendarStopwatch());else if(r.id==L"clock:cd-display")r.label=NativeCalendarLayout::Countdown(CalendarCountdown());
    Draw();ScheduleCalendar();
}
inline void NativePopup::CalendarSend(std::wstring const&id){
    if(!visible||dismissing)return;
    // Keep one in-flight clock command. Rapid tab clicks update the destination
    // without ever replaying a start, pause, reset or lap command.
    if(calendarPendingUntil){
        if(CalendarTab(id))calendarQueuedTab=id;
        return;
    }
    PopupRow row;row.id=id;row.action=L"clock-command";if(id==L"clock:seconds"){row.control=L"toggle";row.value=NativeCommunityClockSeconds(Data())?1:0;}
    calendarPendingUntil=GetTickCount64()+5000;calendarSentEdit=calendarEditSerial;calendarSentDraft=id!=L"clock:seconds";calendarTimedOut=false;Command(row);BuildRows();Draw();ScheduleCalendar();
}
inline bool NativePopup::CalendarActivate(PopupRow const&row){
    if(kind!=L"@magic/calendar-popup")return false;
    if(row.action==L"clock-field"){auto it=edits.find(row.id);if(it!=edits.end()){SetFocus(it->second);SendMessageW(it->second,EM_SETSEL,0,-1);}return true;}
    if(row.action!=L"clock-command")return false;
    if(row.id==L"clock:calendar"){SYSTEMTIME now{};GetLocalTime(&now);year=selectedYear=now.wYear;month=selectedMonth=now.wMonth;selectedDay=now.wDay;yearMode=false;calendarGridOffset=0;}
    CalendarSend(row.id);return true;
}
inline bool NativePopup::CalendarNormalize(HWND edit){
    if(kind!=L"@magic/calendar-popup")return false;
    auto it=std::find_if(edits.begin(),edits.end(),[&](auto const&e){return e.second==edit&&e.first.starts_with(L"clock:cd-");});
    if(it==edits.end())return false;if(calendarFilling||CalendarView()!=L"countdown")return true;
    wchar_t text[16]{};GetWindowTextW(edit,text,16);std::wstring digits;for(wchar_t ch:text)if(ch>=L'0'&&ch<=L'9'&&digits.size()<2)digits+=ch;
    if(digits!=text){calendarFilling=true;SetWindowTextW(edit,digits.c_str());SendMessageW(edit,EM_SETSEL,digits.size(),digits.size());calendarFilling=false;}
    calendarDirty=true;++calendarEditSerial;return true;
}
inline bool NativePopup::CalendarEditMessage(HWND edit,UINT message,WPARAM w,LPARAM l){
    if(kind!=L"@magic/calendar-popup")return false;
    auto it=std::find_if(edits.begin(),edits.end(),[&](auto const&e){return e.second==edit&&e.first.starts_with(L"clock:cd-");});
    if(it==edits.end())return false;
    if(message==WM_CHAR&&(w==VK_RETURN||w==VK_TAB||w==VK_ESCAPE))return true;
    if(message==WM_KEYDOWN&&!composingInputs.contains(edit)){
        if(w==VK_RETURN){CalendarSend(L"clock:cd-set");SetFocus(hwnd);return true;}
        if(w==VK_ESCAPE){calendarDirty=false;PlaceCalendarInputs();SetFocus(hwnd);return true;}
        if(w==VK_TAB){auto next=edits.find(it->first.ends_with(L"hours")?L"clock:cd-minutes":L"clock:cd-hours");if(next!=edits.end())SetFocus(next->second);return true;}
    }
    if(message==WM_MOUSEWHEEL){
        if((!Bool(CalendarState(),L"countdownRunning")||CalendarCountdown()<=0)&&!calendarPendingUntil){
            int total=0;for(auto const&[id,field]:edits)if(id==L"clock:cd-hours"||id==L"clock:cd-minutes"){wchar_t text[8]{};GetWindowTextW(field,text,8);total+=std::clamp(_wtoi(text),0,id.ends_with(L"hours")?99:59)*(id.ends_with(L"hours")?60:1);}
            total=std::clamp(total+(GET_WHEEL_DELTA_WPARAM(w)>0?1:-1)*(it->first.ends_with(L"hours")?60:1),1,5999);
            calendarFilling=true;SetWindowTextW(edits.at(L"clock:cd-hours"),NativeCalendarLayout::Two(total/60).c_str());SetWindowTextW(edits.at(L"clock:cd-minutes"),NativeCalendarLayout::Two(total%60).c_str());calendarFilling=false;calendarDirty=true;++calendarEditSerial;
        }return true;
    }
    // Own-panel clicks consume the draft together with their action, so blur
    // must not send a competing command before the click.
    if(message==WM_KILLFOCUS&&CalendarView()==L"countdown"&&!calendarPendingUntil&&!calendarFilling&&reinterpret_cast<HWND>(w)!=hwnd&&!InputFamily(reinterpret_cast<HWND>(w))&&calendarDirty&&!closing&&!dismissing)CalendarSend(L"clock:cd-set");
    return false;
}
inline void NativePopup::CalendarWheel(int steps){
    if(CalendarView()==L"stopwatch")calendarLapOffset=std::max(0,calendarLapOffset-steps*3);
    else if(CalendarView()==L"calendar"&&!yearMode)calendarGridOffset=std::max(0.f,calendarGridOffset-steps*44);
    BuildRows();Draw();
}
inline void NativePopup::CalendarReveal(int index){
    if(index<0||index>=static_cast<int>(rows.size())||rows[index].action!=L"day")return;
    auto plan=CalendarPlan();auto r=rows[index].rect;
    if(r.top<plan.gridTop)calendarGridOffset=std::max(0.f,calendarGridOffset+r.top-plan.gridTop);
    else if(r.bottom>plan.gridBottom)calendarGridOffset+=r.bottom-plan.gridBottom;
    BuildRows();Draw();
}
inline bool NativePopup::CalendarKey(UINT key){
    if(kind!=L"@magic/calendar-popup")return false;
    if(key==VK_PRIOR||key==VK_NEXT){if(CalendarView()==L"calendar"){NativeCalendarLayout::MoveMonth(year,month,key==VK_NEXT?1:-1);calendarGridOffset=0;BuildRows();Draw();}else CalendarWheel(key==VK_PRIOR?1:-1);return true;}
    return false;
}
