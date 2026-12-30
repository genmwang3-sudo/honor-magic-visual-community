#pragma once
#include "native-appearance.h"
#include "native-card-surface.h"
#include "native-clock-contrast.h"
#include "native-storage-card.h"
#include "native-cpu-temperature.h"
// Declarative preview70 cards: no HTML engine, script evaluation or network I/O.
inline std::wstring CardNumber(double value, int precision=0)
{
    wchar_t text[64];swprintf_s(text,L"%.*f",precision,value);return text;
}
inline std::wstring CardPercent(JsonObject const &data,wchar_t const *key)
{
    auto value=data?data.TryLookup(key):nullptr;
    return value&&value.ValueType()==JsonValueType::Number?CardNumber(Clamp(static_cast<float>(value.GetNumber()),0,100))+L"%":L"—";
}
// Compare what is displayed, including the full floating-point ring input.
// Do not retain packet JSON, surfaces or a history of past readings.
struct NativeResourceFrame {
    struct Status {
        std::wstring cpu,gpu,cpuValue,detail,gpuValue;
        bool operator==(Status const &)const=default;
    };
    struct Gauge {
        float used{};
        std::wstring capacity;
        bool available{};
        bool operator==(Gauge const &)const=default;
    };
    static Status ReadStatus(JsonObject const &data){
        auto cpu=NativeCpuTemperature::Describe(Num(data,L"cpuTemperature",-1),Str(data,L"cpuTemperatureSource"),Str(data,L"cpuTemperatureStatus"));
        double gpu=Num(data,L"gpuTemperature",-1);
        return {CardPercent(data,L"cpu"),CardPercent(data,L"gpu"),cpu.value,cpu.detail,
                gpu>0&&gpu<=150?std::to_wstring(std::lround(gpu))+L" °C":L"—"};
    }
    static Gauge ReadGauge(double all,double available){
        if(!(all>0))return {0,L"—"};
        auto gib=[](double v){return CardNumber(v/1073741824,v/1073741824>=100?0:1);};
        return {Clamp(static_cast<float>((all-available)/all),0,1),gib(all-available)+L"/"+gib(all)+L" GiB",true};
    }
    static std::array<Gauge,2> ReadStorage(JsonObject const &data){
        double total=0,free=0,diskTotal=0,diskFree=0;
        if(data){
            auto memory=data.TryLookup(L"memory");
            if(memory&&memory.ValueType()==JsonValueType::Object){
                auto m=memory.GetObject();total=Num(m,L"total");free=Num(m,L"free");
            }
            auto disks=data.TryLookup(L"disks");
            if(disks&&disks.ValueType()==JsonValueType::Array)for(auto const &v:disks.GetArray()){
                if(v.ValueType()!=JsonValueType::Object)continue;
                auto d=v.GetObject();diskTotal+=Num(d,L"total");diskFree+=Num(d,L"free");
            }
        }
        return {ReadGauge(total,free),ReadGauge(diskTotal,diskFree)};
    }
    std::optional<Status> status;
    std::optional<std::array<Gauge,2>> storage;
    long long root{};
    float dpi{};
    bool signedIn{};
    Status const &StatusFor(JsonObject const &data){
        if(!status)status=ReadStatus(data);
        return *status;
    }
    auto const &StorageFor(JsonObject const &data){
        if(!storage)storage=ReadStorage(data);
        return *storage;
    }
    void SkipUnchanged(NativeResourceFrame const &next,int &statuses,int &stores)const{
        if(root!=next.root||dpi!=next.dpi)return;
        if(status==next.status)statuses=0;
        if(storage==next.storage&&signedIn==next.signedIn)stores=0;
    }
};
#include "native-system-cards.h"
void Window::PaintCard(ID2D1DeviceContext *c,Tile const &tile,D2D1_RECT_F r,NativeCardRenderPurpose purpose)
{
    D2D1_MATRIX_3X2_F transform;c->GetTransform(&transform);
    try{PaintCardContent(c,tile,r,purpose);c->SetTransform(transform);}
    catch(hresult_error const&error){collectingResources=nullptr;cardPaintFailed=true;c->SetTransform(transform);NativePaint p(c,app.graphics,Preview70Theme::systemDark);p.Fill(r,p.theme.Raised(),NativeMetrics::PanelRadius);p.Text(L"卡片暂不可用",r,13,p.theme.MaterialMuted(),400,DWRITE_TEXT_ALIGNMENT_CENTER);JsonObject d;Put(d,L"type",Str(tile.card,L"type"));Put(d,L"hresult",static_cast<double>(static_cast<int32_t>(error.code())));app.Telemetry(L"card-content-failed",d);}
}
void Window::PaintCardContent(ID2D1DeviceContext *c,Tile const &tile,D2D1_RECT_F r,NativeCardRenderPurpose purpose)
{
    if(PaintPresetCard(*this,c,tile,r,purpose))return;
    auto type=Str(tile.card,L"type");bool clock=type==L"system.media"&&NativeMediaPlaying(app.model.mediaData)||type==L"system.clock",wide=clock&&Num(tile.card,L"columns",4)>=4,system=type.rfind(L"system.",0)==0;
    auto contentSize=NativeCardGeometry::RenderContent(tile,r);float baseWidth=contentSize.x,baseHeight=contentSize.y,scale=(r.right-r.left)/baseWidth;
    D2D1_MATRIX_3X2_F old;c->GetTransform(&old);
    c->SetTransform(D2D1::Matrix3x2F::Scale(scale,scale)*D2D1::Matrix3x2F::Translation(r.left,r.top)*old);
    auto customValue=tile.card.TryLookup(L"custom");JsonObject custom=nullptr;
    if(customValue&&customValue.ValueType()==JsonValueType::Object)custom=customValue.GetObject();
    bool dark=system?Preview70Theme::systemDark:custom&&Str(custom,L"tone")==L"light";auto align=custom?Str(custom,L"align"):L"left";
    NativePaint p(c,app.graphics,dark);p.theme.card=true;p.theme.cardInk=NativeCardSurface::Ink(type,dark);p.cardTypography=!custom;
    p.textFloor=purpose!=NativeCardRenderPurpose::Preview?NativeCardType::ReadabilityFloor(RootUnit()):0.f;
    auto white=p.theme.Ink();auto muted=p.theme.MaterialMuted();
    const float radius=NativeCardGeometry::Radius(r.right-r.left,static_cast<float>(Num(tile.card,L"columns",2)))/scale;p.cardRadius=radius;
    if(!clock)NativeCardSurface::Paint(p,baseWidth,baseHeight,NativeLowPower(app.model),NativeCardSurface::Glass(*this,tile,purpose));
    auto text=[&](std::wstring const &value,D2D1_RECT_F bounds,float size=12.0f,bool center=false){
        p.Text(value,bounds,size,system&&!wide?white:D2D1::ColorF(dark?0xffffff:0x191919),400,
            center||align==L"center"?DWRITE_TEXT_ALIGNMENT_CENTER:align==L"right"?DWRITE_TEXT_ALIGNMENT_TRAILING:DWRITE_TEXT_ALIGNMENT_LEADING,0,true);
    };
    auto number=[&](std::wstring const &value,D2D1_RECT_F bounds,float size){p.CardValue(value,bounds,size,system&&!wide?white:D2D1::ColorF(dark?0xffffff:0x191919),400,align==L"center"?DWRITE_TEXT_ALIGNMENT_CENTER:align==L"right"?DWRITE_TEXT_ALIGNMENT_TRAILING:DWRITE_TEXT_ALIGNMENT_LEADING);};
    SYSTEMTIME now{};GetLocalTime(&now);
    wchar_t time[32];swprintf_s(time,L"%02u:%02u",now.wHour,now.wMinute);
    JsonObject content=custom?custom.GetNamedObject(L"content"):JsonObject{};
    auto kind=custom?Str(custom,L"kind"):L"";
    if(type==L"system.clock"||kind==L"clock"){
        std::wstring date=std::to_wstring(now.wMonth)+L"月"+std::to_wstring(now.wDay)+L"日 星期"+std::wstring(1,L"日一二三四五六"[now.wDayOfWeek]);
        if(kind==L"clock"&&Bool(content,L"hour12"))swprintf_s(time,L"%02u:%02u",(now.wHour+11)%12+1,now.wMinute);
        if(kind==L"clock"&&Bool(content,L"showSeconds"))swprintf_s(time,L"%02u:%02u:%02u",Bool(content,L"hour12")?(now.wHour+11)%12+1:now.wHour,now.wMinute,now.wSecond);
        float size=82;if(auto settings=tile.card.TryLookup(L"settings");settings&&settings.ValueType()==JsonValueType::Object)size=static_cast<float>(Num(settings.GetObject(),L"fontSize",82));
        if(size!=56&&size!=72&&size!=82&&size!=92&&size!=108)size=82;
        int weight=900;if(auto s=tile.card.TryLookup(L"settings");s&&s.ValueType()==JsonValueType::Object)weight=static_cast<int>(Num(s.GetObject(),L"fontWeight",900));if(weight!=300&&weight!=900)weight=900;
        if(clock){if(!wide)size=56;float opacity=.82f;if(auto settings=tile.card.TryLookup(L"settings");settings&&settings.ValueType()==JsonValueType::Object)opacity=Clamp(static_cast<float>(Num(settings.GetObject(),L"inkOpacity",.82)),0,1);auto ink=p.theme.Ink();if(purpose==NativeCardRenderPurpose::Preview)ink=D2D1::ColorF(0xffffff,opacity);else if(!materialPreview)ink=D2D1::ColorF(dark?0x121212:0xffffff,opacity);else ink.a=opacity;auto dim=ink;dim.a*=.85f;
            float dateHeight=wide?18.f:std::max(14.f,p.FontSize(11.f)*1.2f),gap=wide?13.f:4.f;
            if(!wide||Num(tile.card,L"rows",2)==1)size=std::max(1.f,std::min(size,baseHeight-dateHeight-gap-8));
            float groupHeight=dateHeight+gap+size,top=(baseHeight-groupHeight)/2;
            POINT origin{};
            if(!materialPreview&&purpose!=NativeCardRenderPurpose::Preview&&labelBackground.available&&
               NativeClockContrast::Enabled(tile.card.GetNamedObject(L"settings",JsonObject{}))&&ClientToScreen(hwnd,&origin)){
                // Drag snapshots are drawn at a local origin; use the source tile's screen position.
                auto bounds=purpose==NativeCardRenderPurpose::Detached?CardBounds(tile.key):r;
                ink=D2D1::ColorF(NativeClockContrast::Ink(labelBackground,origin,dpi,bounds,scale,top+dateHeight+gap,top+groupHeight),opacity);
                dim=D2D1::ColorF(NativeClockContrast::Ink(labelBackground,origin,dpi,bounds,scale,top,top+dateHeight),opacity*.85f);
            }
            p.Text(date,{0,top,baseWidth,top+dateHeight},wide?15.f:11.f,dim,weight==300?300:500,DWRITE_TEXT_ALIGNMENT_CENTER,1);
            p.CardValue(time,{0,top+dateHeight+gap,baseWidth,top+groupHeight},size,ink,weight,DWRITE_TEXT_ALIGNMENT_CENTER,1);
        }else{number(time,{14,baseHeight/2-26,baseWidth-14,baseHeight/2+26},36);}
    }else if(type==L"system.calendar"){
        p.Text(std::to_wstring(now.wMonth)+L"月",{14,14,170,28},12.5f,white,500);
        using namespace std::chrono;year_month_day first{year{now.wYear},month{now.wMonth},day{1}};
        int lead=static_cast<int>(weekday{sys_days{first}}.iso_encoding())-1;
        int days=static_cast<int>(static_cast<unsigned>((year{now.wYear}/month{now.wMonth}/last).day()));
        int rows=(lead+days+6)/7;float rh=133.0f/(rows+1),cell=156.0f/7;
        for(int i=0;i<7;i++)p.Text(std::wstring(1,L"一二三四五六日"[i]),{14+i*cell,37,14+(i+1)*cell,37+rh},8.5f,muted,400,DWRITE_TEXT_ALIGNMENT_CENTER);
        for(int d=1;d<=days;d++){
            int index=lead+d-1;float x=14+(index%7)*cell,y=37+(index/7+1)*rh;
            if(d==now.wDay)c->FillEllipse({{x+cell/2,y+rh/2},9.5f,9.5f},p.Color(D2D1::ColorF(dark?0xffffff:0x1c1d21,dark?.14f:.12f)));
            p.Text(std::to_wstring(d),{x,y,x+cell,y+rh},10.5f,white,d==now.wDay?700:400,DWRITE_TEXT_ALIGNMENT_CENTER,1);
        }
    }else if(type==L"system.status"){
        p.resourceText=true;
        NativeResourceFrame scratch;
        auto const &state=(collectingResources&&purpose==NativeCardRenderPurpose::Desktop?*collectingResources:scratch).StatusFor(app.model.cardData);
        auto section=[&](wchar_t const *label,float top,bool cpu){
            if(cpu)p.Text(state.detail,{47,top-3,169,top+15},8.5f,muted,400,DWRITE_TEXT_ALIGNMENT_TRAILING,1);
            p.Text(label,{15,top-3,169,top+15},12,white,500);
            for(int i=0;i<2;i++){float y=top+16.75f+i*24;
                p.Icon(i?L"temperature":L"gauge",{14,y+6,25,y+17},muted);
                p.Text(i?L"温度":L"使用率",{31,y,117,y+24},10,muted);
                p.Text(i?(cpu?state.cpuValue:state.gpuValue):(cpu?state.cpu:state.gpu),{118,y,170,y+24},13,white,600,DWRITE_TEXT_ALIGNMENT_TRAILING,1);}
        };
        section(L"CPU",15,true);p.Line(15,92,169,92,p.theme.Gray(900,.14f));
        section(L"GPU",99.5f,false);
    }else if(type==L"system.storage"){
        p.resourceText=true;
        auto gauge=NativeStorageCard::GaugeFor(p);
        NativeResourceFrame scratch;
        auto const &values=(collectingResources&&purpose==NativeCardRenderPurpose::Desktop?*collectingResources:scratch).StorageFor(app.model.cardData);
        auto block=[&](wchar_t const *name,float top,bool disk){
            auto const &value=values[disk?1:0];
            float used=value.used;
            auto ink=disk&&used>=.75f?D2D1::ColorF(dark?0xff8a4c:0xf07828):white;
            p.Text(name,{15,top-3,gauge.TextRight(),top+15},12,white,500);
            p.CardValue(value.capacity,{15,top+17,gauge.TextRight(),top+35},11.5f,ink,400,DWRITE_TEXT_ALIGNMENT_LEADING,1);
            float cy=disk?134.25f:49.75f;p.Ring(gauge.center,cy,gauge.radius,used,ink,NativeStorageCard::Gauge::Stroke);
            p.CardValue(value.available?CardNumber(used*100)+L"%":L"—",gauge.TextBounds(cy),NativeStorageCard::Gauge::TextSize,ink,600,DWRITE_TEXT_ALIGNMENT_CENTER,1);
            if(disk&&app.model.honorSignedIn)p.Text(L"打开管家清理",{15,142,gauge.TextRight(),165},9.5f,white);
        };
        block(L"RAM",33,false);p.Line(15,92,169,92,p.theme.Gray(900,.14f));block(L"磁盘",106.5f,true);
    }else if(type==L"system.memory-clean"){
        p.resourceText=true;
        NativeResourceFrame scratch;
        auto const &value=(collectingResources&&purpose==NativeCardRenderPurpose::Desktop?*collectingResources:scratch).StorageFor(app.model.cardData)[0];
        float used=value.used;
        auto ringColor=used>=.80f?D2D1::ColorF(dark?0xff8a4c:0xf07828):p.theme.Accent();
        std::wstring pct=value.available?CardNumber(used*100)+L"%":L"—";
        if(baseHeight<120){
            p.Ring(36,baseHeight/2,22,used,ringColor,4.5f);
            p.CardValue(pct,{14,baseHeight/2-10,58,baseHeight/2+10},10.5f,white,600,DWRITE_TEXT_ALIGNMENT_CENTER,1);
            p.Text(L"内存",{68,12,baseWidth-12,28},11.5f,white,500);
            p.CardValue(value.capacity,{68,28,baseWidth-12,42},9.0f,muted,400,DWRITE_TEXT_ALIGNMENT_LEADING,1);
            D2D1_RECT_F btn{68,46,baseWidth-12,72};
            p.Fill(btn,p.theme.Accent(),8);
            p.Text(L"立即清理",btn,10.5f,D2D1::ColorF(0xffffff),600,DWRITE_TEXT_ALIGNMENT_CENTER,1);
        }else{
            p.Text(L"内存清理",{15,12,baseWidth-15,30},12,white,500);
            p.Ring(baseWidth/2,74,34,used,ringColor,6.0f);
            p.CardValue(pct,{baseWidth/2-30,60,baseWidth/2+30,88},17.0f,white,700,DWRITE_TEXT_ALIGNMENT_CENTER,1);
            p.CardValue(value.capacity,{12,114,baseWidth-12,132},10.0f,muted,400,DWRITE_TEXT_ALIGNMENT_CENTER,1);
            D2D1_RECT_F btn{16,140,baseWidth-16,168};
            p.Fill(btn,p.theme.Accent(),10);
            p.Text(L"立即清理",btn,11.5f,D2D1::ColorF(0xffffff),600,DWRITE_TEXT_ALIGNMENT_CENTER,1);
        }
    }else if(kind==L"text"){
        text(Str(content,L"title"),{14,13,baseWidth-14,47},12);
        text(Str(content,L"body"),{14,53,baseWidth-14,baseHeight-12},Str(content,L"bodySize")==L"l"?22.0f:Str(content,L"bodySize")==L"s"?13.0f:16.0f);
    }else if(kind==L"shortcut"){
        text(tile.name,{14,10,baseWidth-14,35},12);int i=0;
        for(auto const &value:content.GetNamedArray(L"items")){auto item=value.GetObject();p.Fill({14,39+i*22.0f,baseWidth-14,59+i*22.0f},D2D1::ColorF(0x888888,.13f),6);NativeCardText(p,Str(item,L"label"),{24,39+i*22.0f,baseWidth-24,59+i*22.0f},12,400,align==L"center"?DWRITE_TEXT_ALIGNMENT_CENTER:align==L"right"?DWRITE_TEXT_ALIGNMENT_TRAILING:DWRITE_TEXT_ALIGNMENT_LEADING);i++;}
    }else if(kind==L"countdown"){
        text(Str(content,L"label"),{14,17,baseWidth-14,47},12);auto target=Str(content,L"target");
        int year=now.wYear,month=now.wMonth,day=now.wDay,hour=0,minute=0;
        if(target.size()==5)swscanf_s(target.c_str(),L"%d:%d",&hour,&minute);
        else swscanf_s(target.c_str(),L"%d-%d-%d %d:%d",&year,&month,&day,&hour,&minute);
        using namespace std::chrono;auto date=year_month_day{std::chrono::year{year},std::chrono::month{static_cast<unsigned>(month)},std::chrono::day{static_cast<unsigned>(day)}};
        auto today=year_month_day{std::chrono::year{now.wYear},std::chrono::month{now.wMonth},std::chrono::day{now.wDay}};
        long long left=duration_cast<seconds>(sys_days{date}-sys_days{today}+hours{hour-now.wHour}+minutes{minute-now.wMinute}-seconds{now.wSecond}).count();
        if(left<0&&target.size()==5)left+=86400;
        auto format=Str(content,L"format");std::wstring value=left<=0?Str(content,L"doneText"):format==L"d"?std::to_wstring((left+86399)/86400)+L"天":std::to_wstring(left/3600)+L":"+(left%3600/60<10?L"0":L"")+std::to_wstring(left%3600/60);
        if(format==L"hms"&&left>0)value+=L":"+(left%60<10?std::wstring(L"0"):L"")+std::to_wstring(left%60);
        D2D1_RECT_F bounds{12,baseHeight/2-10,baseWidth-12,baseHeight/2+42};
        if(left<=0)text(value,bounds,36,align==L"center");else number(value,bounds,36);
    }else text(tile.name,{14,32,170,150},18,true);
    c->SetTransform(old);
}
void Window::CardAction(std::wstring const &key,std::wstring const &kind,int index)
{
    auto tile=Find(key);if(!tile||!tile->card||cardLifecycleHidden==key)return;
    if(kind==L"countdown-edit"||kind==L"recorder-toggle"||kind==L"recorder-open"||
       kind==L"recorder-folder"||kind==L"recorder-mic-settings"||kind==L"usage-retry")AllowSetForegroundWindow(app.parent);
    if(kind==L"handoff-edit"||kind==L"honor-open"||kind==L"image-save"||kind==L"weather-city"||kind==L"weather-info"||kind==L"cleanup"||kind==L"shortcut"||kind==L"todo-add"||kind==L"todo-edit"||kind==L"todo-completed"||kind==L"weibo-open"||kind==L"weibo-more")AllowSetForegroundWindow(app.parent);
    JsonObject request;Put(request,L"op",std::wstring(L"card-action"));Put(request,L"board",boardId);Put(request,L"cardId",Str(tile->card,L"id"));Put(request,L"kind",kind);Put(request,L"index",static_cast<double>(index));
    if(kind==L"recorder-stop"||kind==L"recorder-pause"||kind==L"recorder-resume"||kind==L"recorder-toggle")
        Put(request,L"recorderVersion",Num(app.model.activity.Get(L"system.recorder",tile->card),L"version",-1));
    if(Str(tile->card,L"type")==L"system.bilibili"){
        auto view=bilibiliViews[tile->key]==L"following"?L"following":L"dynamic";Put(request,L"view",std::wstring(view));auto rows=NativeBiliRows(*this,*tile);
        Put(request,L"rowId",index>=0&&index<static_cast<int>(rows.Size())?Str(rows.GetAt(index).GetObject(),L"id"):L"");
        if(kind==L"bili-logout"){ConfirmBilibiliLogout(request,key);return;}
        if(kind==L"bili-open"||kind==L"bili-profile")AllowSetForegroundWindow(app.parent);
    }
    if(kind==L"weibo-open"){auto rows=app.model.weiboData?app.model.weiboData.GetNamedArray(L"entries",JsonArray{}):JsonArray{};if(index<0||index>=static_cast<int>(rows.Size()))return;Put(request,L"entryId",Str(rows.GetAt(index).GetObject(),L"id"));}
    if(Str(tile->card,L"type")==L"system.week")Put(request,L"date",NativeWeekSelected(*this,*tile));
    if((kind==L"todo-toggle"||kind==L"todo-edit")&&index>=0){auto values=NativeTodoData(*this,*tile).GetNamedArray(L"items",JsonArray{});
        if(index<static_cast<int>(values.Size())){auto item=values.GetAt(index).GetObject();Put(request,L"itemId",Str(item,L"id"));request.Insert(L"done",JsonValue::CreateBooleanValue(!Bool(item,L"done")));}
        else if(kind==L"todo-toggle")return;
    }
    if(kind==L"remove")app.PrepareCardRemove(*this,*tile);
    app.Request(request);
}

