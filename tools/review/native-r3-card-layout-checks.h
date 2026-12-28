#pragma once
// The independent reference repaints only the requested text lane, on the
// actual sky/card surface. It does not call the new production layout helpers.
namespace NativeR3CardLayoutChecks {
struct Receipt{int checks=0,failures=0,scenes=0,images=0;};
inline Receipt Run(App &app,Window &window,std::wstring const &output){
    using namespace NativeHandoffTitleChecks;
    std::filesystem::create_directories(output);Receipt receipt;JsonArray cases,assertions;
    auto savedBoard=app.model.boards.front();auto savedWeather=app.model.weatherData;float savedDpi=window.dpi;bool savedDark=Preview70Theme::systemDark;
    struct Restore{App &app;Window &window;Board board;JsonObject weather;float dpi;bool dark;~Restore(){app.model.boards.front()=std::move(board);app.model.weatherData=weather;window.dpi=dpi;Preview70Theme::systemDark=dark;}}restore{app,window,savedBoard,savedWeather,savedDpi,savedDark};
    std::wstring scene;auto expect=[&](bool pass,wchar_t const *name){++receipt.checks;receipt.failures+=!pass;JsonObject row;Put(row,L"scene",scene);Put(row,L"name",std::wstring(name));row.Insert(L"pass",JsonValue::CreateBooleanValue(pass));assertions.Append(row);};
    // D2D can quantize a repainted gradient background by one channel LSB.
    // Count that separately; text-lane equality still rejects every >1 change.
    auto difference=[&](Pixels const &a,Pixels const &b,D2D1_RECT_F bounds,float dpi){int different=0,ink=0,roundoff=0;float u=dpi/96;int left=std::max(1,int(std::ceil(bounds.left*u))),right=std::min(int(a.width),int(std::floor(bounds.right*u))),top=std::max(0,int(std::ceil(bounds.top*u))),bottom=std::min(int(a.height),int(std::floor(bounds.bottom*u)));for(int y=top;y<bottom;++y)for(int x=left;x<right;++x){size_t at=(size_t(y)*a.width+x)*4;int delta=0;bool edge=false;for(int c=0;c<4;++c)delta=std::max(delta,std::abs(int(a.bytes[at+c])-int(b.bytes[at+c])));for(int c=0;c<3;++c)edge|=std::abs(int(b.bytes[at+c])-int(b.bytes[at-4+c]))>20;different+=delta>1;roundoff+=delta==1;ink+=edge;}return std::tuple{different,ink,roundoff};};
    auto complete=[&](NativePaint &p,std::wstring const &text,D2D1_RECT_F bounds,float font,int weight=400){auto line=p.CardTextLayout(text,bounds,font,weight);if(!line)return false;DWRITE_LINE_METRICS metric{};UINT n=0;HRESULT hr=line->GetLineMetrics(&metric,1,&n);return SUCCEEDED(hr)&&n==1&&!metric.isTrimmed;};
    for(bool dark:{false,true})for(float dpi:{96.f,144.f,192.f,288.f})for(float step:{32.f,48.f,96.f,165.5f})for(auto purpose:{NativeCardRenderPurpose::Desktop,NativeCardRenderPurpose::Detached,NativeCardRenderPurpose::Preview}){
        if(purpose==NativeCardRenderPurpose::Preview&&(step!=96||dpi!=96&&dpi!=192))continue;
        Preview70Theme::systemDark=dark;window.dpi=dpi;auto &board=app.model.boards.front();board.stepX=board.stepY=step;board.originX=board.originY=0;
        for(auto kind:{L"hourly",L"service"}){
            bool weather=std::wstring_view(kind)==L"hourly";Tile tile;tile.key=L"card:r3-layout";tile.name=weather?L"天气":L"荣耀服务中心";
            tile.card=JsonObject::Parse(weather?LR"({"id":"r3-layout","type":"system.weather","columns":2,"rows":1,"settings":{"city":"威海","latitude":37.50914,"longitude":122.11356,"forecastView":"hourly"}})":LR"({"id":"r3-layout","type":"system.honor-service","columns":2,"rows":2,"settings":{}})");
            board.tiles={tile};board.positions={{tile.key,{0,0,2,weather?1:2}}};auto rect=window.CardBounds(tile.key);auto size=NativeCardGeometry::RenderContent(tile,rect);float w=size.x,h=size.y,scale=(rect.right-rect.left)/w;
            auto data=Nov10Weather();JsonObject entry;entry.Insert(L"data",data);app.model.weatherData=JsonObject{};app.model.weatherData.Insert(L"37.50914,122.11356",entry);
            scene=std::wstring(kind)+(dark?L"-dark-":L"-light-")+std::to_wstring(int(dpi))+L"-step"+std::to_wstring(int(step))+L"-purpose"+std::to_wstring(int(purpose));
            bool textFits=true;D2D1_RECT_F crop{};
            auto draw=[&](ID2D1DeviceContext *dc,bool reference){
                window.PaintCard(dc,tile,rect,purpose);if(!reference)return;
                D2D1_MATRIX_3X2_F old;dc->GetTransform(&old);dc->SetTransform(D2D1::Matrix3x2F::Scale(scale,scale)*D2D1::Matrix3x2F::Translation(rect.left,rect.top)*old);
                NativePaint p(dc,app.graphics,dark);p.theme.card=true;p.theme.cardInk=NativeCardSurface::Ink(weather?L"system.weather":L"system.honor-service",dark);p.textFloor=purpose==NativeCardRenderPurpose::Preview?0.f:std::max(8.5f,12*window.RootUnit());
                float radius=NativeCardGeometry::Radius(rect.right-rect.left,2)/scale;NativeContour::RoundedLayer rounded(app.graphics,dc,{0,0,w,h},radius);
                if(weather){
                    crop={14,32,w-57,h-3};dc->PushAxisAlignedClip(crop,D2D1_ANTIALIAS_MODE_ALIASED);
                    auto colors=NativeWeatherSky(0,true);D2D1_GRADIENT_STOP stops[]{{0,D2D1::ColorF(colors.first)},{1,D2D1::ColorF(colors.second)}};com_ptr<ID2D1GradientStopCollection> collection;check_hresult(dc->CreateGradientStopCollection(stops,2,D2D1_GAMMA_2_2,D2D1_EXTEND_MODE_CLAMP,collection.put()));com_ptr<ID2D1LinearGradientBrush> brush;check_hresult(dc->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({0,0},{w,h}),collection.get(),brush.put()));dc->FillRectangle({0,0,w,h},brush.get());
                    p.theme.cardInk=0xffffff;auto ink=D2D1::ColorF(0xffffff),muted=D2D1::ColorF(0xffffff,.75f);auto hours=NativeWeatherHourPage(window,tile,data,w,h);float cell=(w-28)/hours.count;
                    for(unsigned slot=0;slot<hours.count;++slot){unsigned i=hours.page*hours.count+slot;if(i>=hours.values.size())break;auto const &hour=hours.values[i];float x=14+cell*slot;auto text=hour.time.substr(11,5)+L" "+CardNumber(hour.temperature)+L"°";D2D1_RECT_F box{x,32,x+cell,h-25};p.CardValue(text,box,10.5f,ink,400,DWRITE_TEXT_ALIGNMENT_CENTER,0);auto layout=p.CardTextLayout(text,box,10.5f,400,DWRITE_TEXT_ALIGNMENT_CENTER,0,false,1,false,true);DWRITE_LINE_METRICS line{};UINT n=0;layout->GetLineMetrics(&line,1,&n);textFits&=n==1&&!line.isTrimmed;}
                    auto footer=L"今日 · "+std::to_wstring(hours.page+1)+L"/"+std::to_wstring(hours.pages);D2D1_RECT_F caption{14,h-22,w-76,h-3};p.Text(footer,caption,9.5f,muted);textFits&=complete(p,footer,caption,9.5f);
                    dc->PopAxisAlignedClip();
                }else{
                    crop={14,14,w-61,34};dc->PushAxisAlignedClip(crop,D2D1_ANTIALIAS_MODE_ALIASED);NativeCardSurface::Fill(p,{0,0,w,h});p.Text(L"荣耀服务中心",crop,12,p.theme.MaterialMuted());textFits=complete(p,L"荣耀服务中心",crop,12);dc->PopAxisAlignedClip();
                }
                rounded.Close();dc->SetTransform(old);
            };
            auto actual=Raster(app.graphics,rect.right+8,rect.bottom+8,dpi,[&](auto dc){draw(dc,false);});auto reference=Raster(app.graphics,rect.right+8,rect.bottom+8,dpi,[&](auto dc){draw(dc,true);});
            D2D1_RECT_F world{rect.left+crop.left*scale+.5f,rect.top+crop.top*scale+.5f,rect.left+crop.right*scale-.5f,rect.top+crop.bottom*scale-.5f};auto [different,ink,roundoff]=difference(actual,reference,world,dpi);
            expect(textFits,L"fixed heading / forecast digits fit without ellipsis");expect(ink>0,L"reference has real nonempty text pixels");expect(different==0,weather?L"compact forecast and footer match the separate-lane reference":L"complete service title matches the full-title reference");
            if(weather){for(bool next:{false,true}){auto button=next?NativeWeatherHours::Next(w,h):NativeWeatherHours::Previous(w,h);expect(NativeWeatherHours::Hit((button.left+button.right)/2,(button.top+button.bottom)/2,w,h)==(next?1:-1),L"hour paging hit test matches the painted action");}expect(32<h-25&&h-25<h-22,L"short forecast lane has positive height and a separate footer");}
            else {for(bool next:{false,true}){float x=w-(next?19.f:45.f);expect(NativeServiceHit(window,tile,x,24,w)==(next?-3:-2),L"service paging hit test matches compact action");}}
            ++receipt.scenes;JsonObject row;Put(row,L"scene",scene);Put(row,L"width",w);Put(row,L"height",h);Put(row,L"differentPixels",different);Put(row,L"oneLsbBackgroundPixels",roundoff);Put(row,L"textPixels",ink);cases.Append(row);
            if(dpi==192&&step==96&&purpose==NativeCardRenderPurpose::Desktop){Png(app.graphics,actual,std::filesystem::path(output)/(scene+L".png"));Png(app.graphics,reference,std::filesystem::path(output)/(scene+L"-reference.png"));receipt.images+=2;}
        }
    }
    JsonObject report;report.Insert(L"allPass",JsonValue::CreateBooleanValue(receipt.failures==0));Put(report,L"checks",receipt.checks);Put(report,L"failures",receipt.failures);Put(report,L"scenes",receipt.scenes);Put(report,L"images",receipt.images);report.Insert(L"cases",cases);report.Insert(L"assertions",assertions);Put(report,L"scope",std::wstring(L"Production PaintCard, actual grid allocation, independent text-lane pixel reference, 96/144/192/288 DPI, Desktop/Detached/Preview. No real desktop or network."));std::ofstream(std::filesystem::path(output)/L"card-layout.json")<<to_string(report.Stringify());return receipt;
}
}
