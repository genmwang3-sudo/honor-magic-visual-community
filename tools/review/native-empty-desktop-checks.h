#pragma once
// Own composition surfaces only: no HWND, desktop attachment, input or live state.
inline int CheckEmptyDesktopResources(std::wstring const &output,bool baseline){
    std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.synthetic=true;app.model.desktopRuntime=true;
    Board board;board.id=L"owned-empty";board.pages={L"page"};board.pageId=L"page";app.model.boards.push_back(board);
    Window window(app,board.id);window.width=800;window.height=1248;window.dpi=192;
    int checks=0;auto expect=[&](bool pass,char const *why){if(!pass)throw std::runtime_error(why);++checks;};
    auto emptyPixels=window.RootSurfacePixels();expect(emptyPixels.cx==1&&emptyPixels.cy==1,"empty desktop allocates full surface");
    app.model.boards[0].tiles.push_back(Tile{});expect(window.RootSurfacePixels().cx==1600,"new item does not restore paint space");app.model.boards[0].tiles.clear();
    app.model.boards[0].pages.push_back(L"second");expect(window.RootSurfacePixels().cy==2496,"page edge lost paint space");app.model.boards[0].pages.pop_back();
    window.gridOpening=true;expect(window.RootSurfacePixels().cx==1600,"grid editor lost paint space");window.gridOpening=false;
    app.model.desktopRuntime=false;expect(window.RootSurfacePixels().cx==1600,"non-desktop preview was shrunk");app.model.desktopRuntime=true;
    auto sample=[&](){
        com_ptr<ID3D11DeviceContext> device;app.graphics.d3d->GetImmediateContext(device.put());com_ptr<ID3D11Query> query;D3D11_QUERY_DESC info{D3D11_QUERY_EVENT,0};check_hresult(app.graphics.d3d->CreateQuery(&info,query.put()));device->End(query.get());device->Flush();ULONGLONG until=GetTickCount64()+2000;BOOL complete=FALSE;HRESULT hr=S_FALSE;while((hr=device->GetData(query.get(),&complete,sizeof(complete),0))==S_FALSE&&GetTickCount64()<until)Sleep(1);expect(hr==S_OK&&complete,"GPU work did not settle");
        PROCESS_MEMORY_COUNTERS_EX m{};m.cb=sizeof(m);check_bool(GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m),sizeof(m)));
        JsonObject row;Put(row,L"privateCommitBytes",static_cast<double>(m.PrivateUsage));Put(row,L"workingSetBytes",static_cast<double>(m.WorkingSetSize));row.Insert(L"gpu",app.graphics.Metrics());return row;
    };
    auto before=sample();auto pixels=baseline?SIZE{1600,2496}:window.RootSurfacePixels();
    window.desktopSurface=app.graphics.composition.CreateDrawingSurface({static_cast<float>(pixels.cx),static_cast<float>(pixels.cy)},Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,Windows::Graphics::DirectX::DirectXAlphaMode::Premultiplied);
    window.DrawSurface(window.desktopSurface,false);auto retained=sample();
    expect(window.rootRedraws==1,"surface was not painted");
    JsonObject report;report.Insert(L"allPass",JsonValue::CreateBooleanValue(true));report.Insert(L"baseline",JsonValue::CreateBooleanValue(baseline));Put(report,L"checks",checks);Put(report,L"retainedSurfaceBytes",static_cast<double>(pixels.cx)*pixels.cy*4);report.Insert(L"before",before);report.Insert(L"retained",retained);
    Put(report,L"scope",std::wstring(L"Owned offscreen empty 1600x2496 desktop surface. Content, multiple pages and grid editing restore full dimensions. Working set, private commit and GPU allocations are separate counters; not a live-desktop or 30 MB idle reduction claim."));
    std::ofstream file(std::filesystem::path(output)/L"report.json");file<<to_string(report.Stringify());return 0;
}
