#pragma once
inline JsonObject Nov10Weather(){
    auto data=JsonObject::Parse(LR"({"current":{"time":"2026-11-10T15:15","temperature_2m":12,"weather_code":0,"is_day":1},"daily":{"time":["2026-11-10","2026-11-11","2026-11-12","2026-11-13","2026-11-14"],"weather_code":[0,1,2,3,61],"temperature_2m_min":[-1,2,3,4,5],"temperature_2m_max":[12,14,15,16,17]}})");
    JsonObject hours;JsonArray times,temps,codes,days;
    for(int i=0;i<48;i++){wchar_t time[30];swprintf_s(time,L"2026-11-%02dT%02d:00",10+i/24,i%24);times.Append(Text(time));temps.Append(JsonValue::CreateNumberValue(4+i%12));codes.Append(JsonValue::CreateNumberValue(i%8?0:61));days.Append(JsonValue::CreateNumberValue(i%24>=7&&i%24<18?1:0));}
    hours.Insert(L"time",times);hours.Insert(L"temperature_2m",temps);hours.Insert(L"weather_code",codes);hours.Insert(L"is_day",days);data.Insert(L"hourly",hours);return data;
}
inline int CheckNov10Ui(std::wstring const &output){
    std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.synthetic=true;app.model.preferences=JsonObject{};app.model.saverKnown=true;app.model.saverActive=false;
    int checks=0,images=0;auto check=[&](bool pass,char const *name){if(!pass){std::ofstream file(std::filesystem::path(output)/L"failure.txt");file<<checks<<" "<<name;throw std::runtime_error(name);}++checks;};
    // Use the real menu layout and painter at the supported DPI values.
    for(float dpi:{96.f,144.f,192.f})for(bool dark:{false,true}){
        float signedInHeight=0;std::vector<std::wstring> signedIn;
        for(bool logged:{true,false}){NativePopup user(app);user.kind=L"@magic/user-menu";user.width=370;user.height=510;user.dpi=dpi;user.dark=dark;user.materialPreview=true;
            user.packet=JsonObject::Parse(LR"({"data":{},"payload":{},"account":{"name":"DemoUser","accountAvailable":true}})");user.packet.GetNamedObject(L"account").Insert(L"honorSignedIn",JsonValue::CreateBooleanValue(logged));user.BuildRows();user.height=user.UserMenuHeight();user.BuildRows();
            check(!user.rows.empty()&&std::abs(user.height-user.rows.back().rect.bottom-18)<.1f,"User footer has unexplained empty space");
            std::vector<std::wstring> ids;for(auto const &r:user.rows)ids.push_back(r.key);
            if(logged){signedInHeight=user.height;signedIn=ids;}else{check(std::abs(signedInHeight-user.height-36)<.1f,"Missing account must reclaim one full row");std::erase(signedIn,std::wstring(L"account"));check(ids==signedIn,"User menu order or unrelated actions changed");}
            if(dpi==192&&!dark){auto path=output+(logged?L"/user-signed-in.png":L"/user-signed-out.png");AppearancePng(app.graphics,path,user.width,user.height,dpi,[&](auto dc){user.PaintPreview70(dc);});++images;}
        }
    }
    app.model.Read(JsonObject::Parse(LR"({"revision":1,"components":true,"syntheticIcons":true,"boards":[{"id":"owned","pageId":"p1","projection":{"originX":0,"originY":0,"stepX":96,"stepY":96},"placements":[{"key":"card:weather","x":1,"y":1,"w":4,"h":2}],"tiles":[{"key":"card:weather","name":"天气","card":{"id":"weather","type":"system.weather","columns":4,"rows":2,"settings":{"city":"威海","latitude":37.50914,"longitude":122.11356}}}]}]})"));
    app.model.preferences=JsonObject{};app.model.saverKnown=true;app.model.saverActive=false;
    app.windows.push_back(std::make_unique<Window>(app,L"owned"));auto &window=*app.windows.back();window.width=800;window.height=600;auto tile=window.Find(L"card:weather");check(tile&&tile->card,"Weather model fixture");window.focusKey=tile->key;auto data=Nov10Weather();JsonObject entry;entry.Insert(L"data",data);app.model.weatherData=JsonObject{};app.model.weatherData.Insert(L"37.50914,122.11356",entry);
    auto today=NativeWeatherHours::Read(data,5);check(today.values.size()==24&&today.pages==5&&today.page==3,"Today must use city-local date and initial hour");
    check(today.values.front().time==L"2026-11-10T00:00"&&today.values.back().time==L"2026-11-10T23:00","Tomorrow leaked into today");check(!today.values[0].day&&today.values[12].day,"Night and daytime hours indistinguishable");
    auto last=NativeWeatherHours::Read(data,5,999);check(last.page==4,"Hour page escapes available data");
    auto damaged=JsonObject::Parse(data.Stringify());damaged.GetNamedObject(L"hourly").GetNamedArray(L"temperature_2m").SetAt(15,JsonValue::CreateNullValue());auto partial=NativeWeatherHours::Read(damaged,5);check(!std::isfinite(partial.values[15].temperature)&&partial.values.size()==24,"Missing temperature discards all hours or becomes zero");
    damaged.Insert(L"hourly",Text(L"malformed"));check(NativeWeatherHours::Read(damaged,5).values.empty(),"Malformed hourly block not handled");damaged.Remove(L"hourly");check(NativeWeatherHours::Read(damaged,5).values.empty(),"Legacy daily-only response not handled");
    damaged=JsonObject::Parse(data.Stringify());damaged.GetNamedObject(L"current").Insert(L"time",Text(L"2026-11-11T00:15"));check(NativeWeatherHours::Read(damaged,5).values.front().time==L"2026-11-11T00:00","City midnight does not advance date");
    for(bool hourly:{false,true}){
        Put(tile->card.GetNamedObject(L"settings"),L"forecastView",hourly?L"hourly":L"daily");window.selected.insert(tile->key);NativeDesktopMenu menu(window,{});JsonArray rows;menu.Extras(rows);int views=0,checked=0;bool remove=false,move=false;
        for(auto const &v:rows){auto row=v.GetObject();auto id=Str(row,L"id");if(id.rfind(L"weather-view:",0)==0){++views;if(Bool(row,L"checked")){++checked;check(id==(hourly?L"weather-view:hourly":L"weather-view:daily"),"Menu checkmark disagrees with painted view");}}if(id==L"card-remove")remove=true;if(id.find(L"move")!=std::wstring::npos)move=true;}
        check(views==2&&checked==1,"Weather view choices missing or not exclusive");
        check(remove,"General remove-card action was lost");
        for(auto size:{float2{184,88},float2{184,184},float2{376,184}}){float w=size.x,h=size.y;tile->card.Insert(L"columns",JsonValue::CreateNumberValue(w>300?4:2));tile->card.Insert(L"rows",JsonValue::CreateNumberValue(h<100?1:2));
            auto name=std::wstring(hourly?L"today-":L"daily-")+std::to_wstring(static_cast<int>(w))+L"x"+std::to_wstring(static_cast<int>(h));
            AppearancePng(app.graphics,output+L"/"+name+L".png",w,h,192,[&](auto dc){NativePaint p(dc,app.graphics,false);NativeContour::RoundedLayer edge(app.graphics,dc,{0,0,w,h},12);PaintNativeWeather(window,p,*tile,w,h);});++images;
            auto prev=NativeWeatherHours::Previous(w,h),next=NativeWeatherHours::Next(w,h);check(prev.right<next.left&&prev.left>=0&&next.right<=w&&next.bottom<=h,"Hour buttons overlap or escape existing card size");
            check(NativeWeatherHours::Hit((prev.left+prev.right)/2,(prev.top+prev.bottom)/2,w,h)==-1&&NativeWeatherHours::Hit((next.left+next.right)/2,(next.top+next.bottom)/2,w,h)==1,"Hour navigation hit boxes disagree with visuals");
        }
    }
    // Exercise the desktop's real mouse-up route at mixed DPI; paging never
    // sends a backend request and cannot change the card's grid dimensions.
    Put(tile->card.GetNamedObject(L"settings"),L"forecastView",L"hourly");Put(tile->card,L"columns",4.);Put(tile->card,L"rows",2.);
    for(float dpi:{96.f,144.f,192.f}){
        window.dpi=dpi;window.weatherHourPages.clear();auto rect=window.CardBounds(tile->key);float zoom=(rect.right-rect.left)/376;
        auto next=NativeWeatherHours::Next(376,184);float x=rect.left+(next.left+next.right)/2*zoom,y=rect.top+(next.top+next.bottom)/2*zoom;
        window.pressed=true;window.pressedKey=tile->key;auto before=app.nextId;window.Message(WM_LBUTTONUP,0,MAKELPARAM(static_cast<int>(x*dpi/96),static_cast<int>(y*dpi/96)));
        check(window.weatherHourPages.contains(tile->key)&&window.weatherHourPages.at(tile->key).second==21&&NativeWeatherHourPage(window,*tile,data,376,184).page==3,"Scaled weather arrow click failed");
        check(app.nextId==before&&Num(tile->card,L"columns")==4&&Num(tile->card,L"rows")==2,"Hour paging triggered network request or resized card");
    }
    // Actual compositor surfaces and close-state policy, with owned pixels only.
    using namespace NativeWindowClose;Controller close(app,false);check(close.receiver!=nullptr,"Close coordinator window");
    auto makeJob=[&](){auto job=std::make_shared<Controller::Job>();job->generation=++close.generation;job->frame.source=CreateWindowExW(0,L"STATIC",L"Owned close source",WS_POPUP,40,60,240,160,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);job->frame.pid=GetCurrentProcessId();job->frame.rect={40,60,280,220};job->frame.button={240,60,280,90};job->frame.down={260,75};job->frame.width=240;job->frame.height=160;job->frame.radius=8;job->frame.pixels.resize(240*160*4);for(size_t i=0;i<job->frame.pixels.size();i+=4){job->frame.pixels[i]=220;job->frame.pixels[i+1]=160;job->frame.pixels[i+2]=80;job->frame.pixels[i+3]=255;}
        job->valid=true;job->ready=true;job->pressed=true;job->down=job->frame.down;job->downTime=GetTickCount();close.pending=job;return job;};
    auto discard=[&](std::shared_ptr<Controller::Job> job){close.Reset();if(IsWindow(job->frame.source))DestroyWindow(job->frame.source);};
    // Synthetic state tests model an already-issued per-window transition lease.
    // The separate-process fixture validates the real DWM call and release gate.
    auto release=[&](std::shared_ptr<Controller::Job> const &job,POINT p,DWORD time){job->suppressed=true;close.Up({p,time,false,job});};
    auto job=makeJob();release(job,{260,75},job->downTime+10);check(close.played==0,"Button release alone must not animate a canceled close");discard(job);
    job=makeJob();close.Event(EVENT_OBJECT_HIDE,job->frame.source,OBJID_WINDOW,CHILDID_SELF,job->downTime);close.TryStart();check(close.played==0,"Programmatic hide without click release animated");discard(job);
    job=makeJob();release(job,{250,120},job->downTime+10);close.Event(EVENT_OBJECT_HIDE,job->frame.source,OBJID_WINDOW,CHILDID_SELF,job->downTime+11);close.TryStart();check(close.played==0,"Release outside X animated");discard(job);
    job=makeJob();release(job,{260,75},job->downTime);close.Event(EVENT_SYSTEM_MINIMIZESTART,job->frame.source,0,0,job->downTime);check(!close.pending&&close.played==0,"Minimize inherited close animation");discard(job);
    job=makeJob();release(job,{260,75},job->downTime);close.Event(EVENT_OBJECT_HIDE,job->frame.source,OBJID_WINDOW,CHILDID_SELF,job->downTime+ConfirmMs+1);close.TryStart();check(close.played==0,"Late close after cancellation reused stale image");discard(job);
    job=makeJob();app.model.saverActive=true;release(job,{260,75},job->downTime);close.Event(EVENT_OBJECT_HIDE,job->frame.source,OBJID_WINDOW,CHILDID_SELF,job->downTime);close.TryStart();check(close.played==0&&!close.effect.surface,"Energy saver still allocates animation");app.model.saverActive=false;discard(job);
    job=makeJob();close.Up({{260,75},job->downTime,false});close.Event(EVENT_OBJECT_HIDE,job->frame.source,OBJID_WINDOW,CHILDID_SELF,job->downTime);check(!close.pending&&close.played==0,"Unsuppressed close must not replay over the system transition");discard(job);
    job=makeJob();release(job,{260,75},job->downTime);close.Event(EVENT_OBJECT_HIDE,job->frame.source,OBJID_WINDOW,CHILDID_SELF,job->downTime);close.TryStart();
    if(close.Allowed()){check(close.played==1&&close.effect.bytes==240*160*4&&close.effect.surface,"Confirmed close did not create bounded compositor surface");check(GetWindowLongPtrW(close.effect.hwnd,GWL_EXSTYLE)&WS_EX_NOACTIVATE,"Overlay can steal focus");check(GetWindowLongPtrW(close.effect.hwnd,GWL_EXSTYLE)&WS_EX_TRANSPARENT,"Overlay can intercept input");}
    discard(job);check(!close.pending&&!close.effect.surface&&!close.effect.hwnd&&!close.effect.bytes,"Closing effect resources not released");
    check(Height(0)==1&&Height(1)<.003&&Content(0)==1&&Content(.53f)==0&&Opacity(1)==0,"Approved close curve endpoints");check(Height(.25f)>Height(.5f)&&Line(.78f)>0&&Line(.5f)==0,"Collapse direction or center-line timing incorrect");
    JsonObject report;report.Insert(L"allPass",JsonValue::CreateBooleanValue(true));Put(report,L"checks",checks);Put(report,L"images",images);Put(report,L"closeDurationMs",DurationMs);Put(report,L"scope",std::wstring(L"Native menu/card painters and hit regions, city-local hourly data, owned close-policy events and compositor surface lifecycle. No real app closed, no formal desktop loaded."));std::ofstream file(std::filesystem::path(output)/L"report.json");file<<to_string(report.Stringify());return 0;
}
