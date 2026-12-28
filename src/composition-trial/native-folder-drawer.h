#pragma once
// The drawer is a collapsed folder cover, not a second card/data model. Paint,
// input, icon demand and morph mapping all consume NativeFolderCover::Layout.
inline void Window::PruneDrawers(){
    auto board=app.model.Find(boardId);
    auto valid=[&](std::wstring const &key){return board&&std::any_of(board->tiles.begin(),board->tiles.end(),[&](auto const &tile){return tile.key==key&&!tile.folder.empty()&&tile.coverLayout==L"app-drawer";});};
    for(auto i=drawerScrolls.begin();i!=drawerScrolls.end();)if(!valid(i->first))i=drawerScrolls.erase(i);else ++i;
    if(!valid(drawerFocusKey)||focusKey!=drawerFocusKey){drawerFocusKey.clear();drawerFocusIndex=-1;}
    if(drawerScrollbar&&!valid(drawerScrollbar->key))EndDrawerScrollbar();
    if(!drawerWheelKey.empty()&&!valid(drawerWheelKey))StopDrawerWheel();
}
inline void Window::PaintDrawer(ID2D1DeviceContext *dc,Tile const &tile,NativeFolderCover::Layout<D2D1_RECT_F> const &cover){
    NativePaint p(dc,app.graphics,Preview70Theme::systemDark);
    auto scheme=HonorScheme(app.model.preferences);app.honor.Scheme(scheme);
    int count=static_cast<int>(tile.items.size());
    for(int lane=0;lane<cover.lanes;lane++){
        auto clip=cover.Viewport(lane);
        dc->PushAxisAlignedClip(clip,D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        auto [first,last]=cover.VisibleRange(count,lane);
        for(int i=first;i<last;++i){
            auto const &item=tile.items[i];
            if(DragSourceHidden(item.key))continue;
            auto row=cover.Row(i),icon=cover.Cell(i);
            bool focused=focusKey==tile.key&&drawerFocusKey==tile.key&&drawerFocusIndex==i;
            if(focused)NativeFileSelection::PaintOutline(dc,row,12*cover.scale);
            PaintFolderMember(p,item,icon,scheme);
            NativeFolderAppearance::DrawerLabel(p,item.name,cover.Name(i),cover.DrawerFont());
        }
        dc->PopAxisAlignedClip();
    }
    int grabbed=drawerScrollbar&&drawerScrollbar->key==tile.key?drawerScrollbar->lane:-1;
    NativeFolderAppearance::DrawerTracks(p,cover,grabbed);
    if(!count)p.Text(L"空文件夹",cover.bounds,cover.DrawerFont(),p.theme.Muted(),400,DWRITE_TEXT_ALIGNMENT_CENTER);
    NativeFolderAppearance::OpenButton(p,cover.OpenButton(),true);
}
inline void Window::EndDrawerScrollbar(){
    if(!drawerScrollbar)return;
    drawerScrollbar.reset();desktopStamp.valid=false;
    if(hwnd&&GetCapture()==hwnd)ReleaseCapture();
}
inline bool Window::DrawerScrollbarInput(UINT message,WPARAM w,LPARAM l){
    if(message==WM_DISPLAYCHANGE||message==WM_DPICHANGED||message==WM_SIZE||message==WM_WTSSESSION_CHANGE){
        StopDrawerWheel();
        EndDrawerScrollbar();return false;
    }
    if(drawerScrollbar&&(message==WM_CAPTURECHANGED||message==WM_CANCELMODE||(message==WM_KEYDOWN&&w==VK_ESCAPE))){
        EndDrawerScrollbar();if(hwnd)InvalidateRect(hwnd,nullptr,FALSE);return true;
    }
    if(drawerScrollbar&&message==WM_MOUSEWHEEL)return true;
    bool press=message==WM_LBUTTONDOWN||message==WM_LBUTTONDBLCLK;
    if(press||message==WM_RBUTTONDOWN||message==WM_KEYDOWN||message==WM_CANCELMODE)StopDrawerWheel();
    bool move=drawerScrollbar&&(message==WM_MOUSEMOVE||message==WM_LBUTTONUP);
    if(!press&&!move)return false;
    if(!folderId.empty()||GridEditing()||edit||dragging){
        if(move)EndDrawerScrollbar();
        return move;
    }
    float x=GET_X_LPARAM(l)*96/dpi,y=GET_Y_LPARAM(l)*96/dpi;
    auto tile=Find(move?drawerScrollbar->key:Hit(x,y));
    if(!tile||tile->coverLayout!=NativeFolderCover::AppDrawer){
        if(move)EndDrawerScrollbar();
        return move;
    }
    auto cover=CoverLayout(*tile,RootBounds(tile->key));
    int lane=move?drawerScrollbar->lane:cover.LaneAt(x);
    if(lane<0||lane>=cover.lanes){EndDrawerScrollbar();return move;}
    auto scrollbar=cover.Slider(lane);
    if(!scrollbar.maximum||(!move&&!Inside(scrollbar.track,x,y))){
        if(move)EndDrawerScrollbar();
        return move;
    }
    float thumbHeight=scrollbar.thumb.bottom-scrollbar.thumb.top;
    if(!move){
        float grab=Inside(scrollbar.thumb,x,y)?y-scrollbar.thumb.top:thumbHeight/2;
        drawerScrollbar=DrawerScrollbarDrag{tile->key,lane,grab};
        app.inputEpoch++;
        if(app.menus)app.menus->Close();
        HideFileHover();SetFocus(hwnd);SetCapture(hwnd);
    }
    float travel=scrollbar.track.bottom-scrollbar.track.top-thumbHeight;
    float position=travel>0?std::clamp((y-drawerScrollbar->grab-scrollbar.track.top)/travel,0.f,1.f):0.f;
    int first=static_cast<int>(std::lround(position*scrollbar.maximum));
    drawerScrolls[tile->key][lane]=static_cast<float>(first);
    bool release=message==WM_LBUTTONUP;
    if(release)EndDrawerScrollbar();
    if(first!=cover.scroll[lane]||!move||release){desktopStamp.valid=false;Draw();}
    return true;
}
inline void Window::DrawerOpen(Tile const &folder,int index){
    if(index<0||index>=static_cast<int>(folder.items.size()))return;
    JsonObject request;Put(request,L"op",std::wstring(L"open"));Put(request,L"board",boardId);Put(request,L"folder",folder.folder);Put(request,L"key",folder.items[index].key);
    if(app.model.desktopRuntime){AllowSetForegroundWindow(app.parent);SetWindowPos(hwnd,HWND_BOTTOM,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);}
    app.Request(request);
}
inline void Window::DrawerPress(Tile const &tile,float x,float y){
    if(tile.coverLayout!=L"app-drawer"||!folderId.empty())return;
    auto cover=CoverLayout(tile,RootBounds(tile.key));int index=cover.HitMain(x,y,static_cast<int>(tile.items.size()));
    drawerFocusKey=tile.key;drawerFocusIndex=index;
}
inline bool Window::DrawerWheel(float x,float y,float delta){
    if(!folderId.empty()||GridEditing())return false;
    auto tile=Find(Hit(x,y));if(!tile||tile->coverLayout!=L"app-drawer")return false;
    if(pressed||dragging)return true;
    auto cover=CoverLayout(*tile,RootBounds(tile->key));
    int lane=cover.LaneAt(x);
    float maximum=static_cast<float>(cover.ScrollMax(static_cast<int>(tile->items.size()),lane));
    if(maximum<=0)return true;
    bool continuing=drawerWheelKey==tile->key&&drawerWheelLane==lane;
    if(!continuing){
        StopDrawerWheel();
        drawerWheelMotion.Reset(cover.scroll[lane]);
        drawerWheelKey=tile->key;drawerWheelLane=lane;
    }
    auto now=NativeInteractionMotion::DockHoverNow();
    drawerWheelMotion.Add(-delta/WHEEL_DELTA,cover.scroll[lane],maximum,now);
    if(!NativeMotion(app.model)||(!continuing&&!SetTimer(hwnd,DrawerWheelTimer,15,nullptr))){
        drawerWheelMotion.Reset(drawerWheelMotion.target);
        TickDrawerWheel();
    }
    return true; // Consume wheel at both limits; never turn the desktop page.
}
inline void Window::StopDrawerWheel()
{
    if(drawerWheelKey.empty())return;
    if(hwnd)KillTimer(hwnd,DrawerWheelTimer);
    drawerWheelKey.clear();
}
inline void Window::TickDrawerWheel(ULONGLONG now)
{
    auto tile=drawerWheelKey.empty()?nullptr:Find(drawerWheelKey);
    if(!tile||tile->coverLayout!=NativeFolderCover::AppDrawer||!folderId.empty()||
        GridEditing()||pressed||dragging||sessionPaused||app.stopping){
        StopDrawerWheel();return;
    }
    auto bounds=RootBounds(tile->key);
    auto cover=CoverLayout(*tile,bounds);
    int count=static_cast<int>(tile->items.size()),lane=drawerWheelLane;
    if(lane>=cover.lanes){StopDrawerWheel();return;}
    float offset=std::clamp(drawerWheelMotion.At(now),0.f,static_cast<float>(cover.ScrollMax(count,lane)));
    if(offset!=cover.scroll[lane]){
        auto before=cover.VisibleRange(count,lane);
        drawerScrolls[tile->key][lane]=offset;
        cover.scroll[lane]=offset;
        PaintDrawerScroll(bounds,before!=cover.VisibleRange(count,lane));
    }
    if(!drawerWheelMotion.Moving(now))StopDrawerWheel();
}
inline void Window::PaintDrawerScroll(D2D1_RECT_F bounds,bool iconsChanged)
{
    if(!desktopSurface||!desktopStamp.valid){
        desktopStamp.valid=false;Draw();return;
    }
    {
        NativeRenderScope rendering(app.relay);
        if(!rendering){desktopStamp.valid=false;InvalidateRect(hwnd,nullptr,FALSE);return;}
        RECT dirty=RootDirtyPixels(bounds);
        if(dirty.left<dirty.right&&dirty.top<dirty.bottom)DrawSurface(desktopSurface,false,&dirty);
    }
    if(iconsChanged)RequestIcons();
}
inline bool Window::DrawerKey(UINT key){
    if(!folderId.empty()||edit||GridEditing()||GetKeyState(VK_CONTROL)&0x8000||GetKeyState(VK_MENU)&0x8000)return false;
    auto tile=Find(focusKey);if(!tile||tile->coverLayout!=L"app-drawer")return false;
    int count=static_cast<int>(tile->items.size());if(!count)return false;
    bool active=drawerFocusKey==tile->key&&drawerFocusIndex>=0;
    if(key==VK_ESCAPE&&active){drawerFocusKey.clear();drawerFocusIndex=-1;desktopStamp.valid=false;Draw();return true;}
    if((key==VK_RETURN||key==VK_SPACE)&&active){DrawerOpen(*tile,std::min(drawerFocusIndex,count-1));return true;}
    auto cover=CoverLayout(*tile,RootBounds(tile->key));
    int current=active?std::min(drawerFocusIndex,count-1):0;
    int lane=cover.Lane(current);
    int start=cover.LaneStart(lane,count),end=cover.LaneStart(lane+1,count);
    int step=key==VK_DOWN?1:key==VK_UP?-1:key==VK_NEXT?cover.drawerVisibleRows:key==VK_PRIOR?-cover.drawerVisibleRows:key==VK_TAB?(GetKeyState(VK_SHIFT)&0x8000?-1:1):0;
    int index;
    if((key==VK_LEFT||key==VK_RIGHT)&&active&&cover.lanes>1){
        int nextLane=std::clamp(lane+(key==VK_LEFT?-1:1),0,cover.lanes-1);
        int nextStart=cover.LaneStart(nextLane,count),nextEnd=cover.LaneStart(nextLane+1,count);
        if(nextStart==nextEnd)return true;
        index=std::min(nextStart+current-start,nextEnd-1);
    }else if(key==VK_HOME)index=start;
    else if(key==VK_END)index=end-1;
    else if(!step)return false;
    else if(!active)index=step<0?count-1:0;
    else if(key!=VK_TAB)index=std::clamp(current+step,start,end-1);
    else index=current+step;
    if(index<0||index>=count){drawerFocusKey.clear();drawerFocusIndex=-1;desktopStamp.valid=false;Draw();return false;}
    drawerFocusKey=tile->key;drawerFocusIndex=index;
    lane=cover.Lane(index);
    auto [first,last]=cover.VisibleRange(count,lane);
    auto row=cover.Row(index),clip=cover.Viewport(lane);
    if(index<first||index>=last||row.top<clip.top||row.bottom>clip.bottom+.01f){
        int startRow=cover.LaneStart(lane,count);
        int firstRow=index-startRow-(row.top>=clip.top?cover.drawerVisibleRows-1:0);
        drawerScrolls[tile->key][lane]=static_cast<float>(std::clamp(firstRow,0,cover.ScrollMax(count,lane)));
    }
    desktopStamp.valid=false;Draw();return true;
}
