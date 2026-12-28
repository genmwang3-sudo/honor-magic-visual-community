#pragma once
// Production painters/compositor objects, no HWND, settings or device actions.
inline int CheckNov08Bugs(std::wstring const &output){
    std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.synthetic=true;app.model.preferences=JsonObject{};
    JsonObject checks;auto expect=[&](wchar_t const *name,bool pass){checks.Insert(name,JsonValue::CreateBooleanValue(pass));if(!pass)throw std::runtime_error(to_string(name));};
    auto root=app.graphics.compositor.CreateContainerVisual();NativeMarquee artist;
    std::wstring names=L"Sangmi / lynYuan / 四洛卡 / 森木 / nini / 夕妄xwzzz / Keith";
    D2D1_RECT_F area{36,30,246,58},viewport{0,0,280,80};
    expect(L"artist-overflow-uses-bounded-retained-surface",artist.Sync(app.graphics,root,names,area,viewport,2,false,true,512*1024,11.5f,400,true)&&artist.bytes<=512*1024);
    auto before=artist.surface;for(int i=0;i<100;i++)artist.Sync(app.graphics,root,names,area,viewport,2,false,true,512*1024,11.5f,400,true);
    expect(L"same-artist-does-not-rasterize-on-republish",artist.surface==before);
    expect(L"artist-clip-is-single-row",artist.clip.Size().y==56&&artist.clip.Size().x==420);
    artist.Sync(app.graphics,root,L"短名称",area,viewport,2,false,true,512*1024,11.5f,400,true);
    expect(L"short-artist-releases-animation",!artist.surface&&!artist.bytes);
    artist.Sync(app.graphics,root,names,area,viewport,2,true,true,512*1024,11.5f,400,true);
    artist.Sync(app.graphics,root,names,area,viewport,2,true,false,512*1024,11.5f,400,true);
    expect(L"reduced-motion-releases-animation",!artist.surface&&!artist.bytes);
    artist.Sync(app.graphics,root,names,area,{0,100,280,200},2,false,true,512*1024,11.5f,400,true);
    expect(L"offscreen-artist-has-no-surface",!artist.surface&&!artist.bytes);
    artist.Sync(app.graphics,root,names,area,viewport,2,false,true,0,11.5f,400,true);
    expect(L"zero-budget-does-not-allocate",!artist.surface&&!artist.bytes);
    artist.Release();
    Window window(app,L"owned-nov08");window.width=800;window.height=600;
    window.panelRect={100,100,550,600};window.contentRect={120,190,500,590};
    Tile tile;tile.key=L"owned-item";tile.name=L"Owned file";window.selected.insert(tile.key);window.focusKey=tile.key;
    auto alpha=[&](std::wstring const &path,int x,int y){com_ptr<IWICBitmapDecoder> decoder;check_hresult(app.graphics.wic->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnLoad,decoder.put()));
        com_ptr<IWICBitmapFrameDecode> frame;check_hresult(decoder->GetFrame(0,frame.put()));com_ptr<IWICFormatConverter> converter;check_hresult(app.graphics.wic->CreateFormatConverter(converter.put()));
        check_hresult(converter->Initialize(frame.get(),GUID_WICPixelFormat32bppBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom));WICRect pixel{x,y,1,1};BYTE bytes[4]{};check_hresult(converter->CopyPixels(&pixel,4,4,bytes));return bytes[3];};
    int images=0;
    for(bool dark:{false,true})for(int scale:{1,2}){
        Preview70Theme::systemDark=dark;
        for(bool detached:{false,true}){
            auto id=std::wstring(dark?L"dark":L"light")+L"-"+std::to_wstring(scale)+(detached?L"-drag":L"-viewport");auto path=output+L"/"+id+L".png";
            AppearancePng(app.graphics,path,104,114,96.f*scale,[&](auto c){window.PaintTile(c,tile,{4,4,100,110},0,true,detached);});images++;
            if(detached){bool complete=true;for(auto point:{POINT{52,5},POINT{5,57},POINT{98,57},POINT{52,108}})complete=complete&&alpha(path,point.x*scale,point.y*scale)>0;
                expect((L"four-drag-edges-"+id).c_str(),complete);
            }else expect((L"ordinary-viewport-still-clips-"+id).c_str(),alpha(path,52*scale,5*scale)==0);
        }
    }
    JsonObject result;result.Insert(L"allPass",JsonValue::CreateBooleanValue(true));result.Insert(L"checks",checks);Put(result,L"images",static_cast<double>(images));Put(result,L"scope",std::wstring(L"Offscreen production painting, four-edge alpha checks and retained marquee resource checks; no desktop/device changes."));
    std::ofstream file(std::filesystem::path(output)/L"report.json");file<<to_string(result.Stringify());return 0;
}
