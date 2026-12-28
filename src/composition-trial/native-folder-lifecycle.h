#pragma once

inline uint64_t App::PrepareFolderDissolve(Window &window,Tile const &tile){
    CancelCardLifecycle();if(cardLifecycle)return 0;auto board=model.Find(window.boardId);
    if(!board||!relay||!window.hwnd||tile.folder.empty()||tile.hasSourceShortcut||!window.folderId.empty()||
       window.GridEditing()||!window.IsOnscreen(tile.key)||window.DragSourceHidden(tile.key)||window.FolderResizeOwns(tile.key)||
       window.folderStyleScene||!NativeMotion(model)||NativeLowPower(model)||tile.items.size()>NativeCardLifecycle::SourceMemberLimit)return 0;
    try{
        auto scene=std::make_unique<NativeCardLifecycle>(*this);scene->dissolve=true;scene->generation=++cardLifecycleGeneration;
        scene->board=window.boardId;scene->page=board->pageId;scene->workspace=model.workspaceVersion;scene->destination=window.providerState;scene->destinationDpi=window.dpi;
        scene->key=tile.key;scene->folderId=tile.folder;scene->physicalFolder=!tile.sourceDirectory.empty();
        scene->sourceFolder=tile;
        scene->gridX=board->originX;scene->gridY=board->originY;scene->stepX=board->stepX;scene->stepY=board->stepY;
        auto allocated=window.RootBounds(tile.key);auto cover=window.CoverLayout(tile,allocated);float unit=window.dpi/96;
        if(auto backdrop=window.cardBackdrops.find(tile.key);backdrop!=window.cardBackdrops.end()){
            scene->folderGlass=backdrop->second.Brush();scene->folderGlassRadius=cover.radius*unit;
            scene->folderGlassBody={(cover.bounds.left-allocated.left)*unit,(cover.bounds.top-allocated.top)*unit,(cover.bounds.right-allocated.left)*unit,(cover.bounds.bottom-allocated.top)*unit};
        }
        scene->from=NativeCardLifecycle::Screen(window.hwnd,allocated,window.dpi);
        scene->source=scene->Capture(window,tile,allocated,window.dpi,NativeCardRenderPurpose::Detached);
        for(size_t index=0;index<tile.items.size();++index){
            auto const &member=tile.items[index];if(member.key.empty()||member.key.size()>256)return 0;
            D2D1_RECT_F origin;
            if(cover.Visible(static_cast<int>(index),static_cast<int>(tile.items.size())))origin=cover.Item(static_cast<int>(index),static_cast<int>(tile.items.size()));
            else{float x=(cover.bounds.left+cover.bounds.right)/2,y=(cover.bounds.top+cover.bounds.bottom)/2,half=std::min(26.f*window.RootUnit(),cover.tile/2);origin={x-half,y-half,x+half,y+half};}
            scene->releaseOrigins.try_emplace(member.key,NativeCardLifecycle::Screen(window.hwnd,origin,window.dpi));
        }
        for(auto const &root:board->tiles)if(scene->releaseOrigins.contains(root.key))scene->alreadyOnDesktop.insert(root.key);
        scene->request=nextId+1;auto generation=scene->generation;
        if(cardLifecycle||generation!=cardLifecycleGeneration)return 0;
        scene->deadline=GetTickCount64()+NativeCardLifecycle::FolderReplyBudgetMs;cardLifecycle=std::move(scene);
        if(!SetTimer(relay,CardLifecycleTimer,NativeCardLifecycle::FolderReplyBudgetMs,nullptr)){CancelCardLifecycle();return 0;}return generation;
    }catch(...){CancelCardLifecycle();return 0;}
}

inline bool NativeCardLifecycle::PendingFolderCurrent(Window &window)const{
    auto tile=window.Find(key);auto boardState=app.model.Find(board);if(!tile||!boardState)return false;
    auto current=Screen(window.hwnd,window.RootBounds(key),window.dpi);
    if(std::abs(current.left-from.left)>.5f||std::abs(current.top-from.top)>.5f||std::abs(current.right-from.right)>.5f||std::abs(current.bottom-from.bottom)>.5f||
       boardState->originX!=gridX||boardState->originY!=gridY||boardState->stepX!=stepX||boardState->stepY!=stepY)return false;
    if(sourceObservedRevision==app.model.revision)return true;
    auto const &previous=sourceFolder;
    if(tile->folder!=previous.folder||tile->name!=previous.name||tile->coverLayout!=previous.coverLayout||tile->sourceDirectory!=previous.sourceDirectory||
       tile->hasSourceShortcut!=previous.hasSourceShortcut||tile->showItemCount!=previous.showItemCount||tile->showFolderName!=previous.showFolderName||tile->items.size()!=previous.items.size())return false;
    for(size_t i=0;i<tile->items.size();++i){auto const &a=tile->items[i],&b=previous.items[i];
        if(a.key!=b.key||a.name!=b.name||a.target!=b.target||a.iconExecutable!=b.iconExecutable||a.isFolder!=b.isFolder||a.isVirtual!=b.isVirtual)return false;
    }
    sourceObservedRevision=app.model.revision;return true;
}

