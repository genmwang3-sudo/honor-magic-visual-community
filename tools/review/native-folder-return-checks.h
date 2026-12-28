#pragma once
#include "native-drag-layer-checks.h"
inline int CheckFolderDragReturn(std::wstring const &output){
    if(CheckDragPredictionLayers(output+L"/drag-layers")!=0)return 1;
    std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.synthetic=true;app.model.desktopRuntime=true;app.model.session=L"owned-drag";app.model.revision=1;app.model.preferences=JsonObject{};app.model.cardData=JsonObject{};int checks=0;size_t peak=0;
    std::string currentCase;
    auto expect=[&](bool ok,char const *message){if(!ok){std::ofstream f{std::filesystem::path(output+L"/failure.txt")};f<<checks<<" "<<message<<" "<<currentCase;throw std::runtime_error(message);}++checks;};
    app.relay=CreateWindowExW(0,L"STATIC",L"Owned folder relay",0,0,0,0,0,HWND_MESSAGE,nullptr,GetModuleHandleW(nullptr),nullptr);
    expect(NativeFolderMorph::Duration==200,"Folder duration diverged from the mobile reference");
    for(auto coverType:{L"",L"grid-3x3",L"row-3",L"app-drawer"})for(float dpi:{96.f,144.f,192.f,288.f})for(bool saver:{false,true})for(auto route:{L"same",L"other",L"desktop",L"physical",L"leave",L"direct"}){
        currentCase="cover="+winrt::to_string(coverType)+" dpi="+std::to_string(dpi)+" saver="+std::to_string(saver)+" route="+winrt::to_string(route);
        app.model.saverKnown=true;app.model.saverActive=saver;float unit=dpi/96;auto c=app.graphics.compositor;
        Board board;board.id=L"owned-board";board.pageId=L"owned-page";board.gridColumns=12;board.gridRows=8;board.stepX=board.stepY=96;board.originX=board.originY=0;
        int coverRows=std::wstring(coverType)==L"row-3"?1:2;Tile folder;folder.coverLayout=coverType;folder.key=L"folder:source";folder.folder=L"source";folder.name=L"Source";
        for(int i=0;i<6;++i){Tile item;item.key=L"item:"+std::to_wstring(i);item.name=L"Owned item";item.target=L"C:/Owned/item-"+std::to_wstring(i)+L".txt";folder.items.push_back(item);}
        Tile other;other.coverLayout=coverType;other.key=L"folder:other";other.folder=L"other";other.sourceDirectory=L"C:/Owned/Real Folder";Tile physical;physical.key=L"item:physical";physical.isFolder=true;
        board.tiles={folder,other,physical};board.positions={{folder.key,{1,1,2,coverRows}},{other.key,{6,1,2,coverRows}},{physical.key,{8,4,1,1}}};app.model.boards={board};
        auto owned=std::make_unique<Window>(app,board.id);auto &w=*owned;app.windows.push_back(std::move(owned));w.dpi=dpi;w.width=1100;w.height=720;w.folderId=L"source";w.folderLayoutCount=6;w.columns=5;w.panelRect={300,220,860,640};w.contentRect={324,284,836,616};w.everShown=true;w.dragging=true;w.dragKeys={L"item:0"};w.selected=w.dragKeys;
        w.root=c.CreateContainerVisual();w.pageLayer=c.CreateContainerVisual();w.root.Children().InsertAtTop(w.pageLayer);w.desktop=c.CreateSpriteVisual();w.pageLayer.Children().InsertAtTop(w.desktop);w.folderMotion=c.CreateContainerVisual();w.root.Children().InsertAtTop(w.folderMotion);w.panel=c.CreateSpriteVisual();w.panel.Size({560*unit,420*unit});w.folderMotion.Children().InsertAtTop(w.panel);w.scrim=c.CreateSpriteVisual();w.root.Children().InsertAtBottom(w.scrim);
        w.hwnd=CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP,L"STATIC",L"Owned hidden folder",WS_POPUP,0,0,static_cast<int>(1100*unit),static_cast<int>(720*unit),nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);w.providerState->hwnd=w.hwnd;SetWindowLongPtrW(w.hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&w));
        expect(w.hwnd&&!IsWindowVisible(w.hwnd),"Folder test created a visible desktop");
        auto sourceCover=w.CoverLayout(folder,w.RootBounds(folder.key)).bounds,otherCover=w.CoverLayout(other,w.RootBounds(other.key)).bounds;float sourceX=(sourceCover.left+sourceCover.right)/2,sourceY=(sourceCover.top+sourceCover.bottom)/2,otherX=(otherCover.left+otherCover.right)/2,otherY=(otherCover.top+otherCover.bottom)/2;
        JsonObject drag=JsonObject::Parse(LR"owned({"session":"owned-drag","revision":1,"board":"owned-board","page":"owned-page","folder":"source","anchor":"item:0","keys":["item:0"],"grabX":20,"grabY":20})owned");
        expect(w.FolderDropOpen()&&w.DropFolder(drag,400,350)==L"source","Expanded folder routing changed");
        expect(w.ExternalDropFolder(400,350)==L"source"&&!w.ExternalDropFolder(450,230),
            "Explorer targeting did not distinguish the open folder body from its header");
        POINT inside{static_cast<LONG>(400*unit),static_cast<LONG>(350*unit)};ClientToScreen(w.hwnd,&inside);DWORD effect=DROPEFFECT_MOVE|DROPEFFECT_COPY;
        com_ptr<TrialData> data;data.attach(new TrialData(drag,{}));com_ptr<TrialDrop> drop;drop.attach(new TrialDrop(w.providerState));drop->DragEnter(data.get(),MK_LBUTTON,{inside.x,inside.y},&effect);
        if(std::wstring(route)==L"leave")drop->DragLeave();
        else if(std::wstring(route)==L"direct"){POINT target{static_cast<LONG>(sourceX*unit),static_cast<LONG>(sourceY*unit)};ClientToScreen(w.hwnd,&target);w.Drop(drag,{target.x,target.y},&effect,MK_CONTROL);}
        else w.DragPreview(true);
        bool animated=NativeMotion(app.model,true);auto motion=w.folderMorph;int generation=w.animationGeneration;
        expect(!w.FolderDropOpen(),"Closing folder still captures expanded panel drops");
        if(animated){expect(w.closing&&motion&&w.batch&&w.folderMotion.IsVisible(),"Drag-out hid the folder instead of shrinking it");peak=std::max(peak,motion->bytes);expect(std::abs(motion->cover.left-sourceCover.left)<.001f&&std::abs(motion->cover.top-sourceCover.top)<.001f,"Shrink target lost original folder position");expect(motion->frame.clip.TryGetAnimationController(L"Size")&&w.folderMotion.TryGetAnimationController(L"Offset"),"Drag-out morph is missing");}
        else expect(w.folderId.empty()&&!w.folderMorph&&!w.folderMotion.IsVisible(),"Saver retained animated drag-out resources");
        if(motion)expect(std::none_of(motion->icons.begin(),motion->icons.end(),[](auto const &icon){return icon.key==L"item:0";}),
            "Closing folder redrew the icon that already follows the pointer");
        w.DragPreview(false);w.DragPreview(true);expect(w.animationGeneration==generation&&w.folderMorph==motion,"Pointer reentry restarted shrink");
        expect(w.CanDrop(drag,sourceX,sourceY)&&w.DropTarget(sourceX,sourceY)->key==folder.key&&w.DropFolder(drag,sourceX,sourceY)==L"source","Cannot drop back on source cover while closing");
        expect(w.CanDrop(drag,otherX,otherY)&&w.DropFolder(drag,otherX,otherY)==L"other","Other folder cover rejected dragged file");expect(w.DropFolder(drag,450,400).empty(),"Old expanded panel still acts as destination");
        expect(w.ExternalDropFolder(otherX,otherY)==L"other","A collapsed Windows folder did not receive external files");
        expect(w.ExternalDropFolder(sourceX,sourceY)==L"source","A collapsed virtual folder lost its explicit import scope");
        if(std::wstring(route)!=L"leave"){
            float x=std::wstring(route)==L"same"?sourceX:std::wstring(route)==L"other"?otherX:std::wstring(route)==L"physical"?810.f:450.f,y=std::wstring(route)==L"physical"?420.f:std::wstring(route)==L"desktop"?400.f:std::wstring(route)==L"other"?otherY:sourceY;
            POINT target{static_cast<LONG>(x*unit),static_cast<LONG>(y*unit)};ClientToScreen(w.hwnd,&target);if(std::wstring(route)!=L"direct"){effect=DROPEFFECT_MOVE;drop->DragOver(MK_LBUTTON,{target.x,target.y},&effect);expect(effect==DROPEFFECT_MOVE,"OLE cursor rejected a valid collapsed destination");drop->Drop(data.get(),MK_CONTROL,{target.x,target.y},&effect);}DWORD expectedEffect=(std::wstring(route)==L"same"||std::wstring(route)==L"direct"||std::wstring(route)==L"other")?DROPEFFECT_COPY:DROPEFFECT_MOVE;currentCase+=" effect="+std::to_string(effect)+" expected="+std::to_string(expectedEffect)+" outgoing="+std::to_string(app.pipe.outgoing.size());expect(effect==expectedEffect&&!app.pipe.outgoing.empty(),"Drop did not dispatch its modifier-selected effect");
            auto request=JsonObject::Parse(winrt::to_hstring(app.pipe.outgoing.back()));auto expected=(std::wstring(route)==L"same"||std::wstring(route)==L"direct")?L"source":std::wstring(route)==L"other"?L"other":L"";
            expect(Str(request,L"op")==std::wstring(std::wstring(route)==L"physical"?L"physical-drop":L"move")&&Str(request,L"destinationFolder")==expected&&Bool(request,L"control")&&!Bool(request,L"shift"),"Drop lost its folder or the OLE modifier keys");
            if(dpi==96&&!saver&&std::wstring(route)==L"other"){
                expect(w.pendingDragKeys.contains(L"item:0"),"Source icon was not hidden before file reply");
                auto firstId=app.nextId;auto first=std::move(app.callbacks.at(firstId));app.callbacks.erase(firstId);
                auto secondDrag=JsonObject::Parse(drag.Stringify());JsonArray keys;keys.Append(Text(std::wstring(L"item:1")));secondDrag.Insert(L"keys",keys);Put(secondDrag,L"anchor",std::wstring(L"item:1"));
                JsonObject secondRequest;Put(secondRequest,L"op",std::wstring(L"move"));w.CommitDrop(secondRequest,secondDrag,false);
                auto secondId=app.nextId;auto second=std::move(app.callbacks.at(secondId));app.callbacks.erase(secondId);
                first(JsonObject::Parse(L"{\"ok\":false}"));
                expect(!w.pendingDragKeys.contains(L"item:0")&&w.pendingDragKeys.contains(L"item:1"),"First failed reply revealed a later pending icon");
                expect(app.model.boards[0].tiles[0].items[0].key==L"item:0","Failure fabricated a source move");
                second(JsonObject::Parse(L"{\"ok\":false}"));expect(w.pendingDragKeys.empty(),"Failed replies did not restore both source icons");
                // Keep the existing common success/morph checks below active.
                w.CommitDrop(request,drag,false);
            }
            if(animated&&std::wstring(route)==L"desktop"){app.model.boards[0].tiles[0].items.erase(app.model.boards[0].tiles[0].items.begin());w.Apply();expect(w.closing&&w.folderMorph==motion&&w.animationGeneration==generation,"Early model reply reset the shrink layout");}
            auto callback=std::move(app.callbacks.at(app.nextId));app.callbacks.erase(app.nextId);callback(JsonObject::Parse(L"{\"ok\":true}"));expect(!animated||w.closing&&w.folderMorph==motion&&w.animationGeneration==generation,"Fast successful drop cut off shrink");
        }
        w.dragging=false;w.DragPreview(false);if(animated){w.AnimationDone(generation-1);expect(w.folderMorph==motion,"Stale completion settled active shrink");w.AnimationDone(generation);}
        expect(w.folderId.empty()&&!w.folderMorph&&!w.batch&&!w.folderMotion.IsVisible()&&!w.folderPreviewActive,"Shrink or cancellation retained expanded state");expect(w.CanDrop(drag,sourceX,sourceY)&&w.DropFolder(drag,sourceX,sourceY)==L"source","Source cover stopped accepting drops after shrink");
        w.providerState->alive=false;SetWindowLongPtrW(w.hwnd,GWLP_USERDATA,0);DestroyWindow(w.hwnd);w.hwnd=nullptr;app.windows.clear();app.callbacks.clear();app.pipe.outgoing.clear();
    }
    DestroyWindow(app.relay);app.relay=nullptr;std::ofstream report{std::filesystem::path(output+L"/checks.json")};report<<"{\"allPass\":true,\"checks\":"<<checks<<",\"folderDurationMs\":200,\"peakFolderIconBytes\":"<<peak<<",\"visibleWindowsCreated\":false,\"connectedAdapter\":false,\"realFileOperations\":false}";return 0;
}
