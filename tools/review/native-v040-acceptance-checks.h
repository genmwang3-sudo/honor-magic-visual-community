#pragma once
// Isolated Composition objects and offscreen rendering, never a second desktop.
inline int CheckV040Acceptance(std::wstring const &output){
    std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.synthetic=true;app.model.preferences=JsonObject{};
    int count=0,images=0;auto expect=[&](bool pass,char const *reason){if(!pass){std::ofstream failure(std::filesystem::path(output)/L"failure.txt");failure<<count<<" "<<reason;throw std::runtime_error(reason);}++count;};
    Board board;board.id=L"owned";board.pages={L"first",L"middle",L"last"};board.pageId=L"middle";app.model.boards.push_back(board);app.model.desktopRuntime=true;
    Window window(app,L"owned");auto &compositor=app.graphics.compositor;
    window.root=compositor.CreateContainerVisual();window.pageLayer=compositor.CreateContainerVisual();window.scrim=compositor.CreateSpriteVisual();
    window.root.Children().InsertAtBottom(window.pageLayer);window.root.Children().InsertAtTop(window.scrim);
    window.width=1000;window.height=700;
    {
        HWND host=CreateWindowExW(WS_EX_TOOLWINDOW,L"STATIC",L"",WS_POPUP,-30000,-30000,40,40,
            nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        if(!host)throw_last_error();
        struct OwnedHost {HWND hwnd;~OwnedHost(){DestroyWindow(hwnd);}} owned{host};
        window.hwnd=host;
        constexpr UINT focus=SWP_NOMOVE|SWP_NOSIZE;
        auto offer=[&](UINT flags){
            WINDOWPOS position{host,HWND_TOP,0,0,40,40,flags};
            window.Message(WM_WINDOWPOSCHANGING,0,reinterpret_cast<LPARAM>(&position));
            return position.flags;
        };
        expect(offer(focus)==focus,"Shell desktop activation retains its placement without a mouse origin");
        window.Message(WM_MOUSEACTIVATE,reinterpret_cast<WPARAM>(host),MAKELPARAM(HTCLIENT,WM_LBUTTONDOWN));
        expect(offer(focus)==(focus|SWP_NOZORDER),"mouse desktop focus keeps keyboard activation without raising its visual");
        expect(offer(focus)==focus,"consumed mouse activation cannot suppress a later Shell placement");
        for(UINT flag:{SWP_NOACTIVATE,SWP_SHOWWINDOW,SWP_HIDEWINDOW,SWP_FRAMECHANGED})
            expect(offer(focus|flag)==(focus|flag),"explicit desktop placement or visibility must keep its ordering");
        for(UINT flag:{SWP_NOMOVE,SWP_NOSIZE})
            expect(offer(flag)==flag,"desktop moves and resizes must keep their placement flags");
        app.model.desktopRuntime=false;
        expect(offer(focus)==focus,"ordinary windows still use normal activation ordering");
        app.model.desktopRuntime=true;
        window.hwnd=nullptr;
    }
    expect(window.AvailablePageEdge(-1)==-1&&window.AvailablePageEdge(1)==1,"middle page lost its neighbours");
    for(int edge:{-1,1}){
        app.model.boards[0].pageId=L"middle";
        window.pageEdge=edge;window.desktopStamp.valid=true;window.SyncPageCue();
        auto overlay=window.pageCue;
        auto bounds=window.PageCueBounds();
        auto card=compositor.CreateSpriteVisual();card.Size({106,48});card.Offset({bounds.left,bounds.top,0});
        card.Brush(compositor.CreateColorBrush({255,255,255,255}));window.pageLayer.Children().InsertAtTop(card);
        expect(overlay&&overlay.Parent()==window.root&&card.Parent()==window.pageLayer,
            "page button remains in the overlay above a card added at the same coordinates");
        auto current=window.pageLayer;
        auto incoming=compositor.CreateContainerVisual();window.root.Children().InsertAbove(incoming,current);window.pageLayer=incoming;
        auto hitX=(bounds.left+bounds.right)/2,hitY=(bounds.top+bounds.bottom)/2;
        auto before=app.nextId;
        expect(window.HitPageCue(hitX,hitY)&&window.ClickPage(hitX,hitY)&&app.nextId==before+1,
            "the visible page button dispatches navigation where a card overlaps");
        int pageIndex=-1,cueIndex=-1,scrimIndex=-1,index=0;
        for(auto const &visual:window.root.Children()){
            if(visual==incoming)pageIndex=index;
            if(visual==overlay)cueIndex=index;
            if(visual==window.scrim)scrimIndex=index;
            ++index;
        }
        expect(pageIndex>=0&&cueIndex>=0&&scrimIndex>=0&&(cueIndex-pageIndex)*(scrimIndex-cueIndex)>0&&
            overlay.Parent()==window.root&&window.pageCue==overlay&&window.pageCueSurface,
            "replacing the page scene leaves the button above both pages and below the folder scrim");
        window.root.Children().Remove(current);
        app.model.boards[0].pageId=edge<0?L"first":L"last";
        window.SyncPageCue(); // No mousemove follows the page snapshot.
        expect(window.pageEdge==0,"stale edge survives the page snapshot");
        expect(!window.pageBackdrop&&!window.pageCue&&!window.pageCueSurface&&window.pageCueBytes==0,
            "the page boundary releases the overlay and its glass");
        expect(window.desktopStamp.valid,"closing the edge button must not invalidate the desktop raster");
        expect(!window.ClickPage(edge<0?10.f:990.f,350.f),"terminal edge can still request a page");
        expect(window.AvailablePageEdge(-edge)==-edge,"opposite neighbour was accidentally removed");
    }
    app.model.boards[0].pageId=L"missing";expect(!window.AvailablePageEdge(-1)&&!window.AvailablePageEdge(1),"stale page id permits navigation");
    app.model.boards[0].pages={L"first"};app.model.boards[0].pageId=L"first";expect(!window.AvailablePageEdge(-1)&&!window.AvailablePageEdge(1),"single page retains an edge");
    app.model.boards[0]=board;window.folderId=L"open-folder";expect(!window.AvailablePageEdge(1),"page edge appears inside a folder");window.folderId.clear();
    for(RECT work:{RECT{0,42,1920,1040},RECT{-1920,-158,0,840},RECT{0,84,3840,2080}}){
        expect(NativeToolbarWindowCoversWorkArea(work,work,true),"maximized app does not restore normal toolbar material");
        expect(NativeToolbarWindowCoversWorkArea(work,work,false),"borderless work-area app ignored");
        RECT partial=work;partial.right-=100;expect(!NativeToolbarWindowCoversWorkArea(partial,work,false),"partial app disables transparent toolbar");
        RECT other=work;other.left-=work.right-work.left;other.right=work.left;expect(!NativeToolbarWindowCoversWorkArea(other,work,false),"other display changes this toolbar");
        expect(!NativeTrueFullscreen(work,work,true),"ordinary maximization now suppresses Dock");
    }
    NativeShell shell(app,false);NativeBar bar(app,shell,L"owned",false);app.model.preferences.Insert(L"transparentToolbar",JsonValue::CreateBooleanValue(true));
    bar.toolbarCoveredByApplication=false;expect(bar.TransparentToolbar(),"desktop transparency preference lost");
    bar.toolbarCoveredByApplication=true;expect(!bar.TransparentToolbar(),"covered toolbar remains transparent");
    bar.dock=true;expect(!bar.TransparentToolbar(),"toolbar setting leaks into Dock");
    std::vector<std::wstring> names={L"Concepts of Modern Physics 8th 中文翻译",L"系统主题与电源工具 - 混合 DPI 文件悬停信息",std::wstring(255,L'W'),std::wstring(255,L'测')};
    for(size_t sample=0;sample<names.size();++sample)for(float width:{160.f,317.5f,500.f}){
        std::wstring value=names[sample]+L"\n最后修改时间：2026/10/14 16:17:24";
        NativePopup popup(app);popup.kind=L"@magic/bar-tooltip";popup.packet=JsonObject{};JsonObject data;Put(data,L"text",value);popup.packet.Insert(L"data",data);
        popup.tooltipLayout.Build(app.graphics,value,width,false,false);popup.width=popup.tooltipLayout.width;popup.height=popup.tooltipLayout.height;
        DWRITE_TEXT_METRICS metrics{};check_hresult(popup.tooltipLayout.text->GetMetrics(&metrics));
        expect(popup.width<=width&&metrics.widthIncludingTrailingWhitespace<=popup.width-16+.01f,"final text width exceeds the tooltip");
        expect(popup.tooltipLayout.top+metrics.top+metrics.height<=popup.height-6+.01f,"wrapped text exceeds tooltip height");
        UINT32 lines=0;popup.tooltipLayout.text->GetLineMetrics(nullptr,0,&lines);std::vector<DWRITE_LINE_METRICS> lineMetrics(lines);check_hresult(popup.tooltipLayout.text->GetLineMetrics(lineMetrics.data(),lines,&lines));
        UINT32 length=0;for(auto const &line:lineMetrics){length+=line.length;expect(!line.isTrimmed,"filename or date was trimmed");}expect(length==value.size(),"not all characters fit in measured lines");
        float x=0,y=0;DWRITE_HIT_TEST_METRICS tail{};check_hresult(popup.tooltipLayout.text->HitTestTextPosition(static_cast<UINT32>(value.size()-1),false,&x,&y,&tail));
        expect(y+tail.height+popup.tooltipLayout.top<=popup.height-6+.01f,"last timestamp character is clipped");
        for(float dpi:{96.f,144.f,192.f,216.f})expect(std::ceil(popup.width*dpi/96)*std::ceil(popup.height*dpi/96)*4<8*1024*1024,"tooltip exceeds the surface budget");
        if(width==317.5f)for(bool dark:{false,true})for(float dpi:{96.f,192.f}){
            popup.dark=dark;popup.dpi=dpi;auto path=output+L"/tooltip-"+std::to_wstring(sample)+(dark?L"-dark-":L"-light-")+std::to_wstring(static_cast<int>(dpi))+L".png";
            AppearancePng(app.graphics,path,popup.width,popup.height,dpi,[&](auto c){popup.PaintPreview70(c);});++images;
        }
    }
    NativeTooltipLayout attachment;attachment.Build(app.graphics,L"图片附件\n最后修改时间：2026/11/04 22:00",300,false,true);
    expect(attachment.top==150&&attachment.width>=252&&attachment.height>150,"image preview overlaps tooltip text");
    NativeTooltipLayout single;single.Build(app.graphics,L"a very long application name",500,true,false);expect(single.height==32&&single.width<=144,"one-line bar tooltip grew unbounded");
    JsonObject report;Put(report,L"checks",static_cast<double>(count));Put(report,L"images",static_cast<double>(images));report.Insert(L"allPass",JsonValue::CreateBooleanValue(true));Put(report,L"scope",std::wstring(L"Owned Composition objects and offscreen DirectWrite rendering; no live desktop, fullscreen application, user files or Recycle Bin operations."));
    std::ofstream file(std::filesystem::path(output)/L"report.json");file<<to_string(report.Stringify());return 0;
}
