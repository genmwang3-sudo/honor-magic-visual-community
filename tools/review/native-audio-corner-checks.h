#pragma once
// Review-only: actual painters, material synchronization and input contours.
// No media provider, persisted preference or system input is used.
inline int CheckAudioContinuousCorners(App &app,std::wstring const &output){
    std::filesystem::create_directories(output);int checks=0,images=0,glassMasks=0,saverFallbacks=0,profileDifferences=0;
    auto expect=[&](bool ok,char const *why){++checks;if(!ok)throw std::runtime_error(why);};
    auto oldPreferences=app.model.preferences;bool oldSynthetic=app.model.synthetic,oldKnown=app.model.saverKnown,oldSaver=app.model.saverActive;
    struct Restore{App &app;JsonObject preferences;bool synthetic,known,saver;~Restore(){app.model.preferences=preferences;app.model.synthetic=synthetic;app.model.saverKnown=known;app.model.saverActive=saver;app.RefreshRenderPolicy();}}restore{app,oldPreferences,oldSynthetic,oldKnown,oldSaver};
    app.model.synthetic=true;app.model.saverKnown=true;
    struct Pixels{UINT w=0,h=0;std::vector<BYTE> data;};
    auto read=[&](std::wstring const &path){
        Pixels p;com_ptr<IWICBitmapDecoder> decoder;check_hresult(app.graphics.wic->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnLoad,decoder.put()));com_ptr<IWICBitmapFrameDecode> frame;check_hresult(decoder->GetFrame(0,frame.put()));check_hresult(frame->GetSize(&p.w,&p.h));com_ptr<IWICFormatConverter> format;check_hresult(app.graphics.wic->CreateFormatConverter(format.put()));check_hresult(format->Initialize(frame.get(),GUID_WICPixelFormat32bppRGBA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom));p.data.resize(size_t(p.w)*p.h*4);check_hresult(format->CopyPixels(nullptr,p.w*4,UINT(p.data.size()),p.data.data()));return p;
    };
    auto d2d=[&](NativeCornerGeometry::Shape const &shape){
        com_ptr<ID2D1Geometry> geometry;
        if(shape.path){auto source=shape.path.Path().as<Windows::Graphics::IGeometrySource2D>().as<ABI::Windows::Graphics::IGeometrySource2DInterop>();check_hresult(source->GetGeometry(geometry.put()));}
        return geometry;
    };
    JsonArray matrix;std::map<std::wstring,Pixels> circular;
    for(bool osd:{true,false})for(float dpi:{96.f,192.f,288.f})for(bool dark:{false,true})for(bool saver:{false,true})for(double smooth:{0.,.6,1.}){
        app.model.saverActive=saver;app.model.preferences=JsonObject{};Put(app.model.preferences,L"cornerSmoothing",smooth);app.model.preferences.Insert(L"windowAnimations",JsonValue::CreateBooleanValue(true));app.RefreshRenderPolicy();
        NativePopup panel(app);panel.kind=osd?L"@magic/flyouts":L"@magic/media-popup";panel.generic=true;panel.width=osd?380.f:360.f;panel.height=400;panel.dpi=dpi;panel.dark=dark;panel.materialPreview=true;
        JsonObject data=JsonObject::Parse(osd?LR"({"title":"音量 55%","levelKind":"volume","levelLabel":"音量","value":0.55,"text":"","rows":[]})":LR"({"title":"声音","rows":[{"id":"volume:owned","label":"音量","control":"range","value":0.55,"enabled":true},{"id":"mute:owned","label":"静音","control":"button","enabled":true},{"id":"default:one","label":"自有输出设备","control":"button","enabled":true,"active":true},{"id":"default:two","label":"另一个输出设备","control":"button","enabled":true},{"id":"volume:microphone","label":"麦克风","control":"range","value":0.4,"enabled":true},{"id":"audio-preferences","label":"声音偏好设置","control":"button","enabled":true}]})");
        panel.packet=JsonObject{};panel.packet.Insert(L"data",data);panel.BuildRows();if(!osd){panel.height=panel.FunctionalHeight({0,0,7680,4320},dpi/96);panel.BuildRows();}
        auto bounds=panel.MaterialBounds();float r=panel.MaterialRadius(),unit=dpi/96,w=bounds.right-bounds.left,h=bounds.bottom-bounds.top;
        expect(r==(osd?28.f:14.f),"Audio audit must retain each existing surface radius");expect(NativeCornerPolicy::RequestedSmoothing()==smooth,"Audio lost the runtime preference");
        expect(panel.MaterialTier()==NativeMaterial::Menu,"Both audio toolbar surfaces should retain their menu material tier");
        auto metric=NativeContinuousCorners::Measure(w,h,r,NativeCornerPolicy::Smoothing());
        expect(!panel.PanelContains(bounds.left+.1f,bounds.top+.1f)&&panel.PanelContains(bounds.left+w/2,bounds.top+h/2),"Audio input does not follow the outer contour");
        auto host=CreateWindowExW(panel.HostStyle()|WS_EX_NOACTIVATE,L"STATIC",L"Owned audio corner audit",WS_POPUP,0,0,int(std::ceil(panel.width*unit)),int(std::ceil(panel.height*unit)),nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        expect(host!=nullptr,"Could not create isolated audio HWND");panel.hwnd=host;panel.CreateVisualTree(nullptr);panel.popupRoot.Size({panel.width*unit,panel.height*unit});ShowWindow(host,SW_SHOWNOACTIVATE);panel.visible=true;
        panel.SyncPaintMaterial(size_t(std::ceil(panel.width*unit))*size_t(std::ceil(panel.height*unit))*4);
        auto materialState=NativeGlassStates().find(host);std::wstring reason=materialState==NativeGlassStates().end()?L"no-state":materialState->second.reason;
        if(saver){expect(!panel.materialVisual&&!panel.glassSheet.root,"Power-saving audio retained a live glass layer");++saverFallbacks;}
        if(panel.materialVisual){
            ++glassMasks;auto clip=panel.materialVisual.Clip().as<CompositionGeometricClip>();auto shape=NativeCornerGeometry::Shape::From(clip.Geometry());
            expect(shape.Size()==float2{w*unit,h*unit}&&shape.CornerRadius()==float2{r*unit,r*unit},"Mounted audio glass changed radius or extent");
            auto geometry=d2d(shape);expect(bool(geometry)||!NativeCornerGeometry::CanMorph(),"Audio glass has no actual Win11 geometry source");
            if(geometry){for(auto point:{D2D1::Point2F(.1f,.1f),D2D1::Point2F(w*.5f,h*.5f),D2D1::Point2F(r*.5f,r*.5f)}){BOOL hit=FALSE;check_hresult(geometry->FillContainsPoint({point.x*unit,point.y*unit},nullptr,.00001f,&hit));expect(bool(hit)==panel.PanelContains(bounds.left+point.x,bounds.top+point.y),"Mounted audio glass and input disagree");}}
            if(geometry&&metric.Smooth()){
                auto shoulder=metric.Shoulder().At(.5);double y=r-std::sqrt(std::max(0.,2*r*shoulder.x-shoulder.x*shoulder.x));D2D1_POINT_2F probe{float(shoulder.x),float((shoulder.y+y)*.5)};
                BOOL actual=FALSE;check_hresult(geometry->FillContainsPoint({probe.x*unit,probe.y*unit},nullptr,.00001f,&actual));auto arc=NativeContinuousCorners::Measure(w,h,r,0);
                expect(bool(actual)==panel.PanelContains(bounds.left+probe.x,bounds.top+probe.y),"Audio smooth shoulder differs between glass and input");
                expect(bool(actual)!=NativeContinuousCorners::Contains(arc,w,h,probe.x,probe.y),"Audio glass retained the circular negative control after a profile change");
            }
        }else expect(saver||reason==L"surface-budget"||reason==L"system-transparency-or-session"||reason==L"composition-error"||reason==L"unknown-error","Unexpected audio glass fallback");
        for(int i=0;i<int(panel.rows.size());++i){auto const &row=panel.rows[i];if(row.offscreen||!row.enabled||row.control==L"label"||row.control==L"separator")continue;auto region=panel.InteractionRegion(i);if(!region.Valid())continue;auto rect=region.Visible();float x=(rect.left+rect.right)/2,y=(rect.top+rect.bottom)/2;expect(panel.PanelContains(x,y),"Audio interaction center lies outside the parent");}
        if(!saver){
            auto suffix=std::wstring(osd?L"osd-":L"devices-")+(dark?L"dark-":L"light-")+std::to_wstring(int(dpi))+L"-s"+std::to_wstring(int(std::lround(smooth*100)));
            auto png=output+L"/"+suffix+L".png",base=output+L"/"+suffix+L"-underlay.png";
            AppearancePng(app.graphics,png,panel.width,panel.height,dpi,[&](auto c){c->Clear(D2D1::ColorF(0,0));panel.PaintPreview70(c);});++images;
            AppearancePng(app.graphics,base,panel.width,panel.height,dpi,[&](auto c){c->Clear(D2D1::ColorF(0,0));if(!osd){NativePaint paint(c,app.graphics,dark);paint.PanelShadow(bounds,r);}});++images;
            auto pixels=read(png),underlay=read(base);expect(pixels.w==underlay.w&&pixels.h==underlay.h,"Audio underlay dimensions differ");
            int px=int((bounds.left+.5f)*unit),py=int((bounds.top+.5f)*unit);bool same=true;for(int k=0;k<4;k++)same&=pixels.data[(size_t(py)*pixels.w+px)*4+k]==underlay.data[(size_t(py)*pixels.w+px)*4+k];expect(same,"Audio fill escaped the outer corner into shadow-only area");
            auto key=std::wstring(osd?L"osd":L"devices")+(dark?L"dark":L"light")+std::to_wstring(int(dpi));
            if(smooth==0)circular[key]=pixels;else{
                auto const &old=circular.at(key);int changed=0;int reach=int(std::ceil((r*2+2)*unit));int left=int(bounds.left*unit),top=int(bounds.top*unit);
                for(int y=top;y<std::min(top+reach,int(pixels.h));y++)for(int x=left;x<std::min(left+reach,int(pixels.w));x++){bool diff=false;for(int k=0;k<4;k++)diff|=old.data[(size_t(y)*old.w+x)*4+k]!=pixels.data[(size_t(y)*pixels.w+x)*4+k];changed+=diff;}
                expect(changed>0,"Actual audio painter ignored runtime smoothing");++profileDifferences;
            }
        }
        JsonObject row;Put(row,L"kind",panel.kind);Put(row,L"dpi",dpi);Put(row,L"dark",dark);Put(row,L"saver",saver);Put(row,L"requestedSmoothing",smooth);Put(row,L"effectiveSmoothing",metric.smoothing);Put(row,L"radius",r);Put(row,L"width",w);Put(row,L"height",h);Put(row,L"shoulderReach",metric.reach);Put(row,L"glass",bool(panel.materialVisual));Put(row,L"fallback",reason);matrix.Append(row);
        panel.DestroyHost();
    }
    expect(glassMasks>0&&profileDifferences==24&&saverFallbacks==36,"Audio matrix missed live/fallback or runtime profile paths");
    JsonObject result;result.Insert(L"allPass",JsonValue::CreateBooleanValue(true));Put(result,L"checks",checks);Put(result,L"images",images);Put(result,L"liveGlassMasks",glassMasks);Put(result,L"powerFallbacks",saverFallbacks);Put(result,L"profileRasterDifferences",profileDifferences);result.Insert(L"matrix",matrix);Put(result,L"scope",std::wstring(L"Owned HWND on existing private worker desktop; actual audio painters and SyncPaintMaterial masks; no live media, preferences, input desktop or GPU-present acceptance"));std::ofstream(std::filesystem::path(output)/L"audio-corners.json")<<to_string(result.Stringify());return checks;
}
