#pragma once
// Execute both native layouts and painters on an owned, never-switched desktop.
// MaterialBounds is the visible surface; contentX/Y are transparent host gutters.
inline int CheckPanelCornerActions(std::wstring const &output){
    std::filesystem::create_directories(output);
    auto name=L"MagicPanelCorners-"+std::to_wstring(GetCurrentProcessId());
    auto desktop=CreateDesktopW(name.c_str(),nullptr,nullptr,0,GENERIC_ALL,nullptr);
    if(!desktop)throw_last_error();
    int checks=0,failures=0,images=0,pixelChecks=0,legacyRejected=0;std::string error;
    JsonArray geometry;bool privateDesktop=false,oldMusicChecks=false;
    std::thread worker([&]{try{
        check_bool(SetThreadDesktop(desktop));check_hresult(OleInitialize(nullptr));
        struct Apartment{~Apartment(){winrt::clear_factory_cache();OleUninitialize();}}apartment;
        auto desktopName=[](HDESK d){wchar_t text[256]{};DWORD bytes=0;check_bool(GetUserObjectInformationW(d,UOI_NAME,text,sizeof(text),&bytes));return std::wstring(text);};
        auto input=OpenInputDesktop(0,FALSE,DESKTOP_READOBJECTS);if(!input)throw_last_error();
        privateDesktop=desktopName(GetThreadDesktop(GetCurrentThreadId()))!=desktopName(input);CloseDesktop(input);
        auto expect=[&](bool ok,char const *why){++checks;if(!ok){++failures;std::ofstream f(std::filesystem::path(output)/L"assertions.jsonl",std::ios::app);f<<"{\"check\":"<<checks<<",\"message\":\""<<why<<"\"}\n";}};
        expect(privateDesktop,"Fixture must not run on the input desktop");
        {
            App app;app.graphics.Start();app.model.synthetic=true;app.popupCycles=1;app.model.preferences=JsonObject{};
            app.model.saverKnown=true;app.model.saverActive=false;
            struct Pixels{UINT w=0,h=0;std::vector<BYTE> rgba;};
            auto read=[&](std::wstring const &path){Pixels p;com_ptr<IWICBitmapDecoder> decoder;check_hresult(app.graphics.wic->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnLoad,decoder.put()));com_ptr<IWICBitmapFrameDecode> frame;check_hresult(decoder->GetFrame(0,frame.put()));check_hresult(frame->GetSize(&p.w,&p.h));com_ptr<IWICFormatConverter> converter;check_hresult(app.graphics.wic->CreateFormatConverter(converter.put()));check_hresult(converter->Initialize(frame.get(),GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom));p.rgba.resize(static_cast<size_t>(p.w)*p.h*4);check_hresult(converter->CopyPixels(nullptr,p.w*4,static_cast<UINT>(p.rgba.size()),p.rgba.data()));return p;};
            auto content=[](bool music,bool editing){
                JsonObject data;JsonArray rows;
                data.Insert(music?L"nativeMusicView":L"nativeControlCenter",JsonValue::CreateBooleanValue(true));data.Insert(L"centerEditing",JsonValue::CreateBooleanValue(editing));
                auto add=[&](std::wstring id,std::wstring label,std::wstring control){JsonObject r;Put(r,L"id",id);Put(r,L"label",label);Put(r,L"control",control);r.Insert(L"enabled",JsonValue::CreateBooleanValue(true));rows.Append(r);};
                if(music){add(L"music-edit",L"编辑顶栏文本",L"music-edit");add(L"music-empty",L"暂无播放源",L"label");add(L"music-custom-text",L"顶栏自定义文本",L"text");add(L"music-custom-fallback",L"仅无播放源时生效",L"music-setting");add(L"music-custom-always",L"始终生效",L"music-setting");}
                else add(L"center:edit",editing?L"完成编辑":L"编辑控制中心",L"center-edit");
                data.Insert(L"rows",rows);return data;
            };
            for(bool music:{true,false})for(bool editing:{false,true})for(bool dark:{false,true})for(float width:{440.f,640.f})for(float dpi:{72.f,96.f,120.f,144.f,168.f,192.f,288.f,384.f}){
                NativePopup panel(app);panel.kind=music?L"@magic/media-popup":L"@magic/quick-settings";panel.width=width;panel.height=360;panel.dpi=dpi;panel.dark=dark;panel.generic=true;panel.materialPreview=true;panel.musicEditing=editing;
                panel.packet=JsonObject{};panel.packet.Insert(L"data",content(music,editing));panel.BuildRows();
                panel.height=panel.FunctionalHeight({0,0,7680,4320},dpi/96);panel.BuildRows();
                auto id=music?L"music-edit":L"center:edit";
                auto it=std::find_if(panel.rows.begin(),panel.rows.end(),[&](auto const &r){return r.id==id;});
                if(it==panel.rows.end())throw std::runtime_error("Corner action missing");
                int index=static_cast<int>(it-panel.rows.begin());auto button=it->rect,material=panel.MaterialBounds(),glyph=NativePanelIcons::Bounds(button);
                float top=button.top-material.top,right=material.right-button.right,unit=dpi/96;
                expect(std::abs(top-right)<.0001f,"Visible top/right action insets differ");
                expect(std::abs(top-8)<.0001f,"Corner action does not use the shared 8 DIP inset");
                expect(std::abs(button.right-button.left-36)<.0001f&&std::abs(button.bottom-button.top-36)<.0001f,"Corner action is not a 36 DIP square");
                expect(button.bottom+4<=panel.functionalTop+.001f,"Corner action overlaps body rows");
                expect(std::abs((glyph.left+glyph.right)-(button.left+button.right))<.0001f&&std::abs((glyph.top+glyph.bottom)-(button.top+button.bottom))<.0001f,"Pencil is not centered in its real hit target");
                auto legacy=music?D2D1::RectF(width-60,14,width-24,50):D2D1::RectF(width-58,18,width-24,50);
                bool reject=std::abs((legacy.top-material.top)-(material.right-legacy.right))>1;
                expect(reject,"Legacy unequal-inset negative control was not rejected");legacyRejected+=reject;
                for(auto origin:{float2{0,0},float2{23.375f,11.625f}}){
                    panel.contentX=origin.x;panel.contentY=origin.y;
                    auto cx=(button.left+button.right)/2+origin.x,cy=(button.top+button.bottom)/2+origin.y;
                    expect(panel.Hit(std::round(cx*unit)/unit,std::round(cy*unit)/unit)==index,"DPI/gutter mapping changed the offered action hit target");
                    expect(panel.Hit(button.right+origin.x+1,cy)!=index,"Action hit target extends into its outside margin");
                    auto topPx=std::round((origin.y+button.top)*unit)-std::round((origin.y+material.top)*unit);
                    auto rightPx=std::round((origin.x+material.right)*unit)-std::round((origin.x+button.right)*unit);
                    expect(std::abs(topPx-rightPx)<=1,"Physical top/right inset differs by more than one rounding pixel");
                }
                JsonObject g;Put(g,L"panel",std::wstring(music?L"music":L"control-center"));g.Insert(L"editing",JsonValue::CreateBooleanValue(editing));g.Insert(L"dark",JsonValue::CreateBooleanValue(dark));Put(g,L"width",width);Put(g,L"dpi",dpi);Put(g,L"topInset",top);Put(g,L"rightInset",right);geometry.Append(g);
                if(width!=440||!editing)continue;
                panel.contentX=panel.contentY=0;panel.hover=index;
                auto suffix=std::wstring(music?L"music-":L"control-center-")+(dark?L"dark-":L"light-")+std::to_wstring(static_cast<int>(dpi));
                auto before=output+L"/"+suffix+L"-header.png",base=output+L"/"+suffix+L"-underlay.png";
                auto paint=[&](auto c){c->Clear(D2D1::ColorF(0x70b5eb));panel.PaintPreview70(c);};
                AppearancePng(app.graphics,before,width,76,dpi,paint);++images;auto actual=read(before);
                auto saved=panel.rows[index];panel.rows.erase(panel.rows.begin()+index);panel.hover=-1;
                AppearancePng(app.graphics,base,width,76,dpi,paint);++images;auto underlay=read(base);
                panel.rows.insert(panel.rows.begin()+index,saved);panel.hover=index;
                auto different=[&](int x,int y){for(int k=0;k<4;k++)if(actual.rgba[(static_cast<size_t>(y)*actual.w+x)*4+k]!=underlay.rgba[(static_cast<size_t>(y)*underlay.w+x)*4+k])return true;return false;};
                int minX=static_cast<int>(actual.w),minY=static_cast<int>(actual.h),maxX=-1,maxY=-1;
                for(int y=0;y<static_cast<int>(actual.h);y++)for(int x=static_cast<int>((width-80)*unit);x<static_cast<int>(actual.w);x++)if(different(x,y)){minX=std::min(minX,x);maxX=std::max(maxX,x);minY=std::min(minY,y);maxY=std::max(maxY,y);}
                expect(maxX>=minX&&maxY>=minY,"Actual header button/feedback was not painted");
                expect(minX>=std::floor(button.left*unit)&&maxX<std::ceil(button.right*unit)&&minY>=std::floor(button.top*unit)&&maxY<std::ceil(button.bottom*unit),"Actual icon/highlight pixels escaped the shared action bounds");
                int topPixels=minY-static_cast<int>(std::floor(material.top*unit));
                int rightPixels=static_cast<int>(std::ceil(material.right*unit))-maxX-1;
                expect(std::abs(topPixels-rightPixels)<=1,"Actual painted top/right action margins differ by more than one raster pixel");
                Put(g,L"paintTopInsetPx",topPixels);Put(g,L"paintRightInsetPx",rightPixels);
                // Exact same-coordinate underlay comparison: no RGB tolerance and
                // no comparison between neighboring grain/material samples.
                for(int y=0;y<static_cast<int>(actual.h);y++)for(int x=static_cast<int>((width-80)*unit);x<static_cast<int>(actual.w);x++)if(x<std::floor(button.left*unit)||x>=std::ceil(button.right*unit)||y<std::floor(button.top*unit)||y>=std::ceil(button.bottom*unit)){
                    ++pixelChecks;if(different(x,y)){expect(false,"Header action changed pixels outside its own rectangle");break;}
                }
                if(dpi==96||dpi==192){AppearancePng(app.graphics,output+L"/"+suffix+L"-panel.png",width,panel.height,dpi,paint);++images;}
            }
        }
        if(!failures){oldMusicChecks=CheckMusicSources(output+L"/music-existing")==0;expect(oldMusicChecks,"Existing source, autosave, IME guard and resize checks failed");}
        auto inputEnd=OpenInputDesktop(0,FALSE,DESKTOP_READOBJECTS);if(!inputEnd)throw_last_error();
        expect(desktopName(GetThreadDesktop(GetCurrentThreadId()))!=desktopName(inputEnd),"Checks switched to the input desktop");CloseDesktop(inputEnd);
    }catch(winrt::hresult_error const &e){error=to_string(e.message());}catch(std::exception const &e){error=e.what();}});
    worker.join();CloseDesktop(desktop);
    JsonObject result;result.Insert(L"allPass",JsonValue::CreateBooleanValue(error.empty()&&!failures));Put(result,L"checks",checks);Put(result,L"failures",failures);Put(result,L"images",images);Put(result,L"pixelPredicates",pixelChecks);Put(result,L"legacyGeometryRejected",legacyRejected);result.Insert(L"privateDesktop",JsonValue::CreateBooleanValue(privateDesktop));result.Insert(L"existingMusicChecksRan",JsonValue::CreateBooleanValue(oldMusicChecks));Put(result,L"error",std::wstring(to_hstring(error)));result.Insert(L"geometry",geometry);
    Put(result,L"scope",std::wstring(L"Actual native layouts, hit regions and D2D painters on a never-switched private desktop. Synthetic backdrop only; no live media source, persistence or real mixed-DPI acceptance."));
    std::ofstream(std::filesystem::path(output)/L"checks.json")<<to_string(result.Stringify());
    return error.empty()&&!failures?0:1;
}
