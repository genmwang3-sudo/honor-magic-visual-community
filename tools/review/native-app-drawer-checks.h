#pragma once
inline int CheckAppDrawer(std::wstring const &output){
    std::filesystem::create_directories(output);int checks=0,images=0;size_t peakMorph=0;
    auto expect=[&](bool ok,char const *why){++checks;if(!ok){std::ofstream(std::filesystem::path(output)/L"failure.txt")<<checks<<" "<<why;throw std::runtime_error(why);}};
    App app;app.graphics.Start();app.model.synthetic=true;app.model.components=true;app.model.saverKnown=true;app.model.saverActive=false;
    // Press lift now emits drag-anchor telemetry. It is not an application
    // launch; keep rejecting every unexpected non-telemetry operation.
    auto operations=[&]{std::vector<JsonObject> packets;for(auto const &bytes:app.pipe.outgoing){auto packet=JsonObject::Parse(to_hstring(bytes));if(Str(packet,L"op")!=L"telemetry")packets.push_back(packet);}return packets;};
    app.model.Read(JsonObject::Parse(LR"({"syntheticIcons":true,"boards":[{"id":"drawer-owned","projection":{"originX":30,"originY":30,"stepX":165.5,"stepY":165.5},"placements":[{"key":"folder:drawer","x":0,"y":0,"w":2,"h":2}],"tiles":[{"key":"folder:drawer","folderId":"drawer","coverLayout":"app-drawer","name":"不常用","items":[]}]}]})"));
    auto board=app.model.Find(L"drawer-owned");auto &folder=board->tiles[0];
    std::vector<std::wstring> names{L"邮件",L"日历",L"音乐",L"相册",L"浏览器",L"文件管理",L"终端",L"设置",L"截图工具",L"计算器",L"天气",L"地图",L"备忘录",L"应用商店"};
    std::vector<std::wstring> executables{L"outlook.exe",L"calendar.exe",L"qqmusic.exe",L"photos.exe",L"msedge.exe",L"explorer.exe",L"wt.exe",L"SystemSettings.exe",L"SnippingTool.exe",L"calc.exe",L"weather.exe",L"maps.exe",L"notepad.exe",L"store.exe"};
    std::vector<Tile> files;for(size_t i=0;i<names.size();++i){Tile item;item.key=L"item:"+std::to_wstring(i);item.name=names[i];item.target=L"C:\\owned-drawer-fixture\\"+executables[i];files.push_back(item);}folder.items=files;
    app.windows.push_back(std::make_unique<Window>(app,board->id));auto &w=*app.windows.back();w.width=1100;w.height=800;w.dpi=96;
    auto c=app.graphics.compositor;w.root=c.CreateContainerVisual();w.root.Size({1100,800});w.pageLayer=c.CreateContainerVisual();w.root.Children().InsertAtTop(w.pageLayer);w.desktop=c.CreateSpriteVisual();w.pageLayer.Children().InsertAtTop(w.desktop);
    w.folderMotion=c.CreateContainerVisual();w.root.Children().InsertAtTop(w.folderMotion);w.panel=c.CreateSpriteVisual();w.folderMotion.Children().InsertAtTop(w.panel);w.scrim=c.CreateSpriteVisual();w.root.Children().InsertAtBottom(w.scrim);
    w.hwnd=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_NOREDIRECTIONBITMAP,L"STATIC",L"Owned app drawer",WS_POPUP,0,0,1100,800,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    expect(w.hwnd&&!IsWindowVisible(w.hwnd),"Drawer fixture became visible");
    for(float step:{72.f,96.f,128.f,165.5f})for(float dpi:{96.f,120.f,144.f,192.f,288.f})for(int count:{0,1,4,14,2000}){
        board->stepX=board->stepY=step;w.dpi=dpi;folder.items=files;while(static_cast<int>(folder.items.size())<count){auto item=files[folder.items.size()%14];item.key=L"item:"+std::to_wstring(folder.items.size());folder.items.push_back(item);}folder.items.resize(count);
        for(float offset:{0.f,1.25f,1e8f}){w.drawerScrolls[folder.key][0]=offset;auto cover=w.CoverLayout(folder,w.RootBounds(folder.key));auto body=NativeCardGeometry::FromAllocated(w.RootBounds(folder.key),2,2);
            expect(cover.drawer&&cover.names&&cover.columns==1&&cover.rows==4,"Drawer acquired another footprint or hid member names");
            expect(std::abs(body.left-cover.bounds.left)<.001f&&std::abs(body.bottom-cover.bounds.bottom)<.001f&&cover.Caption().top>body.bottom,"Drawer changed shared body/caption geometry");
            expect(cover.scroll[0]>=0&&cover.scroll[0]<=cover.ScrollMax(count)&&cover.PreviewCount(count)==0,"Drawer scroll is unbounded or reserved an opening slot");
            expect(cover.tile>=51*cover.scale&&cover.pitchY>=NativeFolderCover::Layout<D2D1_RECT_F>::DrawerRow*cover.scale&&cover.DrawerFont()>=16*cover.scale,"Drawer icons and labels did not grow within the tighter rows");
            auto range=cover.VisibleRange(count);expect(range.first>=0&&range.second<=count&&range.second-range.first<=cover.drawerVisibleRows+1,"Drawer materialized offscreen members");
            auto clip=cover.Viewport();for(int i=range.first;i<range.second;i++){auto row=cover.Row(i),icon=cover.Cell(i),label=cover.Name(i);
                expect(icon.right<label.left&&label.right<=clip.right&&row.left>=body.left&&row.right<=body.right,"Drawer icon/name overlap or escape the cover");
                expect(row.bottom>clip.top&&row.top<clip.bottom,
                    "A fractional position retained a row outside the clipped viewport");
                float y=(std::max(row.top,clip.top)+std::min(row.bottom,clip.bottom))/2;
                if(y>=clip.top&&y<clip.bottom&&y>=row.top&&y<row.bottom)expect(cover.HitMain((row.left+row.right)/2,y,count)==i,"Scrolled row hit does not match paint");
            }
            expect(cover.HitMain((clip.left+clip.right)/2,body.top,count)==-1,"Outer padding launched an item");
        }
    }
    folder.items=files;board->stepX=board->stepY=165.5f;w.dpi=192;w.drawerScrolls.clear();w.materialPreview=true;
    auto render=[&](std::wstring const &name,float dpi,int state){w.dpi=dpi;
        AppearancePng(app.graphics,output+L"/"+name+L".png",391,407,dpi,[&](auto dc){dc->Clear(D2D1::ColorF(Preview70Theme::systemDark?0x242629:0x8cc4f9));
            auto cover=w.CoverLayout(folder,w.RootBounds(folder.key));w.drawerScrolls[folder.key][0]=state==1?cover.ScrollMax(static_cast<int>(folder.items.size()))*.45f:state==2?cover.ScrollMax(static_cast<int>(folder.items.size())):0;
            w.PaintTile(dc,folder,w.RootBounds(folder.key),0);
        });++images;
    };
    for(bool dark:{false,true}){Preview70Theme::systemDark=dark;
        for(float dpi:{96.f,120.f,144.f,192.f,288.f})render(std::wstring(dark?L"drawer-dark-":L"drawer-light-")+std::to_wstring(static_cast<int>(dpi)),dpi,0);
        render(dark?L"drawer-dark-scrolled":L"drawer-light-scrolled",192,1);render(dark?L"drawer-dark-end":L"drawer-light-end",192,2);
    }
    Preview70Theme::systemDark=false;w.dpi=192;w.drawerScrolls.clear();folder.items[1].name=L"一个很长的应用名称：用于检查单行省略和上下不被裁断的中文 English 0123456789";
    w.focusKey=w.drawerFocusKey=folder.key;w.drawerFocusIndex=1;render(L"drawer-long-name-selected",192,0);w.focusKey.clear();w.drawerFocusKey.clear();w.drawerFocusIndex=-1;render(L"drawer-long-name",192,0);folder.items.clear();render(L"drawer-empty",192,0);folder.items=files;
    auto samples=files;
    std::vector<std::wstring> realNames{L"QQ",L"微信",L"ChatGPT",L"Microsoft Edge",L"文件资源管理器",L"QQ 音乐"},realTargets{L"QQ.exe",L"WeChat.exe",L"ChatGPT.exe",L"msedge.exe",L"explorer.exe",L"qqmusic.exe"};
    for(int i=0;i<6;++i){samples[i].name=realNames[i];samples[i].target=L"C:\\owned-drawer-fixture\\"+realTargets[i];}folder.items=samples;
    render(L"drawer-real-apps-light",192,0);Preview70Theme::systemDark=true;render(L"drawer-real-apps-dark",192,0);
    // The drawer uses an official asset directly. An app outside the catalog
    // receives the same plate as the Dock in both light and dark desktop mode.
    folder.items.resize(2);folder.items[0].target=L"C:\\owned-drawer-fixture\\chrome.exe";
    folder.items[1].target=L"C:\\owned-drawer-fixture\\uncatalogued.exe";
    auto palette=app.model.preferences;
    app.model.preferences=JsonObject{};
    w.dpi=144;w.drawerScrolls.clear();
    auto readPixels=[&](std::wstring const &path,WICRect const &rect){
        com_ptr<IWICBitmapDecoder> decoder;check_hresult(app.graphics.wic->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnLoad,decoder.put()));
        com_ptr<IWICBitmapFrameDecode> frame;check_hresult(decoder->GetFrame(0,frame.put()));
        com_ptr<IWICFormatConverter> pixels;check_hresult(app.graphics.wic->CreateFormatConverter(pixels.put()));
        check_hresult(pixels->Initialize(frame.get(),GUID_WICPixelFormat32bppBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom));
        UINT stride=static_cast<UINT>(rect.Width)*4;
        std::vector<BYTE> bytes(static_cast<size_t>(rect.Height)*stride);
        check_hresult(pixels->CopyPixels(&rect,stride,static_cast<UINT>(bytes.size()),bytes.data()));
        return bytes;
    };
    auto readPixel=[&](std::wstring const &path,float x,float y){
        return readPixels(path,{static_cast<INT>(std::floor(x*w.dpi/96)),static_cast<INT>(std::floor(y*w.dpi/96)),1,1});
    };
    auto readAlpha=[&](std::wstring const &path,D2D1_RECT_F rect){
        return readPixel(path,rect.left+.1f*(rect.right-rect.left),(rect.top+rect.bottom)/2)[3];
    };
    // Each cover samples the same two wall colors and empty space in its film.
    auto sample=folder;sample.items=samples;sample.items.resize(8);sample.showItemCount=false;
    sample.items[3].name=L"Edge";
    constexpr std::pair<wchar_t const *,wchar_t const *> layouts[]{
        {L"",L"标准网格"},{L"grid-3x3",L"密集网格"},{L"hero",L"主图标"},{L"app-drawer",L"应用抽屉"}
    };
    for(bool dark:{false,true}){
        Preview70Theme::systemDark=dark;
        auto path=output+(dark?L"/folder-cover-material-dark.png":L"/folder-cover-material-light.png");
        AppearancePng(app.graphics,path,864,224,w.dpi,[&](auto dc){
            NativePaint paint(dc,app.graphics,dark);
            dc->Clear(D2D1::ColorF(dark?0x2d3243:0x7baaec));
            paint.Fill({0,114,864,224},D2D1::ColorF(dark?0x674941:0xc18b9b),0);
            for(int i=0;i<4;++i){
                float x=i*216.f+20;
                sample.coverLayout=layouts[i].first;sample.name=layouts[i].second;
                const DragTileAppearance lifted{false,true};
                w.PaintTile(dc,sample,{x,16,x+176,209},0,false,true,&lifted);
            }
        });++images;
        auto top=readPixel(path,108,32),bottom=readPixel(path,108,187);
        expect(top!=bottom&&top!=readPixel(path,8,32),"Folder material did not blend with both backgrounds");
        for(int i=1;i<4;++i){
            float x=108+i*216.f;
            expect(readPixel(path,x,32)==top&&readPixel(path,x,187)==bottom,
                "Folder cover types have different tint over the same background");
        }
    }
    // Identical caption lanes must render the same full line on boards with
    // different icon sizes. Include CJK and Latin ascenders/descenders.
    app.model.preferences.Insert(L"desktopIconAdaptiveText",JsonValue::CreateBooleanValue(false));
    sample.name=L"桌面文件夹 AgpyQ";sample.showItemCount=true;sample.showFolderName=true;
    for(float dpi:{96.f,120.f,144.f,192.f,288.f}){
        auto path=output+L"/folder-caption-fit-"+std::to_wstring(static_cast<int>(dpi))+L".png";
        AppearancePng(app.graphics,path,304,28,dpi,[&](auto dc){
            w.dpi=dpi;
            w.PaintDesktopName(dc,sample,{},1.f,D2D1::RectF(8,4,144,19));
            w.PaintDesktopName(dc,sample,{},165.5f/96,D2D1::RectF(160,4,296,19));
        });++images;
        float scale=dpi/96;
        int rowWidth=static_cast<int>(136*scale),height=static_cast<int>(std::ceil(15*scale));
        auto compact=readPixels(path,{static_cast<int>(8*scale),static_cast<int>(4*scale),rowWidth,height});
        auto large=readPixels(path,{static_cast<int>(160*scale),static_cast<int>(4*scale),rowWidth,height});
        int paintedRows=0;
        for(int y=0;y<height;++y){
            bool ink=false;
            for(int x=0;x<rowWidth;++x)ink|=compact[(static_cast<size_t>(y)*rowWidth+x)*4+3]>0;
            paintedRows+=ink?1:0;
        }
        expect(compact==large&&paintedRows>=static_cast<int>(height*.5f)&&paintedRows<height,
            "Folder caption used the desktop icon scale or touched both clip edges");
    }
    w.dpi=144;
    for(auto scheme:{L"honor-white",L"honor-translucent"})for(bool dark:{false,true}){
        Preview70Theme::systemDark=dark;Put(app.model.preferences,L"iconScheme",std::wstring(scheme));
        auto drawer=w.CoverLayout(folder,w.RootBounds(folder.key));
        auto path=output+L"/drawer-"+scheme+(dark?L"-dark.png":L"-light.png");
        AppearancePng(app.graphics,path,391,407,w.dpi,[&](auto dc){w.PaintDrawer(dc,folder,drawer);});++images;
        auto asset=HonorDesktopFile(folder.items[0],scheme,false);
        expect(std::any_of(app.honor.entries.begin(),app.honor.entries.end(),[&](auto const &entry){return entry.first.starts_with(asset+L":");}),
            "The drawer drew another scheme or generated a plate for a catalogued app");
        auto official=readAlpha(path,drawer.Cell(0)),fallback=readAlpha(path,drawer.Cell(1));
        bool white=std::wstring_view(scheme)==L"honor-white";
        expect(white?official>=240&&fallback>=240:official>20&&official<85&&fallback>=44&&fallback<=48,
            "The drawer raster mixed opaque and translucent app plates or painted a second plate");
    }
    app.model.preferences=palette;Preview70Theme::systemDark=false;folder.items=files;
    w.materialPreview=false;w.dpi=96;board->stepX=board->stepY=128;w.drawerScrolls.clear();
    auto point=[&](int index){auto r=w.CoverLayout(folder,w.RootBounds(folder.key)).Row(index);return POINT{static_cast<LONG>((r.left+r.right)*w.dpi/192),static_cast<LONG>((r.top+r.bottom)*w.dpi/192)};};
    auto click=point(1);auto before=operations().size();w.Message(WM_LBUTTONDOWN,0,MAKELPARAM(click.x,click.y));w.Message(WM_LBUTTONUP,0,MAKELPARAM(click.x,click.y));
    if(operations().size()!=before||w.drawerFocusKey!=folder.key||w.drawerFocusIndex!=1){
        JsonObject detail;Put(detail,L"before",static_cast<double>(before));Put(detail,L"after",static_cast<double>(operations().size()));
        Put(detail,L"drawerFocusKey",w.drawerFocusKey);Put(detail,L"drawerFocusIndex",w.drawerFocusIndex);Put(detail,L"focusKey",w.focusKey);
        Put(detail,L"hit",w.Hit(static_cast<float>(click.x),static_cast<float>(click.y)));
        auto layout=w.CoverLayout(folder,w.RootBounds(folder.key));
        Put(detail,L"rowHit",layout.HitMain(static_cast<float>(click.x),static_cast<float>(click.y),static_cast<int>(folder.items.size())));
        Put(detail,L"control",GetKeyState(VK_CONTROL));Put(detail,L"shift",GetKeyState(VK_SHIFT));
        std::ofstream(std::filesystem::path(output)/L"single-click-diagnostic.json")<<to_string(detail.Stringify());
    }
    expect(operations().size()==before&&w.drawerFocusKey==folder.key&&w.drawerFocusIndex==1,"Single click must select the drawer row without launching");
    w.Message(WM_LBUTTONDBLCLK,0,MAKELPARAM(click.x,click.y));w.Message(WM_LBUTTONUP,0,MAKELPARAM(click.x,click.y));expect(operations().size()==before+1&&w.folderId.empty(),"Double click did not launch exactly once or expanded a row");
    auto opened=JsonObject::Parse(to_hstring(app.pipe.outgoing.back()));expect(Str(opened,L"op")==L"open"&&Str(opened,L"folder")==folder.folder&&Str(opened,L"key")==files[1].key,"Double click launched the wrong folder member");
    w.Message(WM_LBUTTONDOWN,0,MAKELPARAM(click.x,click.y));std::swap(folder.items[1],folder.items[2]);w.Message(WM_LBUTTONUP,0,MAKELPARAM(click.x,click.y));expect(operations().size()==before+1,"A changed row launched the stale pressed member");folder.items=files;
    w.Message(WM_LBUTTONDOWN,0,MAKELPARAM(click.x,click.y));w.Message(WM_CAPTURECHANGED,0,0);w.Message(WM_LBUTTONUP,0,MAKELPARAM(click.x,click.y));expect(operations().size()==before+1,"Cancelled drawer click still launched");
    w.Message(WM_LBUTTONDOWN,0,MAKELPARAM(click.x,click.y));w.Message(WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(click.x+GetSystemMetrics(SM_CXDRAG)+8,click.y));auto afterDrag=operations().size();
    w.Message(WM_LBUTTONUP,0,MAKELPARAM(click.x,click.y));expect(afterDrag==before+2&&operations().size()==afterDrag&&!w.pressed,"Folder drag failed to prepare or also launched a member");
    auto dragRequest=JsonObject::Parse(to_hstring(app.pipe.outgoing.back()));expect(Str(dragRequest,L"op")==L"prepareOutbound"&&Str(dragRequest.GetNamedObject(L"drag"),L"anchor")==folder.key,"Drawer bypassed normal folder dragging");
    auto cover=w.CoverLayout(folder,w.RootBounds(folder.key));float x=(cover.bounds.left+cover.bounds.right)/2,y=(cover.bounds.top+cover.bounds.bottom)/2;
    expect(w.DrawerWheel(x,y,-120)&&w.folderId.empty(),"Drawer wheel did not stay inside the collapsed folder");
    if(NativeMotion(app.model)){
        auto started=w.drawerWheelMotion.started;
        expect(started&&!w.drawerWheelKey.empty()&&w.drawerScrolls[folder.key][0]==0,"Drawer jumped on its wheel event");
        w.TickDrawerWheel(started+45);
        float first=w.drawerScrolls[folder.key][0];
        w.TickDrawerWheel(started+100);
        expect(first>0&&first<w.drawerScrolls[folder.key][0]&&w.drawerScrolls[folder.key][0]<1,
            "The drawer did not continue moving between frames with no additional wheel input");
        w.TickDrawerWheel(started+NativeWheelMotion::Duration);
    }
    expect(w.drawerScrolls[folder.key][0]==1&&w.drawerWheelKey.empty(),"Drawer kept a timer or did not reach the requested row");
    w.drawerScrolls[folder.key][0]=1e8f;expect(w.DrawerWheel(x,y,-120)&&w.CoverLayout(folder,w.RootBounds(folder.key)).scroll[0]==cover.ScrollMax(14),"Bottom overscroll escaped into desktop navigation");
    w.focusKey=folder.key;w.drawerFocusKey.clear();expect(w.DrawerKey(VK_TAB)&&w.drawerFocusIndex==0,"Tab did not enter the first drawer row");
    expect(w.DrawerKey(VK_END)&&w.drawerFocusIndex==13&&w.drawerScrolls[folder.key][0]>0,"End did not reveal the final row");before=operations().size();expect(w.DrawerKey(VK_RETURN)&&operations().size()==before+1,"Keyboard activation did not launch the focused row");
    expect(w.DrawerKey(VK_ESCAPE)&&w.drawerFocusIndex<0,"Escape failed to leave row focus");
    // Only current rows may request uncatalogued real icons. No peer is
    // connected, so the production icon request is inspected, not executed.
    w.ClearIcons();for(auto &item:folder.items)item.target=L"C:\\owned-drawer-fixture\\uncatalogued.exe";
    app.model.synthetic=false;auto demand=w.CoverLayout(folder,w.RootBounds(folder.key)).VisibleRange(14);w.RequestIcons();app.model.synthetic=true;
    auto iconPacket=JsonObject::Parse(to_hstring(app.pipe.outgoing.back()));auto wanted=iconPacket.GetNamedArray(L"keys");
    expect(Str(iconPacket,L"op")==L"icons"&&Str(iconPacket,L"folder")==folder.folder&&wanted.Size()==static_cast<UINT>(demand.second-demand.first),"Drawer requested icons outside the visible window");
    for(UINT i=0;i<wanted.Size();++i)expect(wanted.GetAt(i).GetString()==folder.items[demand.first+i].key,"Scrolled icon demand differs from painted member order");folder.items=files;w.ClearIcons();
    JsonObject drag=JsonObject::Parse(LR"({"board":"drawer-owned","folder":"drawer","anchor":"item:0","keys":["item:0"]})");expect(w.DropFolder(drag,x,y)==folder.folder,"Drawer cannot receive existing file drops");
    w.selected={folder.key};w.focusKey=folder.key;NativeDesktopMenu menu(w,{});JsonArray rows;menu.Extras(rows);int chosen=0;
    for(auto const &value:rows){auto row=value.GetObject();if(Bool(row,L"checked")){++chosen;expect(Str(row,L"id")==L"cover:app-drawer","Drawer menu checked another cover");}}expect(chosen==1,"Drawer menu failed to check its current type");
    menu.Action(L"cover:app-drawer");auto packet=JsonObject::Parse(to_hstring(app.pipe.outgoing.back()));expect(Str(packet,L"kind")==L"resize"&&Str(packet,L"coverLayout")==L"app-drawer"&&Num(packet,L"columns")==2&&Num(packet,L"rows")==2,"Drawer menu did not use the existing resize protocol");
    w.drawerScrolls[folder.key][0]=w.CoverLayout(folder,w.RootBounds(folder.key)).ScrollMax(14);auto shown=w.CoverLayout(folder,w.RootBounds(folder.key)).VisibleRange(14);
    w.folderId=folder.folder;w.columns=5;w.folderVisibleRows=4;w.scrollRow=0;w.panelRect={400,160,960,660};w.contentRect={424,224,936,636};w.panel.Size({560,500});
    NativeFolderMorph morph;expect(morph.Prepare(w,false),"Scrolled drawer cannot prepare the existing opening motion");int mapped=0;
    for(auto const &item:morph.icons)if(item.mapped){++mapped;expect(std::any_of(folder.items.begin()+shown.first,folder.items.begin()+shown.second,[&](auto const &file){return file.key==item.key;}),"Opening motion mapped a hidden row instead of the scrolled members");}
    expect(mapped==shown.second-shown.first&&morph.bytes<=8*1024*1024,"Opening motion omitted visible rows or exceeded its cap");peakMorph=morph.bytes;morph.Animate(w,false);morph.Release(w);expect(morph.Prepare(w,true),"Drawer cannot prepare closing motion");morph.Animate(w,true);morph.Release(w);expect(morph.bytes==0,"Drawer retained closed morph surfaces");w.folderId.clear();
    w.drawerScrolls[L"deleted"][0]=10;folder.coverLayout=L"";w.PruneDrawers();expect(w.drawerScrolls.empty()&&w.drawerFocusKey.empty(),"Changing cover type retained drawer-only state");folder.coverLayout=L"app-drawer";
    w.selected.clear();w.focusKey.clear();w.OpenFolder(folder.key);expect(w.folderId==folder.folder&&w.selected.empty()&&w.focusKey.empty(),"Drawer expansion auto-selected the first child");w.ResetFolderMorph();w.ClearFileSelectionScene();w.folderId.clear();
    folder.items=files;w.drawerScrolls.clear();w.dpi=96;
    for(int columns:{2,4})for(int lines:{1,2,3,4}){
        board->positions[folder.key]={0,0,columns,lines};
        auto layout=w.CoverLayout(folder,w.RootBounds(folder.key));auto clip=layout.Viewport(),button=layout.OpenButton();
        expect(layout.lanes==columns/2&&layout.drawerVisibleRows==2*lines&&layout.Row(0).bottom<=clip.bottom+.01f,
            "Drawer footprint must fit complete rows");
        int lane=layout.lanes-1,first=layout.LaneStart(lane,14);
        auto openingLane=layout.Viewport(lane),last=layout.Row(first+layout.drawerVisibleRows-1);
        expect(last.right<button.left&&button.right-button.left>=22&&
            layout.bounds.right-button.right<12&&layout.bounds.bottom-button.bottom<12&&
            std::abs(last.bottom-openingLane.bottom)<.01f,
            "Open button does not reserve only the complete last row of the opening lane");
        expect(std::abs(layout.Row(first).right-openingLane.right)<.01f&&
            std::abs(layout.Row(layout.drawerVisibleRows-2).right-clip.right)<.01f,
            "Rows other than the bottom-right lost name width");
        if(layout.lanes==2){
            int lastLeft=layout.VisibleRange(14,0).second-1;
            expect(std::abs(layout.Row(lastLeft).right-clip.right)<.01f,
                "The last row of the left lane lost name width");
        }
    }
    board->positions[folder.key]={0,0,4,2};
    auto dual=w.CoverLayout(folder,w.RootBounds(folder.key));
    auto left=dual.Viewport(0),right=dual.Viewport(1);
    expect(left.right<right.left&&dual.VisibleRange(14,0)==std::pair{0,4}&&dual.VisibleRange(14,1)==std::pair{7,11},
        "The four-column drawer should show four complete rows in each of two lists");
    float lx=(left.left+left.right)/2,rx=(right.left+right.right)/2,cy=(left.top+left.bottom)/2;
    expect(w.DrawerWheel(rx,cy,-240),"Right list did not consume wheel input");
    if(!w.drawerWheelKey.empty())w.TickDrawerWheel(w.drawerWheelMotion.started+NativeWheelMotion::Duration);
    expect(w.drawerScrolls[folder.key][0]==0&&w.drawerScrolls[folder.key][1]==2,"Scrolling the right list moved the left list");
    float scrollingRight=w.drawerScrolls[folder.key][1];
    for(int tick=0;tick<4;tick++)expect(w.DrawerWheel(lx,cy,-30),"A partial wheel event escaped the drawer");
    if(!w.drawerWheelKey.empty())w.TickDrawerWheel(w.drawerWheelMotion.started+NativeWheelMotion::Duration);
    expect(w.drawerScrolls[folder.key][0]==1&&w.drawerScrolls[folder.key][1]==scrollingRight,
        "High-resolution scrolling discarded input or moved the other list");
    dual=w.CoverLayout(folder,w.RootBounds(folder.key));
    for(int lane=0;lane<2;lane++){
        int index=dual.VisibleRange(14,lane).second-1;auto row=dual.Row(index),icon=dual.Cell(index);
        expect(icon.bottom<=dual.Viewport(lane).bottom&&dual.HitMain((row.left+row.right)/2,(row.top+row.bottom)/2,14)==index,
            "The last visible icon was clipped or missed by hit testing");
    }
    auto outside=dual.OpenButton();
    for(int lane=0;lane<2;++lane){
        auto view=w.CoverLayout(folder,w.RootBounds(folder.key));
        auto slider=view.Slider(lane);
        expect(slider.maximum>0&&(lane==0||slider.track.bottom<outside.top),
            "A scrollbar is missing or overlaps the open shortcut");
        auto clickX=static_cast<int>((slider.thumb.left+slider.thumb.right)/2);
        auto clickY=static_cast<int>((slider.thumb.top+slider.thumb.bottom)/2);
        auto prior=operations().size();float other=view.scroll[1-lane];
        w.Message(WM_LBUTTONDOWN,0,MAKELPARAM(clickX,clickY));
        expect(w.drawerScrollbar&&w.drawerScrollbar->lane==lane&&GetCapture()==w.hwnd&&!w.pressed,
            "The thumb did not capture the mouse in its own lane");
        w.Message(WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(clickX+24,static_cast<int>(slider.track.bottom)+18));
        w.Message(WM_LBUTTONUP,0,MAKELPARAM(clickX+24,static_cast<int>(slider.track.bottom)+18));
        auto after=w.CoverLayout(folder,w.RootBounds(folder.key));
        expect(after.scroll[lane]==slider.maximum&&after.scroll[1-lane]==other&&!w.drawerScrollbar&&
            GetCapture()!=w.hwnd&&operations().size()==prior,"Dragging a thumb failed to scroll its own lane or selected a file");
    }
    w.drawerScrolls.clear();
    expect(dual.HitMain((outside.left+outside.right)/2,(outside.top+outside.bottom)/2,14)<0,
        "The dedicated folder button also selects an application");
    w.selected={folder.key};w.focusKey=folder.key;
    w.ShowFolderResizeGrip(folder.key);
    float gripInset=1.f+std::clamp(dual.radius,6.f,24.f)*(1.f-std::sqrt(.5f));
    w.Message(WM_LBUTTONDOWN,0,MAKELPARAM(static_cast<int>(std::lround(dual.bounds.right-gripInset)),
        static_cast<int>(std::lround(dual.bounds.bottom-gripInset))));
    expect(w.folderResize&&w.folderId.empty(),"The open button intercepted the outer resize corner");
    w.Message(WM_CAPTURECHANGED,0,0);
    w.Message(WM_LBUTTONDOWN,0,MAKELPARAM(static_cast<int>((outside.left+outside.right)/2),static_cast<int>((outside.top+outside.bottom)/2)));
    expect(w.folderId==folder.folder&&!w.folderResize,"The opening button must expand the drawer even beside the resize grip");
    w.ResetFolderMorph();w.ClearFileSelectionScene();w.folderId.clear();
    folder.showFolderName=false;
    expect(w.CoverLayout(folder,w.RootBounds(folder.key)).names,"Hiding the folder caption also hid the app names");
    folder.showFolderName=true;
    w.materialPreview=true;
    for(bool dark:{false,true}){
        Preview70Theme::systemDark=dark;
        AppearancePng(app.graphics,output+(dark?L"/drawer-two-lists-dark.png":L"/drawer-two-lists-light.png"),585,320,144,[&](auto dc){
            dc->Clear(D2D1::ColorF(dark?0x242629:0x8cc4f9));w.PaintTile(dc,folder,w.RootBounds(folder.key),0);
        });++images;
    }
    folder.items=samples;w.folderId=folder.folder;w.columns=5;w.folderVisibleRows=4;w.scrollRow=0;w.panelRect={0,0,560,500};w.contentRect={20,64,540,480};w.materialPreview=true;
    for(bool dark:{false,true}){Preview70Theme::systemDark=dark;AppearancePng(app.graphics,output+(dark?L"/drawer-expanded-dark.png":L"/drawer-expanded-light.png"),560,500,144,[&](auto dc){dc->Clear(D2D1::ColorF(dark?0x242629:0x8cc4f9));w.PaintFolder(dc);});++images;}
    Preview70Theme::systemDark=false;w.folderId.clear();
    app.callbacks.clear();app.pipe.outgoing.clear();DestroyWindow(w.hwnd);w.hwnd=nullptr;
    std::ofstream(std::filesystem::path(output)/L"checks.json")<<"{\"allPass\":true,\"checks\":"<<checks<<",\"images\":"<<images<<",\"peakMorphBytes\":"<<peakMorph<<",\"formalDesktopLoaded\":false,\"visibleWindowsCreated\":false,\"realInputSent\":false,\"realFilesOrClipboardChanged\":false}";
    return 0;
}
