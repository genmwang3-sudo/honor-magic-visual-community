#pragma once
inline int CheckNov04Features(std::wstring const &output){
    std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.synthetic=true;app.model.preferences=JsonObject{};
    int count=0;auto expect=[&](bool pass,char const *name){if(!pass)throw std::runtime_error(name);++count;};
    expect(NativeClockApplySeconds(L"ddd D MMM, hh:mm A",true)==L"ddd D MMM, hh:mm:ss A","seconds inserted next to minutes");
    expect(NativeClockApplySeconds(L"HH:mm:ss",false)==L"HH:mm","seconds removed without trailing colon");
    expect(NativeClockApplySeconds(L"[seconds ss] HH:mm",true)==L"[seconds ss] HH:mm:ss","literal not treated as second tokens");
    expect(NativeClockApplySeconds(L"HH:mm:ss",true)==L"HH:mm:ss","seconds not duplicated");
    expect(NativeWeatherSky(95,false)==std::pair<UINT32,UINT32>{0x17223a,0x354764},"night precedes rain and storm");
    expect(NativeWeatherSky(71,true)!=NativeWeatherSky(61,true),"snow and rain are distinct");
    expect(NativeWeatherSky(45,true)!=NativeWeatherSky(3,true),"fog and cloudy are distinct");
    expect(NativeWeatherDay(L"invalid",4).empty(),"invalid forecast day not fabricated");
    expect(NativeWeatherDay(L"2026-11-06",2)==L"周五","weekday from actual forecast date");
    int images=0;
    for(bool dark:{false,true})for(float dpi:{96.f,192.f}){
        Preview70Theme::systemDark=dark;Window window(app,L"owned-nov04");window.materialPreview=true;
        for(bool compact:{false,true})for(int weight:{300,900})for(int font:{56,72,82,92,108}){
            if(compact&&font!=56)continue;Tile card;card.key=L"card:clock";card.card=JsonObject{};
            Put(card.card,L"type",std::wstring(L"system.clock"));Put(card.card,L"columns",compact?2.:4.);Put(card.card,L"rows",compact?1.:2.);
            JsonObject settings;Put(settings,L"fontSize",static_cast<double>(font));Put(settings,L"fontWeight",static_cast<double>(weight));card.card.Insert(L"settings",settings);
            float w=compact?184.f:376.f,h=compact?88.f:184.f;
            auto path=output+L"/clock-"+std::to_wstring(images++)+L".png";AppearancePng(app.graphics,path,w,h,dpi,[&](auto c){window.PaintCard(c,card,{0,0,w,h});});
        }
        for(int code:{0,2,3,45,61,71,95})for(bool day:{true,false}){
            if(!day&&code!=0)continue;
            JsonObject current,daily,data,entry;Put(current,L"weather_code",static_cast<double>(code));Put(current,L"is_day",day?1.:0.);Put(current,L"temperature_2m",15.);
            daily.Insert(L"time",JsonArray::Parse(L"[\"2026-11-04\",\"2026-11-05\",\"2026-11-06\",\"2026-11-07\",\"2026-11-08\"]"));
            daily.Insert(L"weather_code",JsonArray::Parse(L"[0,2,3,61,71]"));daily.Insert(L"temperature_2m_max",JsonArray::Parse(L"[18,19,17,16,15]"));daily.Insert(L"temperature_2m_min",JsonArray::Parse(L"[7,8,6,5,4]"));
            data.Insert(L"current",current);data.Insert(L"daily",daily);entry.Insert(L"data",data);app.model.weatherData=JsonObject{};app.model.weatherData.Insert(L"37.50000,122.00000",entry);
            for(auto size:{std::pair{2,1},std::pair{2,2},std::pair{4,2}}){
                Tile card;card.key=L"card:weather";card.card=JsonObject{};Put(card.card,L"type",std::wstring(L"system.weather"));Put(card.card,L"columns",static_cast<double>(size.first));Put(card.card,L"rows",static_cast<double>(size.second));
                JsonObject settings;Put(settings,L"city",std::wstring(L"威海"));Put(settings,L"latitude",37.5);Put(settings,L"longitude",122.);card.card.Insert(L"settings",settings);
                float w=size.first*96.f-8,h=size.second*96.f-8;
                auto path=output+L"/weather-"+std::to_wstring(images++)+L".png";AppearancePng(app.graphics,path,w,h,dpi,[&](auto c){window.PaintCard(c,card,{0,0,w,h});});
            }
        }
    }
    JsonObject report;Put(report,L"checks",static_cast<double>(count));Put(report,L"images",static_cast<double>(images));report.Insert(L"allPass",JsonValue::CreateBooleanValue(true));Put(report,L"scope",std::wstring(L"Owned offscreen fixtures; no live desktop, settings change, input, audio or device acceptance."));
    std::ofstream file(std::filesystem::path(output)/L"report.json");file<<to_string(report.Stringify());return 0;
}