void Window::UpdateCardClock()
{
    KillTimer(hwnd,73);
    if(!app.model.components||sessionPaused||!IsWindowVisible(hwnd)||IsIconic(hwnd)||(app.model.desktopRuntime&&desktopVisibility==false))return;
    bool clock=false,seconds=false,countdown=false;auto board=app.model.Find(boardId);
    if(board)for(auto const &tile:board->tiles)if(tile.card){
        auto type=Str(tile.card,L"type");
        countdown|=type==NativeActivity::Countdown;
        if(type==L"system.media"&&NativeMediaPlaying(app.model.mediaData)){clock=true;seconds=true;}if(type==L"system.clock"||type==L"system.calendar"||type==L"system.week")clock=true;
        auto custom=tile.card.TryLookup(L"custom");
        if(custom&&custom.ValueType()==JsonValueType::Object){auto value=custom.GetObject();auto kind=Str(value,L"kind");clock|=kind==L"clock"||kind==L"countdown";
            if(kind==L"clock"||kind==L"countdown"){auto content=value.GetNamedObject(L"content");seconds|=Bool(content,L"showSeconds")||Str(content,L"format")==L"hms";}}
    }
    SYSTEMTIME now{};GetLocalTime(&now);
    // Share the existing clock. A lone countdown only needs a wake at midnight.
    countdownDay=countdown?NativeActivityData::Day(now):0;
    if(clock)SetTimer(hwnd,73,seconds?1000-now.wMilliseconds:60000-now.wSecond*1000-now.wMilliseconds,nullptr);
    else if(countdown)SetTimer(hwnd,73,NativeActivityData::UntilMidnight(now),nullptr);
}

