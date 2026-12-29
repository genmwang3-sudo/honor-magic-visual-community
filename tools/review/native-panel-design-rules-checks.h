#pragma once
// Review-only: actual native painters, shared text slots, hit regions and retained
// hover masks. No HWND, live preferences, media providers or injected input.
inline int CheckPanelDesignRules(std::wstring const &output){
    std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.synthetic=true;
    app.model.saverKnown=true;app.model.saverActive=false;int checks=0,failed=0,images=0,retained=0;JsonArray assertions,matrix,pixels;
    std::wstring scene=L"setup";
    auto check=[&](bool value,char const *why){++checks;failed+=!value;JsonObject a;Put(a,L"scene",scene);Put(a,L"name",std::wstring(to_hstring(why)));a.Insert(L"pass",JsonValue::CreateBooleanValue(value));assertions.Append(a);};
    auto closeFloat=[](float a,float b){return std::abs(a-b)<.005f;};
    auto rowIndex=[&](NativePopup const &p,std::wstring const &id){for(int i=0;i<int(p.rows.size());++i)if(p.rows[i].id==id||p.rows[i].key==id)return i;throw std::runtime_error("Required own row missing");};
    std::ifstream input(std::filesystem::path(output)/L"scenes.json");std::string bytes((std::istreambuf_iterator<char>(input)),{});
    if(bytes.empty()||bytes.size()>1048576)throw std::runtime_error("Reviewed scene input absent or unbounded");auto scenes=JsonArray::Parse(to_hstring(bytes));JsonObject music{nullptr},targets{nullptr};
    for(auto const &v:scenes){auto s=v.GetObject();if(Str(s,L"name")==L"enabled-expanded-editor")music=s;if(Str(s,L"name")==L"independent-pins")targets=s;}
    if(!music||!targets)throw std::runtime_error("Reviewed production music payloads absent");
    auto prepare=[&](NativePopup &p,std::wstring const &kind,JsonObject data,float width,float dpi,bool dark){
        p.kind=kind;p.width=width;p.height=1200;p.dpi=dpi;p.dark=dark;p.generic=kind!=L"@magic/calendar-popup";p.materialPreview=true;p.token=L"owned-panel-rules";
        p.packet=JsonObject{};p.packet.Insert(L"data",data);p.caption=Str(data,L"title");p.musicEditing=p.MusicView();p.musicAlways=Bool(data,L"musicCustomAlways");p.musicTextLimit=int(Num(data,L"musicTextLimit",20));p.musicAutoWidth=Bool(data,L"musicAutoWidth");p.musicWidthConfigured=Bool(data,L"musicWidthConfigured");
        p.BuildRows();if(p.FunctionalPanel()){p.height=p.FunctionalHeight({0,0,6000,6000},dpi/96);p.BuildRows();}
    };
    auto shapeD2D=[&](NativeCornerGeometry::Shape const &shape){com_ptr<ID2D1Geometry> geometry;if(shape.path){auto source=shape.path.Path().as<Windows::Graphics::IGeometrySource2D>().as<ABI::Windows::Graphics::IGeometrySource2DInterop>();check_hresult(source->GetGeometry(geometry.put()));}return geometry;};
    auto validateRegion=[&](NativePopup &p,int index){
        auto region=p.InteractionRegion(index);auto v=region.Visible();if(!region.Valid())return;
        float x=(v.left+v.right)/2,y=(v.top+v.bottom)/2;check(p.Hit(x,y)==index,"Actual row center reaches the original offered action");
        check(region.constrained,"Hover and input own a parent contour mask");
        p.popupRoot=app.graphics.compositor.CreateContainerVisual();p.interactionPoint={x,y};p.SyncInteraction(index);auto &visual=p.interactionVisual;
        check(bool(visual.root)&&bool(visual.parentGeometry),"Actual SyncInteraction attaches both retained masks");
        check(visual.lastRadius==region.radius,"Retained leaf and input use one semantic radius");
        auto parent=shapeD2D(visual.parentGeometry),leaf=shapeD2D(visual.geometry);float scale=p.dpi/96;
        if(parent&&leaf){for(auto point:{D2D1::Point2F(region.bounds.left+.1f,region.bounds.top+.1f),D2D1::Point2F(x,y),D2D1::Point2F(region.bounds.left+region.radius*.5f,region.bounds.top+region.radius*.5f)}){
            BOOL a=FALSE,b=FALSE;check_hresult(parent->FillContainsPoint({point.x*scale,point.y*scale},nullptr,.0001f,&a));check_hresult(leaf->FillContainsPoint({(point.x-region.bounds.left)*scale,(point.y-region.bounds.top)*scale},nullptr,.0001f,&b));
            bool combined=a&&b&&Inside(v,point.x,point.y);check(combined==region.Contains(point.x,point.y),"Retained parent/leaf and scrolled hit contours agree");
        }}else check(!NativeCornerGeometry::CanMorph(),"Win11 retained path source missing");
        ++retained;visual.Release(p.popupRoot);check(p.popupRoot.Children().Count()==0&&!visual.root&&!visual.parentGeometry,"Retained feedback detaches before the owner releases");p.popupRoot=nullptr;
    };
    struct Raster{UINT w=0,h=0;std::vector<BYTE> data;};
    auto read=[&](std::wstring const &path){Raster r;com_ptr<IWICBitmapDecoder> decoder;check_hresult(app.graphics.wic->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnLoad,decoder.put()));com_ptr<IWICBitmapFrameDecode> frame;check_hresult(decoder->GetFrame(0,frame.put()));check_hresult(frame->GetSize(&r.w,&r.h));com_ptr<IWICFormatConverter> format;check_hresult(app.graphics.wic->CreateFormatConverter(format.put()));check_hresult(format->Initialize(frame.get(),GUID_WICPixelFormat32bppRGBA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom));r.data.resize(size_t(r.w)*r.h*4);check_hresult(format->CopyPixels(nullptr,r.w*4,UINT(r.data.size()),r.data.data()));return r;};
    auto render=[&](NativePopup &p,std::wstring const &name,int index=-1,bool legacy=false){
        auto path=output+L"/"+name+L".png";AppearancePng(app.graphics,path,p.width,p.height,p.dpi,[&](auto c){c->Clear(D2D1::ColorF(p.dark?0x26374a:0x94c4fd));p.PaintPreview70(c);
            if(index>=0){NativePaint paint(c,app.graphics,p.dark);auto r=p.InteractionRegion(index);paint.Interaction(r,false,true,false);
                if(legacy){auto const &row=p.rows[index];auto b=row.rect;auto background=paint.theme.Material(p.MaterialTier(),p.Glass());background.a=1;paint.RegionFill(r,background);NativeMusicLine(paint,row.label,{b.left,b.top,b.right-52,b.top+28},13,paint.theme.Ink());NativeMusicLine(paint,row.detail,{b.left,b.top+28,b.right,b.bottom},12,paint.theme.Muted());p.PaintToggle(paint,row,{b.right-40,b.top+4,b.right,b.top+24});}
            }
        });++images;return path;
    };
    // The real old painter excerpt is retained as a deterministic negative for
    // the reported zero-padding defect, not described as a full old renderer.
    auto inkBounds=[&](NativePopup &p,int index,bool legacy){auto saved=p.rows[index];auto name=scene+(legacy?L"-legacy-row":L"-candidate");auto actual=render(p,name,index,legacy);
        p.rows[index].label=L"\u200b";if(!saved.detail.empty())p.rows[index].detail=L"\u200b";auto under=render(p,name+L"-underlay",index,legacy);p.rows[index]=saved;
        auto a=read(actual),b=read(under);auto rect=p.rows[index].rect;float scale=p.dpi/96;int minX=int(a.w),maxX=-1;
        for(int y=std::max(0,int(std::floor(rect.top*scale)));y<std::min(int(a.h),int(std::ceil(rect.bottom*scale)));++y)for(int x=std::max(0,int(std::floor(rect.left*scale)));x<std::min(int(a.w),int(std::ceil(rect.right*scale)));++x){bool diff=false;for(int k=0;k<4;++k)diff|=a.data[(size_t(y)*a.w+x)*4+k]!=b.data[(size_t(y)*b.w+x)*4+k];if(diff){minX=std::min(minX,x);maxX=std::max(maxX,x);}}
        bool padded=maxX>=minX&&minX>=int(std::floor((rect.left+12)*scale))-1&&maxX<int(std::ceil((rect.right-12)*scale))+1;
        check(maxX>=minX,"Actual painter produced measurable label/detail ink");check(legacy?!padded:padded,legacy?"Old row painter fails the same independent 12 DIP ink contract":"Actual label/detail ink retains independent 12 DIP side padding");
        JsonObject m;Put(m,L"scene",scene);Put(m,L"legacy",legacy);Put(m,L"dpi",p.dpi);Put(m,L"leftPx",minX);Put(m,L"rightPx",maxX);Put(m,L"frameLeft",rect.left);Put(m,L"frameRight",rect.right);pixels.Append(m);
    };
    for(float width:{220.f,320.f,440.f,640.f})for(float dpi:{96.f,144.f,192.f})for(bool dark:{false,true})for(double smoothing:{0.,.6,1.}){
        app.model.preferences=JsonObject{};Put(app.model.preferences,L"cornerSmoothing",smoothing);app.model.preferences.Insert(L"windowAnimations",JsonValue::CreateBooleanValue(false));app.RefreshRenderPolicy();Preview70Theme::systemDark=dark;
        scene=L"matrix-w"+std::to_wstring(int(width))+L"-d"+std::to_wstring(int(dpi))+L"-dark"+std::to_wstring(dark)+L"-s"+std::to_wstring(int(smoothing*100));
        for(float span:{0.f,8.f,28.f,width-72})for(bool detail:{false,true}){D2D1_RECT_F b{20,40,20+span,100};auto s=NativePanelLayout::ToggleRow(b,detail);check(s.label.right>=s.label.left&&s.toggle.right>=s.toggle.left&&s.detail.right>=s.detail.left,"Slot clamping never produces a negative text/control width");if(span>=100){check(closeFloat(s.label.left,b.left+12)&&closeFloat(s.toggle.right,b.right-12)&&closeFloat(s.label.right+8,s.toggle.left),"Shared ordinary row owns 12 DIP sides and an 8 DIP text/control gap");}}
        NativePopup p(app);prepare(p,L"@magic/media-popup",JsonObject::Parse(music.GetNamedObject(L"data").Stringify()),width,dpi,dark);int i=rowIndex(p,L"music-show-application-audio");auto const &row=p.rows[i];auto slots=NativePanelLayout::ToggleRow(row.rect,true);
        check(p.MaterialRadius()==14&&p.InteractionRegion(i).radius==NativeMetrics::PanelRadius,"Music uses the common outer and row radius tokens");
        check(closeFloat(slots.toggle.right,row.rect.right-12)&&closeFloat(slots.label.left,row.rect.left+12),"Music editor uses the shared padded slots");validateRegion(p,i);
        auto frame=std::find_if(p.functionalFrames.begin(),p.functionalFrames.end(),[&](auto const &f){return f.label.starts_with(L"music-editor-")&&row.rect.left>=f.rect.left&&row.rect.right<=f.rect.right&&row.rect.top>=f.rect.top&&row.rect.bottom<=f.rect.bottom;});
        check(frame!=p.functionalFrames.end()&&closeFloat(p.InteractionRegion(i).parentMask.rect.left,frame->rect.left),"Editor feedback clips to its actual nested surface");
        if(smoothing==.6&&dpi!=144&&width==320){inkBounds(p,i,false);if(!dark)inkBounds(p,i,true);}
        p.rows[i].enabled=false;check(!p.InteractionRegion(i).Valid(),"Disabled switch cannot claim input");p.rows[i].enabled=true;p.rows[i].offscreen=true;check(!p.InteractionRegion(i).Valid(),"Offscreen switch cannot claim input");p.Release();
        for(auto view:{L"calendar",L"countdown",L"stopwatch"}){
            NativePopup clock(app);JsonObject data;JsonObject tools;Put(tools,L"view",std::wstring(view));data.Insert(L"clockTools",tools);clock.year=clock.selectedYear=2026;clock.month=clock.selectedMonth=11;clock.selectedDay=20;clock.firstWeekday=1;
            prepare(clock,L"@magic/calendar-popup",data,width,dpi,dark);check(clock.MaterialRadius()==14&&NativePanelLayout::Reference(clock.kind),"Clock belongs to the same outer-radius peer group as Music and Control Center");
            auto sec=rowIndex(clock,L"clock:seconds");auto hs=NativePanelLayout::HeaderToggleContent(width);auto tb=NativePanelLayout::HeaderValue(width);
            auto frameRight=clock.rows[sec].rect.right;
            check(frameRight<=width-14&&closeFloat(frameRight-hs.toggle.right,NativePanelLayout::CompactPadding)&&closeFloat(hs.toggle.right-hs.toggle.left,38)&&closeFloat(hs.toggle.top,29)&&closeFloat(hs.toggle.bottom,51),"Clock capsule and its padded hit frame fit inside the constrained sheet");
            check(tb.right+8==clock.rows[sec].rect.left&&hs.label.right<=hs.toggle.left-8,"Clock label/time/control use separate measured slots");validateRegion(clock,sec);
            auto tab=rowIndex(clock,L"clock:calendar");check(clock.InteractionRegion(tab).radius==10,"Calendar footer fill and feedback share the panel-row radius");validateRegion(clock,tab);
            auto outer=clock.MaterialBounds();check(!clock.PanelContains(outer.left+.1f,outer.top+.1f)&&clock.PanelContains(width/2,clock.height/2),"Clock outer input clips the same material corners");
            if(std::wstring(view)==L"calendar"){auto heading=rowIndex(clock,L"heading");check(clock.rows[heading].label==L"2026年11月20日 星期五","r3 selected date and weekday remain intact");auto day=rowIndex(clock,L"day:2026-11-20");check(clock.rows[day].active&&clock.InteractionRegion(day).radius==10,"Selected day shares the actual row contour");
                if(smoothing==.6&&width==320&&dpi!=144){clock.hover=day;render(clock,scene+L"-calendar");clock.yearMode=true;clock.BuildRows();render(clock,scene+L"-year");}
            }else if(smoothing==.6&&width==320&&dpi==96)render(clock,scene+L"-"+view);
            clock.calendarPendingUntil=1;clock.BuildRows();
            bool tabsReady=true;
            for(auto id:{L"clock:calendar",L"clock:countdown",L"clock:stopwatch"}){
                auto index=rowIndex(clock,id);
                tabsReady=tabsReady&&clock.InteractionRegion(index).Valid()&&clock.InteractionRegion(index).radius==10&&
                    clock.rows[index].active==(std::wstring(id)==std::wstring(L"clock:")+view);
            }
            check(tabsReady&&!clock.InteractionRegion(rowIndex(clock,L"clock:seconds")).Valid(),
                "Pending commands guard changes while all three tabs keep selection, contours and navigation");
            clock.Release();
        }
        JsonObject m;Put(m,L"width",width);Put(m,L"dpi",dpi);Put(m,L"dark",dark);Put(m,L"smoothing",smoothing);matrix.Append(m);
    }
    // Existing ordinary row families, using their actual BuildRows/paint route.
    for(auto family:{L"targets",L"display",L"generic",L"center"})for(bool dark:{false,true}){
        scene=std::wstring(family)+(dark?L"-dark":L"-light");JsonObject data=JsonObject::Parse(LR"({"title":"自有测试面板","rows":[{"id":"owned-toggle","label":"长中文开关标题 English text 👩‍💻 不应覆盖开关","detail":"说明文字需要在足够宽度内完整换行，不贴两侧边界。","control":"toggle","enabled":true,"value":1}]})");
        std::wstring kind=L"@magic/owned-panel-rules";if(std::wstring(family)==L"targets"){kind=L"@magic/media-popup";data.Insert(L"nativeApplicationAudioTargets",JsonValue::CreateBooleanValue(true));}if(std::wstring(family)==L"display"){kind=L"@magic/quick-settings";data.Insert(L"nativeDisplayView",JsonValue::CreateBooleanValue(true));}if(std::wstring(family)==L"center")kind=L"@magic/notifications";
        NativePopup p(app);prepare(p,kind,data,330,192,dark);int i=rowIndex(p,L"owned-toggle");if(!p.FunctionalPanel())p.height=260;check(!p.rows[i].offscreen,"Common row remains in the original visible list");validateRegion(p,i);inkBounds(p,i,false);p.Release();
    }
    {
        scene=L"disconnected-command";NativePopup p(app);prepare(p,L"@magic/media-popup",music.GetNamedObject(L"data"),440,96,false);auto i=rowIndex(p,L"music-show-application-audio");app.pipe.outgoing.clear();p.Activate(i);
        check(app.pipe.outgoing.size()==1,"One music switch gesture still emits exactly one offered command");if(!app.pipe.outgoing.empty()){auto wire=JsonObject::Parse(to_hstring(app.pipe.outgoing.back()));check(Str(wire.GetNamedObject(L"result"),L"id")==L"music-show-application-audio","Music padding change preserves the command identity");}app.pipe.outgoing.clear();p.Release();
    }
    JsonObject report;report.Insert(L"allPass",JsonValue::CreateBooleanValue(failed==0));Put(report,L"checks",checks);Put(report,L"failures",failed);Put(report,L"images",images);Put(report,L"retainedMasks",retained);report.Insert(L"applicationHwndCreated",JsonValue::CreateBooleanValue(false));report.Insert(L"liveMediaOrPreferences",JsonValue::CreateBooleanValue(false));Put(report,L"scope",std::wstring(L"No-window actual D2D painters and retained WUC mask geometry; D2D hover replay is not a WUC presentation or real input test"));report.Insert(L"matrix",matrix);report.Insert(L"pixels",pixels);report.Insert(L"assertions",assertions);std::ofstream(std::filesystem::path(output)/L"panel-rules.json")<<to_string(report.Stringify());return failed?2:0;
}