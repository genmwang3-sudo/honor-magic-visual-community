#pragma once
// The new 4x3 view uses the existing five-day forecast, not a second provider.
// Missing air-quality observations remain unavailable; demo AQI is never used.
template<size_t N> inline void NativeWeatherCurve(NativePaint &p,std::array<float2,N> const &points,float w,bool gradient){
    auto ink=D2D1::ColorF(0xffffff);
        com_ptr<ID2D1Factory> factory;p.c->GetFactory(factory.put());com_ptr<ID2D1PathGeometry> path;check_hresult(factory->CreatePathGeometry(path.put()));com_ptr<ID2D1GeometrySink> sink;check_hresult(path->Open(sink.put()));
        bool started=false;float2 previous{};for(auto at:points){if(!std::isfinite(at.y)){if(started){sink->EndFigure(D2D1_FIGURE_END_OPEN);started=false;}continue;}if(!started){sink->BeginFigure({at.x,at.y},D2D1_FIGURE_BEGIN_HOLLOW);started=true;}else{float middle=(previous.x+at.x)/2;sink->AddBezier({{middle,previous.y},{middle,at.y},{at.x,at.y}});}previous=at;}
        if(started)sink->EndFigure(D2D1_FIGURE_END_OPEN);check_hresult(sink->Close());
        D2D1_GRADIENT_STOP stops[]={{0,D2D1::ColorF(0x5fd3a0)},{1,D2D1::ColorF(gradient?0x6fc7ef:0x5fd3a0)}};com_ptr<ID2D1GradientStopCollection> colors;check_hresult(p.c->CreateGradientStopCollection(stops,2,colors.put()));com_ptr<ID2D1LinearGradientBrush> stroke;check_hresult(p.c->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({16,0},{w-16,0}),colors.get(),stroke.put()));
        D2D1_MATRIX_3X2_F transform;p.c->GetTransform(&transform);p.c->SetTransform(D2D1::Matrix3x2F::Translation(0,1)*transform);p.c->DrawGeometry(path.get(),p.Color(D2D1::ColorF(0,.16f)),5);p.c->SetTransform(transform);p.c->DrawGeometry(path.get(),stroke.get(),3);
        for(auto at:points)if(std::isfinite(at.y)){p.c->FillEllipse({{at.x,at.y},4.1f,4.1f},p.Color(ink));p.c->DrawEllipse({{at.x,at.y},4.1f,4.1f},p.Color(D2D1::ColorF(0,.30f)),1.3f);}
    }
