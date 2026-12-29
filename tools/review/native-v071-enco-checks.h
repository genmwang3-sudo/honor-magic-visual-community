#pragma once
inline int CheckV071Enco(std::wstring const &output){
 std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.synthetic=true;app.model.components=true;app.model.preferences=JsonObject{};
 Board board;board.id=L"enco-owned";board.stepX=board.stepY=96;Tile tile;tile.key=L"card:enco";tile.card=JsonObject::Parse(LR"json({"id":"enco","type":"system.encodeck","columns":4,"rows":2,"settings":{}})json");board.tiles={tile};board.positions[tile.key]={0,0,4,2};app.model.boards={board};
 Window window(app,board.id);window.width=640;window.height=480;int checks=0,images=0;auto expect=[&](bool v,char const *name){if(!v)throw std::runtime_error(name);++checks;};
 auto data=JsonObject::Parse(LR"json({"available":true,"deviceConnected":true,"controlReady":true,"canSetNoise":true,"deviceName":"HUAWEI FreeBuds Pro 2","noiseMode":"NoiseCancellation","left":{"level":86,"stale":false},"right":{"level":85,"stale":false},"case":{"level":64,"stale":false},"modes":[{"mode":"Off","index":2,"enabled":true},{"mode":"NoiseCancellation","index":7,"enabled":true},{"mode":"Adaptive","index":9,"enabled":false},{"mode":"Transparency","index":5,"enabled":true}],"levels":[{"index":8,"enabled":true,"label":"深度","selected":true},{"index":3,"enabled":false,"label":"轻度"}]})json");
 auto audio=JsonObject::Parse(LR"json({"available":true,"defaultDeviceId":"owned-output","defaultDeviceName":"耳机 (HUAWEI FreeBuds Pro 2)","volume":0.68,"muted":false,"devices":[{"id":"owned-output","name":"耳机 (HUAWEI FreeBuds Pro 2)"},{"id":"speakers","name":"扬声器 Realtek"}]})json");
 app.model.encodeckData=data;app.model.encodeckAudioData=audio;
 for(auto status:{L"not-found",L"invalid-path",L"multiple-instances",L"installed-not-running",L"original-no-cache"}){
  JsonObject idle; Put(idle,L"providerStatus",std::wstring(status));
  bool choose=std::wstring(status)!=L"installed-not-running"&&std::wstring(status)!=L"original-no-cache";
  expect(EncoAction(idle,50,134).first==(choose?L"encodeck-location":L"encodeck-connect"),"EncoDeck idle action mismatch");
  expect(EncoAction(idle,350,22).first==L"encodeck-open","EncoDeck header launch lost");
 }
 expect(EncoAction(data,50,134)==std::pair<std::wstring,int>{L"encodeck-mode",7},"Semantic mode lost explicit provider index");
 expect(EncoAction(data,320,134)==std::pair<std::wstring,int>{L"encodeck-mode",2},"Off action uses array index instead of identity");
 expect(EncoAction(data,145,134).first.empty(),"Disabled adaptive mode became actionable");
 expect(EncoAction(data,50,166)==std::pair<std::wstring,int>{L"encodeck-level",8},"Strength source index lost");
 expect(EncoAction(data,250,166).first.empty(),"Disabled strength became actionable");
 expect(EncoAudioTarget(data,audio)==L"owned-output","Matching headphone endpoint unavailable");
 auto unrelated=JsonObject::Parse(audio.Stringify());Put(unrelated,L"defaultDeviceId",L"speakers");Put(unrelated,L"defaultDeviceName",L"扬声器 Realtek");expect(EncoAudioTarget(data,unrelated).empty(),"Unrelated speakers bound to headphone volume");
 auto duplicate=JsonObject::Parse(audio.Stringify());duplicate.GetNamedArray(L"devices").Append(duplicate.GetNamedArray(L"devices").GetAt(0));expect(EncoAudioTarget(data,duplicate).empty(),"Ambiguous endpoint names became actionable");
 for(auto key:{L"headphones",L"battery",L"volume-x",L"volume-2",L"locate",L"circle-off",L"external-link",L"zap"})expect(NativeLucideAssets::Svg.contains(NativeLucide::Key(key)),"Enco icon missing from bundled Lucide assets");
 for(bool dark:{false,true})for(float dpi:{96.f,144.f,192.f,288.f})for(int state=0;state<4;state++){
  Preview70Theme::systemDark=dark;window.dpi=dpi;app.model.encodeckData=JsonObject::Parse(data.Stringify());app.model.encodeckAudioData=state==3?unrelated:audio;
  if(state==1){app.model.encodeckData.Insert(L"deviceConnected",JsonValue::CreateBooleanValue(false));app.model.encodeckData.Insert(L"controlReady",JsonValue::CreateBooleanValue(false));}
  if(state==2){app.model.encodeckData.Insert(L"deviceConnected",JsonValue::CreateBooleanValue(false));app.model.encodeckData.Insert(L"connecting",JsonValue::CreateBooleanValue(true));}
  AppearancePng(app.graphics,output+L"/enco-"+(dark?L"dark-":L"light-")+std::to_wstring(static_cast<int>(dpi))+L"-"+std::to_wstring(state)+L".png",376,184,dpi,[&](auto dc){window.PaintCard(dc,tile,{0,0,376,184},NativeCardRenderPurpose::Detached);});++images;
 }
 window.dpi=96;app.model.encodeckData=data;app.model.encodeckAudioData=audio;auto c=app.graphics.compositor;
 window.hwnd=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,L"STATIC",L"Owned Enco",WS_POPUP,-30000,-30000,640,480,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
 window.root=c.CreateContainerVisual();window.pageLayer=c.CreateContainerVisual();window.root.Children().InsertAtTop(window.pageLayer);window.desktop=c.CreateSpriteVisual();window.pageLayer.Children().InsertAtBottom(window.desktop);
 window.rootPixelWidth=640;window.rootPixelHeight=480;window.desktopStamp.valid=true;window.desktopSurface=app.graphics.composition.CreateDrawingSurface({640,480},Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,Windows::Graphics::DirectX::DirectXAlphaMode::Premultiplied);window.desktop.Brush(c.CreateSurfaceBrush(window.desktopSurface));
 {auto interop=window.desktopSurface.as<abiComposition::ICompositionDrawingSurfaceInterop>();com_ptr<ID2D1DeviceContext> dc;POINT off{};check_hresult(interop->BeginDraw(nullptr,__uuidof(ID2D1DeviceContext),dc.put_void(),&off));dc->Clear(D2D1::ColorF(0,0));check_hresult(interop->EndDraw());}
 SetWindowPos(window.hwnd,nullptr,-30000,-30000,640,480,SWP_NOACTIVATE|SWP_NOZORDER|SWP_SHOWWINDOW);window.SyncEncoSliders();
 expect(window.encoSliders.contains(tile.key),"Visible matched card did not acquire retained volume control");
 window.ChangeCardContent(tile,[&]{Put(app.model.encodeckData,L"noiseMode",L"Off");});expect(window.cardContentMotion.root&&window.cardContentMotion.kind==L"system.encodeck","Mode change did not reuse native foreground transition");
 expect(!window.encoSliders.at(tile.key).root.IsVisible(),"Live slider escaped the foreground transition");
 window.ResetCardContentMotion(true);expect(!window.cardContentMotion.root&&window.encoSliders.at(tile.key).root.IsVisible(),"Transition did not restore live controls");
 window.encoVolumeKey=tile.key;window.encoVolumeDevice=L"owned-output";app.model.encodeckAudioData=unrelated;window.SyncEncoSliders();expect(window.encoVolumeKey.empty()&&window.encoSliders.empty(),"Output switch retained a stale drag or volume control");
 app.model.encodeckAudioData=audio;window.SyncEncoSliders();window.sessionPaused=true;window.SyncEncoSliders();expect(window.encoSliders.empty(),"Paused card retained volume controls");window.sessionPaused=false;
 window.ClearEncoSliders();window.ResetCardContentMotion();window.desktop.Brush(nullptr);window.desktopSurface=nullptr;window.desktop=nullptr;window.pageLayer.Children().RemoveAll();window.root.Children().RemoveAll();window.pageLayer=nullptr;window.root=nullptr;DestroyWindow(window.hwnd);window.hwnd=nullptr;
 JsonObject report;report.Insert(L"allPass",JsonValue::CreateBooleanValue(true));Put(report,L"checks",checks);Put(report,L"images",images);std::ofstream(std::filesystem::path(output)/L"report.json")<<to_string(report.Stringify());return 0;
}
