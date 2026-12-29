#pragma once
// Synthetic model, offscreen PNGs and an owned hidden HWND. No desktop lease,
// bridge, file operations, settings, physical monitors or Explorer are touched.
inline int CheckDisplayRecovery(std::wstring const &output){
    std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.synthetic=true;app.model.preferences=JsonObject{};
    int count=0;auto expect=[&](bool ok,char const *reason){if(!ok)throw std::runtime_error(reason);++count;};
    auto fixture=JsonObject::Parse(LR"({"board":"offline","title":"副屏内容","subtitle":"2560 × 1440 · 已断开","revision":12,"offset":0,"next":-1,"total":120,"tabs":[{"id":"offline","name":"副屏 · 工作","count":120}],"screens":[{"id":"primary","label":"主屏","primary":true}],"boards":[{"id":"offline","name":"副屏","projection":{"originX":20,"originY":112,"stepX":96,"stepY":96},"placements":[],"tiles":[]}]})");
    auto tiles=fixture.GetNamedArray(L"boards").GetAt(0).GetObject().GetNamedArray(L"tiles");
    tiles.Append(JsonObject::Parse(LR"({"key":"folder:work","name":"工作文件夹","folderId":"work","items":[{"key":"item:one","name":"文档.docx","target":"C:\\owned\\example.docx"},{"key":"item:two","name":"文件夹","isFolder":true}]})"));
    tiles.Append(JsonObject::Parse(LR"({"key":"card:clock","name":"时钟","card":{"type":"system.clock","columns":4,"rows":2,"settings":{}}})"));
    tiles.Append(JsonObject::Parse(LR"({"key":"card:todo","name":"待办事项","card":{"type":"system.todo","columns":4,"rows":2,"settings":{"items":[{"text":"副屏断开仍可取出内容"}]}}})"));
    for(int i=0;i<117;++i){JsonObject tile;Put(tile,L"key",std::wstring(L"item:")+std::to_wstring(i));Put(tile,L"name",std::wstring(L"这是一份非常长的副屏文件名称用于检查中文与英文上下行完整显示 Long-file-name-")+std::to_wstring(i)+L".txt");Put(tile,L"target",std::wstring(L"C:\\owned\\file")+std::to_wstring(i));tiles.Append(tile);}
    for(float width:{360.f,718.f,1180.f})for(float dpi:{96.f,144.f,192.f,240.f}){
        NativeRecovery panel(app);panel.data=fixture;panel.view.Read(fixture);panel.width=width;panel.height=736;panel.dpi=dpi;panel.painter.boardId=L"offline";panel.painter.materialPreview=true;panel.Layout();
        expect(panel.rects.size()==120,"Compaction lost tiles");expect(panel.maxScroll>0,"Long panel failed to scroll");
        for(size_t i=0;i<panel.rects.size();++i){auto r=panel.rects[i];expect(r.left>=19&&r.right<=width-19&&r.bottom>r.top,"Tile escaped columns");for(size_t j=0;j<i;++j){auto q=panel.rects[j];expect(!(r.left<q.right&&r.right>q.left&&r.top<q.bottom&&r.bottom>q.top),"Mixed card/folder spans overlap");}}
        expect(panel.Hit(24,80)==-1&&panel.Hit(24,730)==-1,"Header/footer captured as file");expect(panel.Hit(panel.rects[0].left+5,panel.rects[0].top+5)==0,"Grid hit differs from paint position");
        panel.pressed=3;panel.dragging=true;panel.previewTarget=5;auto plan=panel.PreviewOrder();expect(plan[4]==panel.BoardView()->tiles[3].key&&plan[5]==panel.BoardView()->tiles[5].key,"Forward preview differs from insert-before transaction");
        panel.pressed=5;panel.previewTarget=3;plan=panel.PreviewOrder();expect(plan[3]==panel.BoardView()->tiles[5].key,"Backward preview differs from insertion");panel.dragging=false;panel.ResetAvoidance();panel.Layout();
        for(size_t i=3;i<panel.rects.size();++i){auto bounds=panel.painter.NameBounds(panel.BoardView()->tiles[i],panel.rects[i],true);expect(bounds.bottom-bounds.top>=16.8f,"Narrow panel lost a complete filename line");}
        auto top=panel.rects.back().top;panel.scroll=panel.maxScroll;panel.Layout();expect(panel.rects.back().top<top,"Scroll does not reveal later content");
        if(dpi==96){panel.scroll=0;panel.Layout();for(bool dark:{false,true}){Preview70Theme::systemDark=dark;panel.materialPreview=true;AppearancePng(app.graphics,output+L"/recovery-"+std::to_wstring(static_cast<int>(width))+(dark?L"-dark.png":L"-light.png"),width,736,dpi,[&](ID2D1DeviceContext *c){NativePaint p(c,app.graphics,dark);p.Fill({0,0,width,736},D2D1::ColorF(dark?0x463e42:0xb49c87),0);panel.Paint(c);});expect(app.model.overlay==nullptr,"Temporary board overlay leaked outside paint");}}
        expect(!panel.hwnd&&!panel.surface&&panel.icons.bytes==0,"Offscreen layout initialized a resident window/surface");
    }
    Preview70Theme::systemDark=false;
    // Repeat actual Composition surface allocation/release without showing a window.
    for(int round=0;round<6;++round){NativeRecovery panel(app);panel.data=fixture;panel.view.Read(fixture);panel.painter.boardId=L"offline";panel.painter.materialPreview=true;panel.width=718;panel.height=736;panel.Layout();
        panel.hwnd=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOREDIRECTIONBITMAP,L"STATIC",L"Owned recovery surface",WS_POPUP,-30000,-30000,718,736,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);expect(panel.hwnd!=nullptr,"Owned hidden HWND missing");
        check_hresult(app.graphics.compositor.as<abiComposition::Desktop::ICompositorDesktopInterop>()->CreateDesktopWindowTarget(panel.hwnd,FALSE,reinterpret_cast<abiComposition::Desktop::IDesktopWindowTarget**>(put_abi(panel.target))));
        panel.root=app.graphics.compositor.CreateContainerVisual();panel.visual=app.graphics.compositor.CreateSpriteVisual();panel.root.Children().InsertAtTop(panel.visual);panel.root.Size({718,736});panel.visual.Size({718,736});panel.target.Root(panel.root);panel.Draw();
        expect(panel.surface&&panel.surfaceBytes==718*736*4&&panel.surfaceBytes<=24*1024*1024,"Surface accounting or bound incorrect");auto hwnd=panel.hwnd;panel.pending.insert(L"pending");panel.attempted.insert(L"attempted");panel.Close(false,true);
        expect(!IsWindow(hwnd)&&!panel.hwnd&&!panel.target&&!panel.root&&!panel.visual&&!panel.surface&&panel.surfaceBytes==0&&panel.icons.values.empty()&&panel.icons.bytes==0&&panel.painter.icons.empty()&&panel.pending.empty()&&panel.attempted.empty()&&panel.view.boards.empty(),"Closed panel retained a surface, cache or board");
        expect(!panel.glassSheet.root&&!panel.avoidanceLayer&&panel.avoidance.empty()&&panel.avoidanceBytes==0&&!panel.opening,"Closed panel retained new material/motion resources");
        expect(!NativeGlassStates().contains(hwnd),"Closed panel retained glass state");
    }
    {NativeRecovery panel(app);panel.data=fixture;panel.view.Read(fixture);panel.width=718;panel.height=736;panel.dpi=96;panel.painter.boardId=L"offline";panel.painter.materialPreview=true;panel.Layout();
     panel.hwnd=CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP,L"STATIC",L"Owned avoidance",WS_POPUP,-30000,-30000,718,736,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
     panel.root=app.graphics.compositor.CreateContainerVisual();panel.root.Size({718,736});panel.visual=app.graphics.compositor.CreateSpriteVisual();panel.root.Children().InsertAtTop(panel.visual);panel.visual.Size({718,736});panel.Draw();
     expect(panel.glassSheet.root&&panel.glassSheet.bytes<=32*1024*1024,"Recovery material did not bind the large native glass sheet");
     panel.dragging=true;panel.pressed=3;auto r=panel.rects[5];panel.PreviewDrag((r.left+r.right)/2,(r.top+r.bottom)/2);expect(panel.previewTarget==5,"Frozen drag target not retained");
     if(NativeMotion(app.model,true))expect(!panel.avoidance.empty()&&panel.avoidanceBytes<=8*1024*1024&&panel.avoidanceLayer.Clip(),"Avoidance lacks bounded clipped native visuals");
     panel.ResetAvoidance();panel.dragging=false;panel.width=1180;panel.dpi=192;panel.Layout();panel.surface=nullptr;panel.surfaceBytes=0;panel.root.Size({2360,1472});panel.visual.Size({2360,1472});panel.Draw();expect(panel.glassSheet.root&&panel.glassSheet.bytes>8*1024*1024&&panel.glassSheet.bytes<=32*1024*1024,"Large high-DPI panel fell back to opaque material");
     panel.BeginOpening();if(NativeMotion(app.model)){expect(panel.opening&&panel.root.CenterPoint().x==1180&&panel.root.CenterPoint().y==1472&&panel.root.TryGetAnimationController(L"Scale"),"Recovery does not use the bottom-center editor spring");}panel.FinishOpening();panel.Close(false,true);expect(!panel.avoidanceBytes&&!panel.glassSheet.bytes,"Drag close retained surfaces");}
    std::ofstream report{std::filesystem::path(output+L"/checks.json")};report<<"{\"allPass\":true,\"checks\":"<<count<<",\"formalDesktopLoaded\":false,\"realHotplugPerformed\":false,\"closeCycles\":6,\"closedSurfaceBytes\":0,\"closedIconBytes\":0}";return 0;
}