inline void PaintNativeWeatherDaily(NativePaint &p,JsonObject const &daily,float w,float h,JsonObject const &air){
    auto dates=daily.GetNamedArray(L"time",JsonArray{}),codes=daily.GetNamedArray(L"weather_code",JsonArray{}),high=daily.GetNamedArray(L"temperature_2m_max",JsonArray{}),low=daily.GetNamedArray(L"temperature_2m_min",JsonArray{});
    auto number=[](JsonArray const &values,int i){return i<static_cast<int>(values.Size())&&values.GetAt(i).ValueType()==JsonValueType::Number?values.GetAt(i).GetNumber():NAN;};
    auto ink=p.theme.Ink();auto sub=D2D1::ColorF(p.theme.cardInk,.8f);float cell=(w-32)/5;
    auto header=NativeCardHeader(p,L"多日预报",w,12,26,15,700,16,16);
    p.Text(L"多日预报",header.title,15,ink,700);
    p.Text(Bool(air,L"stale")?L"US AQI · 缓存":L"US AQI",header.detail,8.5f,D2D1::ColorF(p.theme.cardInk,.62f),400,DWRITE_TEXT_ALIGNMENT_TRAILING);
    std::array<float2,5> upper{},lower{};double minimum=INFINITY,maximum=-INFINITY;
    for(int i=0;i<5;i++)for(auto const &values:{high,low}){double value=number(values,i);if(std::isfinite(value)){minimum=std::min(minimum,value);maximum=std::max(maximum,value);}}
    if(!std::isfinite(minimum)||!std::isfinite(maximum)){minimum=0;maximum=1;}minimum-=4;double range=std::max(8.,maximum+4-minimum);
    for(int i=0;i<5;i++){float x=16+static_cast<float>(i)*cell,cx=x+cell/2;auto date=i<static_cast<int>(dates.Size())?std::wstring(dates.GetAt(i).GetString()):L"";
        p.Text(NativeWeatherDay(date,static_cast<unsigned>(i)),{x,38,x+cell,53},11,sub,400,DWRITE_TEXT_ALIGNMENT_CENTER);
        p.Text(date.size()==10?std::to_wstring(_wtoi(date.substr(5,2).c_str()))+L"/"+std::to_wstring(_wtoi(date.substr(8,2).c_str())):L"—",{x,53,x+cell,68},9.5f,D2D1::ColorF(p.theme.cardInk,.62f),400,DWRITE_TEXT_ALIGNMENT_CENTER);
        double rawCode=number(codes,i);if(std::isfinite(rawCode)){int code=static_cast<int>(rawCode);WeatherIcon(p,cx-14,70,28,code);p.Text(WeatherLabel(code),{x,100,x+cell,114},10.5f,sub,400,DWRITE_TEXT_ALIGNMENT_CENTER);}
        double hi=number(high,i),lo=number(low,i);p.Text(std::isfinite(hi)?CardNumber(hi)+L"°":L"—",{x,114,x+cell,133},15,ink,600,DWRITE_TEXT_ALIGNMENT_CENTER);
        p.Text(std::isfinite(lo)?CardNumber(lo)+L"°":L"—",{x,h-51,x+cell,h-32},15,ink,600,DWRITE_TEXT_ALIGNMENT_CENTER);
        float top=141,bottom=h-59,span=bottom-top;upper[i]={cx,bottom-static_cast<float>((hi-minimum)/range)*span};lower[i]={cx,bottom-static_cast<float>((lo-minimum)/range)*span};
        JsonObject quality=nullptr;if(air)for(auto const &v:air.GetNamedArray(L"days",JsonArray{}))if(v.ValueType()==JsonValueType::Object&&Str(v.GetObject(),L"date")==date){quality=v.GetObject();break;}
        if(quality){auto box=D2D1::RectF(x+11,h-30,x+cell-11,h-12);p.Fill(box,D2D1::ColorF(p.theme.cardInk,.09f),9);NativeCornerGeometry::StrokeRounded(p.c,D2D1::RoundedRect(box,9,9),p.Color(D2D1::ColorF(p.theme.cardInk,.22f)),1);p.Text(Str(quality,L"label"),box,9.5f,sub,500,DWRITE_TEXT_ALIGNMENT_CENTER);}
        else p.Text(L"—",{x,h-32,x+cell,h-10},10,D2D1::ColorF(p.theme.cardInk,.62f),400,DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    NativeWeatherCurve(p,upper,w,false);NativeWeatherCurve(p,lower,w,true);
}

inline void PaintNativeWeatherLargeHours(Window &window,NativePaint &p,Tile const &tile,JsonObject const &data,float w,float h){
    auto hours=NativeWeatherHourPage(window,tile,data,w,h);auto ink=p.theme.Ink();auto sub=D2D1::ColorF(p.theme.cardInk,.8f);float cell=(w-24)/6;
    p.Text(L"小时预报",{14,5,w-150,29},14,ink,700);
    p.Text(L"温度 / 降水概率",{w-150,5,w-14,29},10,sub,400,DWRITE_TEXT_ALIGNMENT_TRAILING);
    if(hours.values.empty()){p.Text(L"暂无小时天气",{16,60,w-16,h-30},12,sub,400,DWRITE_TEXT_ALIGNMENT_CENTER);return;}
    std::array<float2,12> temperatures{},rain{};
    double minimum=INFINITY,maximum=-INFINITY;
    auto first=hours.First();
    for(unsigned i=first;i<std::min(unsigned(hours.values.size()),first+hours.count);++i){
        double v=hours.values[i].temperature;
        if(std::isfinite(v)){minimum=std::min(minimum,v);maximum=std::max(maximum,v);}
    }
    if(!std::isfinite(minimum)){minimum=0;maximum=1;}
    auto range=std::max(1.,maximum-minimum);
    float step=(h-106)/2;
    for(unsigned slot=0;slot<temperatures.size();slot++){
        float x=12+(slot%6)*cell,y=30+(slot/6)*step,cx=18+slot*(w-36)/11;
        temperatures[slot]={cx,NAN};rain[slot]={cx,NAN};
        if(first+slot>=hours.values.size())continue;
        auto const &hour=hours.values[first+slot];
        NativeCardSummary(p,hour.time.substr(11,5),{x,y,x+cell,y+step*.24f},sub,11);
        if(std::isfinite(hour.code))WeatherIcon(p,x+cell/2-10,y+step*.38f-10,20,static_cast<int>(hour.code),hour.day);
        NativeCardSummary(p,std::isfinite(hour.temperature)?CardNumber(hour.temperature)+L"°":L"—",{x,y+step*.52f,x+cell,y+step*.76f},ink,13);
        NativeCardSummary(p,std::isfinite(hour.precipitation)?CardNumber(hour.precipitation)+L"%":L"—",{x,y+step*.76f,x+cell,y+step},sub,10);
        temperatures[slot].y=h-35-static_cast<float>((hour.temperature-minimum)/range)*30;
        rain[slot].y=h-35-static_cast<float>(hour.precipitation/100)*30;
    }
    NativeWeatherCurve(p,temperatures,w,false);NativeWeatherCurve(p,rain,w,true);p.Text(L"今日 · "+std::to_wstring(hours.page+1)+L"/"+std::to_wstring(hours.pages),{16,h-27,w-60,h-6},9.5f,sub);
    if(hours.pages>1)for(bool next:{false,true}){auto box=next?NativeWeatherHours::Next(w,h):NativeWeatherHours::Previous(w,h);p.Icon(next?L"right":L"left",{box.left+4,box.top+4,box.right-4,box.bottom-4},(next?hours.page+1<hours.pages:hours.page>0)?ink:sub);}
}
