#pragma once
// Uses product drawing and UIA providers with owned model data only.
// No HWND, desktop takeover, input injection, live settings or user files.
inline int CheckGridSettings(std::wstring const &output)
{
    std::filesystem::create_directories(output);
    App app;app.graphics.Start();app.model.components=true;app.model.synthetic=true;app.model.desktopRuntime=true;
    Board board;board.id=L"grid-check";board.name=L"隔离图标设置";board.gridColumns=14;board.gridRows=9;
    Tile file;file.key=L"item:test";file.name=L"示例文件.txt";file.target=L"C:\\fixture\\test.txt";
    Tile folder;folder.key=L"folder:test";folder.name=L"应用";folder.folder=L"test";folder.items={file};
    board.tiles={file,folder};board.positions[file.key]={1,1,1,1};board.positions[folder.key]={3,1,2,2};app.model.boards={board};
    int checks=0;auto expect=[&](bool pass,char const *message){if(!pass)throw std::runtime_error(message);++checks;};
    expect(NativeGridCount::Parse(L"1")==1&&NativeGridCount::Parse(L"2147483647")==INT_MAX,"direct grid input rejected valid positive Int32");
    for(auto text:{L"",L"0",L"-1",L"1.5",L"2147483648",L"9999999999999",L"1x",L" 2"})expect(!NativeGridCount::Parse(text),"direct grid input accepted an invalid count");
    // Both menu placement and recovery extraction call this containing-cell
    // conversion. The right/lower screen margin can exceed Int32 before clamp.
    for(double dpi:{96.,144.,192.}){
        double scale=dpi/96.,step=1064./INT_MAX;
        expect(NativeDesktopPlacement::ContainingCell(1900*scale,dpi,428,step,INT_MAX)==INT_MAX-1,"right screen margin narrowed before clamp");
        expect(NativeDesktopPlacement::ContainingCell(1080*scale,dpi,8,step,INT_MAX)==INT_MAX-1,"bottom screen margin narrowed before clamp");
        expect(NativeDesktopPlacement::ContainingCell(-1900*scale,dpi,428,step,INT_MAX)==0,"left outside edge escaped grid");
        expect(NativeDesktopPlacement::ContainingCell(-1080*scale,dpi,8,step,INT_MAX)==0,"top outside edge escaped grid");
        expect(NativeDesktopPlacement::ContainingCell(INT_MAX,dpi,428,step,INT_MAX)==INT_MAX-1,"Int32 maximum client coordinate overflowed");
        expect(NativeDesktopPlacement::ContainingCell(INT_MIN,dpi,8,step,INT_MAX)==0,"Int32 minimum client coordinate overflowed");
        expect(NativeDesktopPlacement::ContainingCell((428+5.75*76)*scale,dpi,428,76,14)==5,"containing-cell floor changed to rounding");
        expect(NativeDesktopPlacement::ContainingCell(1900*scale,dpi,428,1064,1)==0,"one-cell screen edge escaped grid");
    }
    expect(NativeDesktopPlacement::Pointer::Slot(5.75,{},13)==6,"drag prediction lost nearest rounding");
    expect(NativeDesktopPlacement::Pointer::Slot(std::numeric_limits<double>::infinity(),{},INT_MAX-1)==INT_MAX-1,"infinite prediction escaped safe clamp");
    expect(NativeDesktopPlacement::Pointer::Slot(std::numeric_limits<double>::quiet_NaN(),{},INT_MAX-1)==0,"invalid prediction narrowed NaN");
    for(bool dark:{false,true})for(float density:{96.f,144.f,192.f})for(float width:{1120.f,480.f}){
        Preview70Theme::systemDark=dark;
        Window window(app,board.id);window.width=width;window.height=720;window.dpi=density;window.materialPreview=true;window.gridPreview=board;
        auto &b=*window.gridPreview;b.gridColumns=width<760?6:14;b.stepX=b.stepY=std::floor(std::min((width-48)/b.gridColumns,(720.f-16)/9));b.originX=(width-b.gridColumns*b.stepX)/2;b.originY=(720-9*b.stepY)/2;
        JsonObject draft;Put(draft,L"editId",std::wstring(L"fixture"));
        Put(draft,L"columns",b.gridColumns);Put(draft,L"rows",9);Put(draft,L"minColumns",6);Put(draft,L"minRows",6);Put(draft,L"maxColumns",24);Put(draft,L"maxRows",16);
        Put(draft,L"columnSide",std::wstring(L"split"));Put(draft,L"rowSide",std::wstring(L"split"));
        Put(draft,L"cell",b.stepX);Put(draft,L"icon",b.stepX*44/96);Put(draft,L"font",std::max(8.5f,b.stepX*12/96));
        Put(draft,L"workspaceWidth",width);Put(draft,L"workspaceHeight",720);Put(draft,L"paddingX",b.originX);Put(draft,L"paddingY",b.originY);
        Put(draft,L"usedColumns",5);Put(draft,L"usedRows",3);Put(draft,L"pageCount",3);Put(draft,L"scale",density/96);Put(draft,L"fillColumns",16);Put(draft,L"nextColumnCell",b.stepX-1);Put(draft,L"nextRowCell",b.stepX-2);
        draft.Insert(L"canCommit",JsonValue::CreateBooleanValue(true));window.gridEdit=draft;window.focusKey=L"grid:col-plus";
        auto compositor=app.graphics.compositor;
        window.root=compositor.CreateContainerVisual();window.gridLayer=compositor.CreateContainerVisual();
        window.root.Children().InsertAtTop(window.gridLayer);
        auto paint=[&](ID2D1DeviceContext *c){
            NativePaint p(c,app.graphics,dark);p.Fill({0,0,width,720},dark?D2D1::ColorF(0x202832):D2D1::ColorF(0xe6dacf),0);
            auto matrix=D2D1::Matrix3x2F::Scale(.9f,.9f,{width/2,360});
            c->SetTransform(matrix);window.PaintGridLines(c);
            int index=0;for(auto const &tile:board.tiles)window.PaintTile(c,tile,window.RootBounds(tile.key),index++);
            c->SetTransform(D2D1::Matrix3x2F::Identity());
            window.SyncGridChrome();
            // Paint the retained geometry in the PNG fixture; no real desktop
            // window or backdrop capture is needed to show the two modes.
            float units=96/density;
            for(auto const &chrome:window.gridChrome)if(chrome.layer){
                auto origin=chrome.layer.Offset();
                for(size_t i=0;i<chrome.shapes.size();++i)if(chrome.shapes[i]){
                    auto position=chrome.shapes[i].Offset(),size=chrome.shapes[i].Size();
                    auto color=chrome.brushes[i].Color();
                    p.Fill({(origin.x+position.x)*units,(origin.y+position.y)*units,
                        (origin.x+position.x+size.x)*units,(origin.y+position.y+size.y)*units},
                        D2D1::ColorF(color.R/255.f,color.G/255.f,color.B/255.f,color.A/255.f),
                        chrome.shapes[i].CornerRadius().x*units);
                }
            }
            window.PaintGridEditor(c,window.GridPanelBounds());
        };
        auto fileName=output+L"/grid-"+std::to_wstring(static_cast<int>(width))+(dark?L"-dark":L"-light")+L"-"+std::to_wstring(static_cast<int>(density))+L".png";
        AppearancePng(app.graphics,fileName,width,720,density,paint);
        expect(!window.gridControls.empty()&&window.gridControls.size()==window.gridButtons.size(),"grid UIA controls missing");
        auto bounds=window.gridPanel;
        expect(std::abs(bounds.left+bounds.right-width)<.01f&&std::abs(bounds.top+bounds.bottom-720)<.01f,
            "Grid pane is not centered in the viewport");
        window.gridSizingTab=true;
        AppearancePng(app.graphics,output+L"/bars-"+std::to_wstring(static_cast<int>(width))+(dark?L"-dark":L"-light")+L"-"+
            std::to_wstring(static_cast<int>(density))+L".png",width,720,density,paint);
        expect(window.gridPanel.left==bounds.left&&window.gridPanel.top==bounds.top&&window.gridPanel.right==bounds.right&&window.gridPanel.bottom==bounds.bottom,
            "Switching between grid tabs moved or resized the centered pane");
        expect(window.Find(L"grid:dock-hover-range")&&window.Find(L"grid:dock-mode-fixed")&&window.Find(L"grid:dock-mode-yield")&&
            !window.Find(L"grid:col-plus"),"Sizing tab did not expose its hover slider and two modes");
        if(width==1120&&density==96&&!dark){
            auto sizing=JsonObject::Parse(LR"({"toolbarPixels":40,"dockPixels":64,"dockHoverPercent":150})");
            window.gridEdit.Insert(L"barSizing",sizing);
            window.materialPreview=false;
            window.focusKey=L"grid:dock-mode-fixed";
            AppearancePng(app.graphics,output+L"/dock-fixed.png",width,720,density,paint);
            float fixedOffset=window.gridChrome[1].shapes[3].Offset().x;
            sizing.Insert(L"dockHoverYields",JsonValue::CreateBooleanValue(true));window.focusKey=L"grid:dock-mode-yield";
            AppearancePng(app.graphics,output+L"/dock-yield.png",width,720,density,paint);
            expect(std::abs(window.gridChrome[1].shapes[3].Offset().x-fixedOffset)>.5f,
                "The two preview modes produced the same neighbor placement");
            window.materialPreview=true;window.focusKey=L"grid:col-plus";
        }
        window.gridSizingTab=false;
        AppearancePng(app.graphics,fileName,width,720,density,paint);
        std::set<std::wstring> ids;
        for(auto const &[key,r]:window.gridButtons){
            expect(ids.insert(key).second,"grid control ID duplicated");
            expect(r.left>=0&&r.right<=width&&r.top>=0&&r.bottom<=720&&r.right>r.left,"grid button outside viewport");
            expect(window.Find(key)!=nullptr&&window.Bounds(key).left==r.left,"grid UIA bounds differ from hit region");
            expect(window.Hit((r.left+r.right)/2,(r.top+r.bottom)/2)==key,"grid button hit test differs from paint");
        }
        auto rect=[&](std::wstring const &id){return window.Bounds(id);};
        expect(std::abs(rect(L"grid:col-minus").left-rect(L"grid:col-side:split").left)<.01f&&std::abs(rect(L"grid:col-plus").right-rect(L"grid:col-side:right").right)<.01f,"Column stepper and segment are not aligned");
        expect(std::abs(rect(L"grid:row-minus").left-rect(L"grid:row-side:split").left)<.01f&&std::abs(rect(L"grid:row-plus").right-rect(L"grid:row-side:bottom").right)<.01f,"Row stepper and segment are not aligned");
        expect(window.gridPanel.right-window.gridPanel.left<=620.01f,"Grid editor did not narrow its layout");
        expect(!window.AcceptDrag(JsonObject{})&&!window.CanDrop(JsonObject{},0,0),"grid editing accepted file drag");
        auto r=window.RootBounds(file.key);expect(std::abs((r.right-r.left)-b.stepX*88/96)<.01f,"variable-cell selection region mismatch");
        auto keep=window.selected;window.Select(L"grid:col-plus");expect(window.selected==keep,"editor focus selected desktop items");
        window.gridBarHidden=true;AppearancePng(app.graphics,output+L"/hidden-"+std::to_wstring(static_cast<int>(width))+(dark?L"-dark":L"-light")+L"-"+std::to_wstring(static_cast<int>(density))+L".png",width,720,density,paint);
        expect(window.gridControls.empty()&&window.gridButtons.empty()&&window.gridEnabled.empty(),
            "Collapsed settings still exposed a caption or invisible buttons");
        window.gridBarHidden=false;window.gridEdit.Insert(L"canCommit",JsonValue::CreateBooleanValue(false));Put(window.gridEdit,L"warning",std::wstring(L"有 2 项超出网格，请增大行列或取消。"));Put(window.gridEdit,L"overflow",2);
        AppearancePng(app.graphics,output+L"/overflow-"+std::to_wstring(static_cast<int>(width))+(dark?L"-dark":L"-light")+L"-"+std::to_wstring(static_cast<int>(density))+L".png",width,720,density,paint);
        expect(window.Find(L"grid:done")&&!window.gridEnabled.contains(L"grid:done"),"overflow Done must remain exposed as disabled to UIA");
        // No mutation requests in these offline checks.
        window.gridEdit=nullptr;window.gridPreview.reset();window.gridControls.clear();window.gridButtons.clear();
    }
    for(int count:{129,1000000,INT_MAX}){
        Board wide=board;wide.gridColumns=count;wide.gridRows=count;
        wide.stepX=wide.stepY=static_cast<float>(704./count);wide.originX=(1120-count*wide.stepX)/2;wide.originY=(720-count*wide.stepY)/2;
        Window window(app,board.id);window.width=1120;window.height=720;window.dpi=96;window.materialPreview=true;window.gridPreview=wide;
        window.gridEdit=JsonObject::Parse(LR"({"columns":14,"rows":9,"workspaceWidth":1120,"workspaceHeight":720,"scale":1,"canCommit":true})");
        Put(window.gridEdit,L"columns",count);Put(window.gridEdit,L"rows",count);Put(window.gridEdit,L"cell",wide.stepX);
        auto begin=GetTickCount64();AppearancePng(app.graphics,output+L"/dense-"+std::to_wstring(count)+L".png",1120,720,96,[&](auto c){c->Clear(D2D1::ColorF(.2f,.3f,.4f));window.PaintGridLines(c);window.PaintGridEditor(c,window.GridPanelBounds());});
        expect(GetTickCount64()-begin<5000,"dense preview scales with grid area");
        expect(window.Find(L"grid:columns")&&window.Find(L"grid:rows"),"direct number-entry controls missing");
        expect(window.gridEnabled.contains(L"grid:col-plus")== (count<INT_MAX),"stepper does not stop at representable integer boundary");
        window.gridEdit=nullptr;window.gridPreview.reset();
    }
    std::ofstream receipt{std::filesystem::path(output+L"/native-grid-checks.json")};
    receipt<<"{\"allPass\":true,\"checks\":"<<checks<<",\"visibleWindowsCreated\":false,\"manualAcceptance\":false,\"extraRetainedSurfaces\":0}";
    return 0;
}