inline bool NativeCardLifecycle::StageFolderRelease(JsonObject const &snapshot,JsonObject const &result){
    if(!dissolve||Bool(result,L"cancelled")||Str(result,L"folderId")!=folderId||physicalFolder&&Str(result,L"physicalOperation")!=L"dissolve")return false;
    constructing=true;struct FinishStage{NativeCardLifecycle &scene;~FinishStage(){scene.constructing=false;}}finish{*this};
    auto window=Live(destination);if(!window)return false;
    Model finalModel;finalModel.Read(snapshot);auto finalBoard=finalModel.Find(board);
    if(!finalBoard||finalBoard->pageId!=page||finalModel.workspaceVersion!=workspace||
       finalBoard->originX!=gridX||finalBoard->originY!=gridY||finalBoard->stepX!=stepX||finalBoard->stepY!=stepY||
       std::any_of(finalBoard->tiles.begin(),finalBoard->tiles.end(),[&](auto const &tile){return tile.key==key||tile.folder==folderId;}))return false;
    auto values=result.TryLookup(L"releasedItems");if(!values||values.ValueType()!=JsonValueType::Array)return false;
    auto mappings=values.GetArray();if(mappings.Size()>SourceMemberLimit)return false;
    std::map<std::wstring,Tile const*> targets;for(auto const &tile:finalBoard->tiles)targets.emplace(tile.key,&tile);
    std::set<std::wstring> sources,seen;
    for(auto const &value:mappings){
        if(value.ValueType()!=JsonValueType::Object)return false;auto mapping=value.GetObject();auto before=Str(mapping,L"sourceKey"),after=Str(mapping,L"destinationKey");
        if(before.empty()||after.empty()||before.size()>256||after.size()>256||!sources.insert(before).second||!seen.insert(after).second)return false;
        auto origin=releaseOrigins.find(before);auto placement=finalBoard->positions.find(after);auto tile=targets.find(after);
        if(origin==releaseOrigins.end()||alreadyOnDesktop.contains(before)||alreadyOnDesktop.contains(after)||placement==finalBoard->positions.end()||tile==targets.end()||tile->second->card||!tile->second->folder.empty())continue;
        auto rect=NativeDesktopPlacement::Cell(*finalBoard,placement->second);
        if(rect.right<=0||rect.bottom<=0||rect.left>=window->width||rect.top>=window->height||released.size()>=ReleaseLimit)continue;
        if(after!=before&&!window->icons.contains(after)){
            auto icon=window->icons.extract(before);if(!icon.empty()){icon.key()=after;window->icons.insert(std::move(icon));}
        }
        // Detached labels resolve their logical origin through Model::Find.
        // Use the authoritative destination board during this paint so ink
        // sampling and any shared geometry agree with the restored surface.
        struct Restore{Model &model;Board *previous;~Restore(){model.overlay=previous;}}restore{app.model,app.model.overlay};app.model.overlay=finalBoard;
        auto image=Capture(*window,*tile->second,rect,window->dpi,NativeCardRenderPurpose::Detached);
        released.push_back({after,origin->second,Screen(window->hwnd,rect,window->dpi),std::move(image)});
    }
    if(cancelRequested||Live(destination)!=window)return false;
    // Hide only members with a fully captured, budget-checked visual. Unknown,
    // off-page, already-visible and over-count members keep normal rendering.
    for(auto const &member:released)window->folderLifecycleHidden.insert(member.key);
    window->desktopStamp.valid=false;return true;
}

inline bool NativeCardLifecycle::ReleasedMembersCurrent(Window &window)const{
    for(auto const &member:released){
        if(!window.Find(member.key))return false;auto current=Screen(window.hwnd,window.RootBounds(member.key),window.dpi);
        if(std::abs(current.left-member.to.left)>.5f||std::abs(current.top-member.to.top)>.5f||std::abs(current.right-member.to.right)>.5f||std::abs(current.bottom-member.to.bottom)>.5f)return false;
    }
    return true;
}

inline void NativeCardLifecycle::AddReleasedMembers(RECT const &host){
    auto c=app.graphics.compositor;
    for(auto const &member:released){
        auto motion=c.CreateContainerVisual();motion.Size(member.image.body);root.Children().InsertAtTop(motion);
        auto sprite=c.CreateSpriteVisual();sprite.Size(member.image.pixels);sprite.Offset({-member.image.pad,-member.image.pad,0});sprite.Brush(c.CreateSurfaceBrush(member.image.surface));motion.Children().InsertAtTop(sprite);
        float2 origin{member.from.left-host.left,member.from.top-host.top},end{member.to.left-host.left,member.to.top-host.top};
        NativeDropAnimation::Settle(c,motion,origin,end,{});
        motion.Scale({Width(member.from)/member.image.body.x,Height(member.from)/member.image.body.y,1});
        NativeInteractionMotion::Vector(c,motion,L"Scale",{1,1,1},NativeDesktopPlacement::SettleMs);
        motion.Opacity(0);NativeInteractionMotion::Opacity(c,motion,1,NativeDesktopPlacement::FadeMs);
    }
}