// Retain the root surface, update only demanded card rectangles. The returned
// interop offset identifies the update rectangle's top-left in the draw target.
// Only card-data takes this route. Explicit repaints (theme, layout, sign-in,
// drag completion and device recovery) must never be suppressed by sampling.
void Window::RefreshResourceCards()
{
    if(foregroundFolder||sessionPaused||!IsWindowVisible(hwnd)||IsIconic(hwnd)||(app.model.desktopRuntime&&!desktopVisibility))return;
    if(app.model.desktopRuntime&&MonitorCoveredByFullscreen())return;
    auto board=app.model.Find(boardId);
    if(!board)return;
    int statusCount=0,storageCount=0,memoryCleanCount=0;
    for(auto const &tile:board->tiles){
        if(!tile.card)continue;
        auto type=Str(tile.card,L"type");
        if(type!=L"system.status"&&type!=L"system.storage"&&type!=L"system.memory-clean")continue;
        auto r=RootBounds(tile.key);
        if(r.right<=0||r.bottom<=0||r.left>=width||r.top>=height||r.right<=r.left||r.bottom<=r.top)continue;
        if(type==L"system.status")++statusCount;else if(type==L"system.storage")++storageCount;else ++memoryCleanCount;
    }
    int storageTotal=storageCount+memoryCleanCount;
    if(!statusCount&&!storageTotal){resourceFrame.reset();return;}
    if(!desktopSurface||!desktopStamp.valid||GridEditing()||!ProjectionReady()){
        resourceFrame.reset();DrawCards(true);return;
    }
    NativeResourceFrame next;
    next.root=rootRedraws;next.dpi=dpi;next.signedIn=app.model.honorSignedIn;
    if(statusCount)next.status=NativeResourceFrame::ReadStatus(app.model.cardData);
    if(storageTotal)next.storage=NativeResourceFrame::ReadStorage(app.model.cardData);
    if(resourceFrame)resourceFrame->SkipUnchanged(next,statusCount,storageTotal);
    if(!statusCount&&!storageTotal)return;
    auto before=cardRedraws;
    // Invalidate before any fallible draw. A partial result must be retried.
    if(resourceFrame)resourceFrame->root=-1;
    cardPaintFailed=false;
    int kinds=(statusCount?1:0)+(storageCount?1:0)+(memoryCleanCount?1:0);
    std::wstring target=kinds==1?(statusCount?L"system.status":storageCount?L"system.storage":L"system.memory-clean"):L"";
    DrawCards(true,target);
    if(!cardPaintFailed&&cardRedraws-before==statusCount+storageTotal&&desktopStamp.valid&&rootRedraws==next.root)
    {
        if(!resourceFrame)resourceFrame=std::make_unique<NativeResourceFrame>();
        *resourceFrame=std::move(next);
    }
}
void Window::DrawCards(bool resources,std::wstring const &filter,SYSTEMTIME const *tick)
{
    ValidateFileHover();
    if(GridEditing())return;
    if(!ProjectionReady())return;
    if(!hwnd||sessionPaused||!IsWindowVisible(hwnd)||IsIconic(hwnd)||(app.model.desktopRuntime&&desktopVisibility==false))return;
    if(app.model.desktopRuntime&&MonitorCoveredByFullscreen())return;
    if(!desktopSurface||!desktopStamp.valid){Draw();return;}
    NativeRenderScope rendering(app.relay);if(!rendering){InvalidateRect(hwnd,nullptr,FALSE);return;}
    PaintReadyCards(resources,filter,tick);
}
void Window::PaintReadyCards(bool resources,std::wstring const &filter,SYSTEMTIME const *tick)
{
    auto targetSurface=desktopSurface;if(!targetSurface)return;
    auto board=app.model.Find(boardId);if(!board)return;
    // Timer 73 is shared with second clocks and media. Only minute faces may
    // reuse the last successful timer paint on this window's current surface.
    std::array<WORD,5> local{};
    if(tick)local={tick->wYear,tick->wMonth,tick->wDay,tick->wHour,tick->wMinute};
    bool sameMinute=tick&&minutePaint.root==rootRedraws&&minutePaint.dpi==dpi&&minutePaint.local==local;
    bool paintingMinute=false;
    if(filter==L"system.media")SyncMediaSliders();
    if(filter==L"system.encodeck")SyncEncoSliders();
    if(filter==L"system.clipboard-image"){SyncCardBackdrops();if(!desktopStamp.valid){Draw();return;}}
    for(auto const &tile:board->tiles){
        if(!tile.card)continue;
        auto type=Str(tile.card,L"type");bool resource=type==L"system.status"||type==L"system.storage"||type==L"system.memory-clean";
        auto custom=tile.card.TryLookup(L"custom");std::wstring kind;
        if(custom&&custom.ValueType()==JsonValueType::Object)kind=Str(custom.GetObject(),L"kind");
        bool clock=type==L"system.clock"||type==L"system.calendar"||type==L"system.week"||kind==L"clock"||kind==L"countdown";
        // A completed background belongs to one tile. Day changes still repaint all countdowns.
        if(filter.empty()?(resources?!resource:!clock):type!=filter&&tile.key!=filter)continue;
        bool minute=tick&&(kind==L"clock"?!Bool(custom.GetObject().GetNamedObject(L"content",nullptr),L"showSeconds"):type==L"system.clock");
        if(minute&&sameMinute)continue;
        auto r=RootBounds(tile.key);float scale=dpi/96;
        RECT update=RootDirtyPixels(r);
        if(update.right<=update.left||update.bottom<=update.top)continue;
        if(minute&&!paintingMinute){
            minutePaint.root=-1;cardPaintFailed=false;paintingMinute=true;
        }
        auto interop=targetSurface.as<abiComposition::ICompositionDrawingSurfaceInterop>();com_ptr<ID2D1DeviceContext> c;POINT offset{};
        auto region=ToRootRaster(update);
        check_hresult(interop->BeginDraw(&region,__uuidof(ID2D1DeviceContext),c.put_void(),&offset));bool ended=false,clipped=false;
        try{
            c->SetDpi(dpi,dpi);c->SetTransform(D2D1::Matrix3x2F::Translation((offset.x-update.left)/scale,(offset.y-update.top)/scale));
            c->PushAxisAlignedClip({update.left/scale,update.top/scale,update.right/scale,update.bottom/scale},D2D1_ANTIALIAS_MODE_ALIASED);clipped=true;
            c->Clear(D2D1::ColorF(0xf1f4fb,app.model.desktopRuntime?0.0f:1.0f));PaintTile(c.get(),tile,r,0);c->PopAxisAlignedClip();clipped=false;
            HRESULT hr=interop->EndDraw();ended=true;check_hresult(hr);++cardRedraws;++redraws;
            cardUpdatePixels+=static_cast<unsigned long long>(update.right-update.left)*(update.bottom-update.top);
        }catch(...){if(clipped)c->PopAxisAlignedClip();if(!ended)interop->EndDraw();throw;}
    }
    if(paintingMinute&&!cardPaintFailed)minutePaint={local,rootRedraws,dpi};
}
