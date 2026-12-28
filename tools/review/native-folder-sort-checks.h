#pragma once
// Owned hidden HWND and offscreen pixels only; never starts the desktop or
// sends Shell commands, real input, device actions or file operations.
inline int CheckFolderSortGeometry(std::wstring const &output){
    std::filesystem::create_directories(output);int checks=0,images=0;
    auto expect=[&](bool ok,char const *why){++checks;if(!ok){std::ofstream(std::filesystem::path(output)/L"failure.txt")<<checks<<" "<<why;throw std::runtime_error(why);}};
    for(int columns:{1,2,5,8})for(int count:{1,9,37,2000}){
        std::vector<NativeFolderGroup> groups;for(int at=0;at<count;){int size=std::min(7,count-at);groups.push_back({L"type:"+std::to_wstring(at),L"文档 "+std::to_wstring(at),at,size});at+=size;}
        NativeFolderGroupLayout layout;layout.Build({40,100,40+columns*90.f+(columns-1)*15,460},columns,count,groups);expect(layout.active&&layout.cells.size()==count,"Valid groups did not cover all members");
        for(int scroll=0;scroll<=layout.MaxScroll();scroll+=std::max(1,layout.MaxScroll()/9)){
            auto [first,last]=layout.Visible(scroll);int begin=count,end=0;
            for(int i=0;i<count;++i){auto r=layout.Bounds(i,scroll);if(r.bottom>layout.viewport.top&&r.top<layout.viewport.bottom){begin=std::min(begin,i);end=std::max(end,i+1);float x=(r.left+r.right)/2,y=std::clamp((r.top+r.bottom)/2,layout.viewport.top+.01f,layout.viewport.bottom-.01f);expect(layout.Hit(x,y,scroll)==i,"Paint-visible member hit a different file");}}
            if(begin==count)begin=end=0;
            expect(first==last?end==0:first==begin&&last==end,"Visible-range binary search diverged from actual rectangles");
            for(auto const &h:layout.headers){float y=(h.rect.top+h.rect.bottom)/2-layout.Offset(scroll);if(y>=layout.viewport.top&&y<layout.viewport.bottom)expect(layout.Hit(layout.viewport.left+5,y,scroll)==-1,"Group heading became a file target");}
        }
        for(int index:{0,count/2,count-1}){int scroll=layout.Reveal(index,layout.MaxScroll());auto r=layout.Bounds(index,scroll);expect(r.top>=layout.viewport.top-.01f&&r.bottom<=layout.viewport.bottom+.01f,"Keyboard focus could not reveal a full member");}
        auto invalid=groups;invalid[0].start=1;layout.Build(layout.viewport,columns,count,invalid);expect(!layout.active&&layout.cells.empty(),"Malformed group ranges retained stale geometry");
    }
    App app;app.graphics.Start();app.model.synthetic=true;app.model.preferences=JsonObject{};app.model.saverKnown=true;app.model.saverActive=false;
    auto decoded=app.model;auto packet=JsonObject::Parse(LR"({"session":"owned-sort","revision":9,"boards":[{"id":"parsed","placements":[],"tiles":[{"key":"folder:parsed","folderId":"parsed","folderSort":{"mode":"modified","lastMode":"type","descending":true,"groupBy":"type"},"folderGroups":[{"key":"type:doc","label":"文本文档","start":0,"count":2}],"items":[{"key":"item:one","name":"one"},{"key":"item:two","name":"two"}]}]}]})");decoded.Read(packet);
    auto const &parsed=decoded.boards[0].tiles[0];expect(parsed.folderSortMode==L"modified"&&parsed.folderSortLastMode==L"type"&&parsed.folderSortDescending&&parsed.folderGroups.size()==1&&parsed.folderGroups[0].count==2,"Actual model parser lost folder sorting/group ranges");
    auto malformed=packet.GetNamedArray(L"boards").GetAt(0).GetObject().GetNamedArray(L"tiles").GetAt(0).GetObject();auto badGroup=malformed.GetNamedArray(L"folderGroups").GetAt(0).GetObject();Put(badGroup,L"count",2.5);decoded.Read(packet);expect(decoded.boards[0].tiles[0].folderGroups.empty(),"Fractional wire ranges were accepted");
    Board board;board.id=L"owned-folder-sort";board.width=1100;board.height=860;board.originX=board.originY=20;board.stepX=board.stepY=100;
    Tile folder;folder.key=L"folder:sort";folder.folder=L"sort";folder.name=L"项目分类";folder.folderGroupBy=L"type";folder.folderSortMode=L"name";
    for(int i=0;i<37;++i){Tile item;item.key=L"item:"+std::to_wstring(i);item.name=L"测试文档 "+std::to_wstring(i)+L".txt";item.target=L"C:\\owned-folder-sort\\"+std::to_wstring(i)+L".txt";item.isFolder=i<3;folder.items.push_back(item);}
    folder.folderGroups={{L"type:folder",L"文件夹",0,3},{L"type:doc",L"文本文档",3,19},{L"type:other",L"其它文件",22,15}};board.tiles.push_back(folder);board.positions[folder.key]={0,0,2,2};app.model.boards.push_back(board);app.model.revision=1;
    Window window(app,board.id);auto &g=app.graphics;window.root=g.compositor.CreateContainerVisual();window.pageLayer=g.compositor.CreateContainerVisual();window.root.Children().InsertAtTop(window.pageLayer);window.desktop=g.compositor.CreateSpriteVisual();window.pageLayer.Children().InsertAtTop(window.desktop);window.folderMotion=g.compositor.CreateContainerVisual();window.root.Children().InsertAtTop(window.folderMotion);window.panel=g.compositor.CreateSpriteVisual();window.folderMotion.Children().InsertAtTop(window.panel);window.scrim=g.compositor.CreateSpriteVisual();window.root.Children().InsertAtBottom(window.scrim);
    window.hwnd=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_NOREDIRECTIONBITMAP,L"STATIC",L"Owned folder sorting geometry",WS_POPUP,-30000,-30000,1100,860,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);expect(window.hwnd&&!IsWindowVisible(window.hwnd),"Fixture window became visible");
    window.folderId=folder.folder;window.Layout();expect(window.GroupedFolder()&&window.folderGroupRevision==1,"Window layout did not adopt model groups");
    auto header=window.folderGroupLayout.headers.front().rect;float headerX=header.left+5,headerY=(header.top+header.bottom)/2;expect(window.Hit(headerX,headerY).empty()&&FolderHitIndex(window.contentRect,window.columns,0,37,headerX,headerY)==0,"Fixture did not distinguish grouped headers from legacy flat hit testing");
    for(bool close:{false,true}){NativeFolderMorph motion;expect(motion.Prepare(window,close)&&motion.bytes<=8*1024*1024,"Grouped morph failed or exceeded its existing surface budget");motion.Release(window);expect(motion.bytes==0&&motion.icons.empty(),"Grouped morph retained icon surfaces after release");}
    window.scrollRow=3;auto visible=window.FolderMemberVisibleRange(37);int target=visible.second-1;expect(target>0,"Drag fixture did not exercise a changed insertion slot");auto targetRect=window.FolderMemberBounds(target);JsonObject drag;JsonArray keys;keys.Append(Text(folder.items[0].key));drag.Insert(L"keys",keys);Put(drag,L"anchor",folder.items[0].key);Put(drag,L"grabX",(targetRect.right-targetRect.left)/2);Put(drag,L"grabY",(targetRect.bottom-targetRect.top)/2);
    float pointerX=(targetRect.left+targetRect.right)/2,pointerY=std::clamp((targetRect.top+targetRect.bottom)/2,window.contentRect.top+.01f,window.contentRect.bottom-.01f);expect(window.FolderDropIndex(drag,pointerX,pointerY)==target,"Grouped drag targeted the wrong flattened member");
    expect(window.PreviewFolderDrag(drag,pointerX,pointerY)&&window.GroupedFolder()&&(!window.folderAvoidance||window.folderAvoidance->bytes<=8*1024*1024),"Actual grouped drag preview lost its slots or surface bound");window.ResetFolderAvoidance();expect(!window.folderAvoidance&&!window.folderPreviewActive&&window.GroupedFolder(),"Cancelled drag lost the stored group view or retained surfaces");
    for(int scroll:{0,3,window.folderGroupLayout.MaxScroll()}){
        window.scrollRow=scroll;auto [first,last]=window.FolderMemberVisibleRange(37);expect(last-first<=30,"Group view requested icons outside its bounded viewport");
        for(int i=first;i<last;++i){auto r=window.Bounds(folder.items[i].key);expect(std::abs(r.top-window.folderGroupLayout.Bounds(i,scroll).top)<.01f,"Window bounds did not use common group geometry");float y=std::clamp((r.top+r.bottom)/2,window.contentRect.top+.01f,window.contentRect.bottom-.01f);expect(window.Hit((r.left+r.right)/2,y)==folder.items[i].key,"Window hit test used flat indexing");}
    }
    window.scrollRow=0;for(float dpi:{96.f,144.f,192.f})for(bool dark:{false,true}){
        window.dpi=dpi;Preview70Theme::systemDark=dark;float w=window.panelRect.right-window.panelRect.left,h=window.panelRect.bottom-window.panelRect.top;
        AppearancePng(g,(std::filesystem::path(output)/(L"groups-"+std::to_wstring(static_cast<int>(dpi))+(dark?L"-dark.png":L"-light.png"))).wstring(),w,h,dpi,[&](auto dc){window.PaintFolder(dc);});++images;
    }
    window.dpi=96;auto &live=app.model.boards[0].tiles[0];live.folderGroups={{L"date:today",L"今天",0,37}};live.folderGroupBy=L"modified";++app.model.revision;window.Layout();expect(window.folderGroupLayout.headers.size()==1&&window.folderGroupLayout.headers[0].group.label==L"今天","Same-count regroup retained stale headers");
    window.scrollRow=3;auto beforeDrag=window.FolderMemberBounds(22);window.folderPreviewActive=true;window.folderPreviewOrder.clear();for(auto const &item:folder.items)window.folderPreviewOrder.push_back(item.key);std::swap(window.folderPreviewOrder[0],window.folderPreviewOrder[22]);
    expect(window.GroupedFolder()&&window.FolderMemberBounds(22).top==beforeDrag.top&&window.Bounds(folder.items[0].key).top==beforeDrag.top,"Drag preview changed scrolling units or ignored grouped slots");window.folderPreviewActive=false;window.folderPreviewOrder.clear();
    live.folderGroups.clear();live.folderGroupBy=L"none";++app.model.revision;window.Layout();expect(!window.GroupedFolder()&&window.folderGroupLayout.cells.empty(),"Leaving grouped mode retained caches");
    for(int i=0;i<37;++i){auto expected=FolderCellBounds(window.contentRect,window.columns,window.scrollRow,i);expect(window.Bounds(folder.items[i].key).top==expected.top,"Ungrouped mode changed old row geometry");}
    HWND owned=window.hwnd;window.hwnd=nullptr;DestroyWindow(owned);expect(!IsWindow(owned),"Hidden fixture was not destroyed");
    JsonObject report;report.Insert(L"allPass",JsonValue::CreateBooleanValue(true));Put(report,L"checks",checks);Put(report,L"images",images);Put(report,L"scope",std::wstring(L"Pure grouped DIP geometry plus owned invisible HWND and synthetic D2D DPI images; no real input, file operations or desktop loading."));std::ofstream(std::filesystem::path(output)/L"report.json")<<to_string(report.Stringify());return 0;
}
