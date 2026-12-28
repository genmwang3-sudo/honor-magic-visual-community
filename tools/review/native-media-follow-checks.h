#pragma once
struct MediaFollowInputProbe{
    static LRESULT CALLBACK Proc(HWND hwnd,UINT message,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR context){
        auto &window=*reinterpret_cast<Window*>(context);
        if(message==WM_LBUTTONDOWN||message==WM_MOUSEMOVE||message==WM_LBUTTONUP||message==WM_CAPTURECHANGED)
            return window.MediaPointer(message,GET_X_LPARAM(l)*96/window.dpi,GET_Y_LPARAM(l)*96/window.dpi);
        if(message==WM_KEYDOWN)return window.MediaKey(static_cast<UINT>(w));
        return DefSubclassProc(hwnd,message,w,l);
    }
};
inline int CheckMediaFollow(std::wstring const &output){
    std::filesystem::create_directories(output);std::ofstream trace(std::filesystem::path(output)/L"trace.txt");trace<<std::unitbuf;
    int checks=0,images=0;auto expect=[&](bool ok,char const *why){trace<<++checks<<" "<<ok<<" "<<why<<"\n";if(!ok)throw std::runtime_error(std::string(why)+" at "+std::to_string(checks));};
    App app;app.graphics.Start();app.model.synthetic=true;app.model.components=true;app.model.saverKnown=true;app.model.saverActive=false;app.model.preferences=JsonObject::Parse(LR"({"windowAnimations":true})");
    Board board;board.id=L"owned-media-follow";board.stepX=board.stepY=96;Tile tile;tile.key=L"card:media";tile.card=JsonObject::Parse(LR"({"id":"media","type":"system.media","columns":4,"rows":2,"settings":{}})");board.tiles={tile};board.positions[tile.key]={1,1,4,2};app.model.boards={board};
    auto data=[](bool seek){auto d=JsonObject::Parse(LR"({"available":true,"hasSession":true,"id":"owned-qq","trackId":"owned-qq:track-1","appId":"QQMusic.exe","appName":"QQ 音乐 · 自有数据","title":"同一首歌 · Owned sample","artist":"自有测试媒体","status":5,"positionMs":45000,"durationMs":180000,"canPlay":true,"canPause":true,"canNext":true,"canPrevious":true,"canSeek":true,"seekMinMs":0,"seekMaxMs":180000})");d.Insert(L"canSeek",JsonValue::CreateBooleanValue(seek));if(!seek)Put(d,L"seekMaxMs",0);return d;};
    app.model.mediaData=data(true);app.windows.push_back(std::make_unique<Window>(app,board.id));auto &window=*app.windows.back();window.width=800;window.height=600;
    auto c=app.graphics.compositor;window.root=c.CreateContainerVisual();window.pageLayer=c.CreateContainerVisual();window.root.Children().InsertAtTop(window.pageLayer);window.desktop=c.CreateSpriteVisual();window.pageLayer.Children().InsertAtBottom(window.desktop);window.folderMotion=c.CreateContainerVisual();window.panel=c.CreateSpriteVisual();window.scrim=c.CreateSpriteVisual();
    window.hwnd=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_NOREDIRECTIONBITMAP|WS_EX_TOOLWINDOW,L"STATIC",L"Owned media input",WS_POPUP,100,100,2400,1800,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);expect(window.hwnd!=nullptr,"Owned HWND exists");window.providerState->hwnd=window.hwnd;
    SetWindowLongPtrW(window.hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&window));SetWindowSubclass(window.hwnd,MediaFollowInputProbe::Proc,1,reinterpret_cast<DWORD_PTR>(&window));ShowWindow(window.hwnd,SW_SHOWNOACTIVATE);
    auto packets=[&](){std::vector<JsonObject> result;for(auto const &bytes:app.pipe.outgoing){auto p=JsonObject::Parse(to_hstring(bytes));if(Str(p,L"op")==L"card-action")result.push_back(p);}app.pipe.outgoing.clear();return result;};
    auto reply=[&](JsonObject const &packet,bool accepted){auto at=app.callbacks.find(static_cast<long long>(Num(packet,L"id")));expect(at!=app.callbacks.end(),"Real queued seek retains completion callback");auto callback=std::move(at->second);app.callbacks.erase(at);JsonObject response;response.Insert(L"ok",JsonValue::CreateBooleanValue(accepted));callback(response);};
    auto send=[&](UINT message,double fraction){auto rect=window.CardBounds(tile.key);auto size=NativeCardGeometry::RenderContent(tile,rect);float scale=(rect.right-rect.left)/size.x;auto centers=NativeMediaSeekCenters(size.x,size.y);float x=rect.left+NativeSlider::Position(centers,static_cast<float>(fraction))*scale,y=rect.top+(centers.top+centers.bottom)/2*scale;return SendMessageW(window.hwnd,message,message==WM_LBUTTONUP?0:MK_LBUTTON,MAKELPARAM(LONG(std::round(x*window.dpi/96)),LONG(std::round(y*window.dpi/96))));};
    for(float dpi:{96.f,120.f,144.f,192.f,288.f}){
        window.dpi=dpi;app.model.mediaData=data(true);window.Draw();packets();
        expect(window.mediaSliders.size()==1,"Supported source owns one capsule");auto &slider=window.mediaSliders.at(tile.key);auto pixels=slider.bodyPixels;
        expect(slider.root.Opacity()==1&&slider.clipRadius>0,"Enabled retained capsule has full opacity and radius");
        send(WM_LBUTTONDOWN,.2);expect(window.mediaSeekKey==tile.key&&GetCapture()==window.hwnd,"Actual pointer-down captures owned slider");send(WM_MOUSEMOVE,.8);expect(packets().empty(),"Drag movement does not send seek or poll");send(WM_LBUTTONUP,.8);auto commands=packets();
        expect(commands.size()==1&&Str(commands[0],L"kind")==L"media-seek"&&Str(commands[0],L"sessionId")==L"owned-qq"&&Str(commands[0],L"trackId")==L"owned-qq:track-1","Release sends one exact session and track");expect(std::abs(Num(commands[0],L"positionMs")-144000)<1000,"DPI coordinates map to actual timeline");
        expect(window.mediaSeekKey.empty()&&GetCapture()!=window.hwnd,"Released slider leaves no capture");reply(commands[0],false);expect(std::abs(slider.displayedTarget-.25f)<.001f,"Rejected or unchanged payload reconciles from observed position");
        for(int changed=0;changed<4;changed++){
            app.model.mediaData=data(true);send(WM_LBUTTONDOWN,.3);expect(!window.mediaSeekKey.empty(),"Stale-input negative began captured");
            if(changed==0)Put(app.model.mediaData,L"id",L"replacement-same-song");
            if(changed==1)Put(app.model.mediaData,L"trackId",L"owned-qq:track-2");
            if(changed==2)app.model.mediaData.Insert(L"canSeek",JsonValue::CreateBooleanValue(false));
            if(changed==3)app.model.boards[0].tiles.clear();
            send(WM_LBUTTONUP,.9);expect(packets().empty()&&window.mediaSeekKey.empty()&&GetCapture()!=window.hwnd,"Source/track/capability/removal cancels without command");app.model.boards[0].tiles={tile};
        }
        app.model.mediaData=data(true);send(WM_LBUTTONDOWN,.4);JsonObject packet;Put(packet,L"type",L"media-data");auto replacement=data(true);Put(replacement,L"id",L"new-instance-same-track");packet.Insert(L"data",replacement);app.Packet(to_string(packet.Stringify()));
        expect(window.mediaSeekKey.empty()&&GetCapture()!=window.hwnd&&packets().empty(),"Production media-data packet cancels same-track replacement session immediately");
        app.model.mediaData=data(true);send(WM_LBUTTONDOWN,.4);send(WM_LBUTTONUP,.6);auto old=packets();expect(old.size()==1,"First seek queued before response race");
        send(WM_LBUTTONDOWN,.1);float pending=window.mediaSliders.at(tile.key).displayedTarget;reply(old[0],true);
        expect(!window.mediaSeekKey.empty()&&window.mediaSliders.at(tile.key).displayedTarget==pending,"Old acknowledgement cannot reset a newer drag");send(WM_LBUTTONUP,.2);auto newer=packets();expect(newer.size()==1,"New gesture retains its own command");reply(newer[0],false);
        app.model.mediaData=data(false);window.Draw();expect(window.mediaSliders.size()==1&&window.mediaSliders.at(tile.key).bodyPixels==pixels,"Unseekable QQ retains same capsule geometry");expect(window.mediaSliders.at(tile.key).root.Opacity()==.48f,"Unsupported source has honest disabled visual");
        expect(send(WM_LBUTTONDOWN,.7)&&window.mediaSeekKey.empty()&&GetCapture()!=window.hwnd,"Disabled capsule consumes hit without card drag or capture");send(WM_LBUTTONUP,.7);expect(packets().empty(),"Disabled pointer sends no fake seek");window.focusKey=tile.key;window.mediaControlFocus=1;
        for(UINT key:{VK_LEFT,VK_RIGHT,VK_HOME,VK_END,VK_PRIOR,VK_NEXT}){SendMessageW(window.hwnd,WM_KEYDOWN,key,0);expect(packets().empty(),"Capability loss blocks stale keyboard seek focus");}
        app.model.mediaData=data(true);window.focusKey=tile.key;window.mediaControlFocus=1;SendMessageW(window.hwnd,WM_KEYDOWN,VK_RIGHT,0);commands=packets();expect(commands.size()==1&&Num(commands[0],L"positionMs")==50000,"Enabled keyboard uses same seek command");reply(commands[0],true);
        send(WM_LBUTTONDOWN,.5);window.sessionPaused=true;window.SyncMediaSliders();expect(window.mediaSliders.empty()&&window.mediaSeekKey.empty()&&GetCapture()!=window.hwnd,"Hidden session releases visuals and gesture");window.sessionPaused=false;
        app.model.mediaData=data(true);window.Draw();send(WM_LBUTTONDOWN,.3);window.ClearMediaSliders();expect(window.mediaSliders.empty()&&GetCapture()!=window.hwnd,"Explicit visual teardown releases media capture");
        auto other=CreateWindowExW(WS_EX_NOACTIVATE,L"STATIC",L"Owned unrelated capture",WS_POPUP,0,0,10,10,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);SetCapture(other);window.ClearMediaSliders();expect(GetCapture()==other,"Media teardown never steals another control capture");ReleaseCapture();DestroyWindow(other);
        for(bool dark:{false,true})for(bool seek:{false,true}){
            Preview70Theme::systemDark=dark;app.model.mediaData=data(seek);Put(app.model.mediaData,L"appId",seek?L"msedge.exe":L"QQMusic.exe");window.materialPreview=true;
            AppearancePng(app.graphics,output+L"/music-"+(seek?L"seekable-":L"readonly-")+(dark?L"dark-":L"light-")+std::to_wstring(static_cast<int>(dpi))+L".png",376,184,dpi,[&](auto dc){window.PaintCard(dc,tile,{0,0,376,184},NativeCardRenderPurpose::Detached);});++images;window.materialPreview=false;
        }
    }
    window.CancelMediaSeek();window.ClearMediaSliders();window.ClearMediaTitles();RemoveWindowSubclass(window.hwnd,MediaFollowInputProbe::Proc,1);DestroyWindow(window.hwnd);window.hwnd=nullptr;app.windows.clear();expect(app.callbacks.empty(),"No outstanding seek reply callback remains");
    JsonObject report;report.Insert(L"allPass",JsonValue::CreateBooleanValue(true));Put(report,L"checks",checks);Put(report,L"images",images);Put(report,L"scope",std::wstring(L"Actual owned HWND input messages and production renderer, disconnected provider, private unswitched desktop. No real player seek."));std::ofstream(std::filesystem::path(output)/L"report.json")<<to_string(report.Stringify());return 0;
}
