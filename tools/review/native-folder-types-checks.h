#pragma once
#include "native-folder-anchor-checks.h"
// Actual native input/menu/morph paths on hidden owned windows and synthetic
// snapshots. No Shell invocation, user layout, visible desktop or file move.
inline int CheckFolderTypes(std::wstring const &output){
    std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.synthetic=true;
    app.model.preferences=JsonObject{};app.model.saverKnown=true;app.model.saverActive=false;
    if(!NativeFolderAnchorChecks::Run(app,output+L"/anchor"))throw std::runtime_error("Folder anchor check failed; see anchor/folder-anchor.json");
    int checks=CheckNativeFolderCovers(app),images=0;size_t peak=0;
    auto expect=[&](bool ok,char const *why){++checks;if(!ok){std::ofstream(std::filesystem::path(output)/L"failure.txt")<<checks<<" "<<why;throw std::runtime_error(why);}};
    app.model.Read(JsonObject::Parse(LR"({"syntheticIcons":true,"boards":[{"id":"owned-types","projection":{"originX":16,"originY":16,"stepX":165.5,"stepY":165.5},"placements":[{"key":"folder:owned","x":0,"y":0,"w":2,"h":2}],"tiles":[{"key":"folder:owned","folderId":"owned","coverLayout":"grid-3x3","name":"课外项目","items":[]}]}]})"));
    auto board=app.model.Find(L"owned-types");auto &folder=board->tiles[0];
    std::vector<std::wstring> executables{L"msedge.exe",L"chrome.exe",L"ChatGPT.exe",L"WeChat.exe",L"QQ.exe",L"explorer.exe",L"SystemSettings.exe",L"code.exe",L"steam.exe",L"qqmusic.exe",L"winword.exe",L"excel.exe",L"msedge.exe"};
    for(size_t i=0;i<executables.size();++i){Tile file;file.key=L"item:"+std::to_wstring(i);file.name=L"文件或应用 "+std::to_wstring(i+1);file.target=L"C:\\owned-fixture\\"+executables[i];folder.items.push_back(file);}
    expect(folder.coverLayout==L"grid-3x3","Native snapshot lost the independent cover type");
    app.windows.push_back(std::make_unique<Window>(app,board->id));auto &w=*app.windows.back();w.width=2400;w.height=1400;
    auto c=app.graphics.compositor;w.root=c.CreateContainerVisual();w.root.Size({2400,1400});w.pageLayer=c.CreateContainerVisual();w.root.Children().InsertAtTop(w.pageLayer);
    w.desktop=c.CreateSpriteVisual();w.pageLayer.Children().InsertAtTop(w.desktop);w.folderMotion=c.CreateContainerVisual();w.root.Children().InsertAtTop(w.folderMotion);
    w.panel=c.CreateSpriteVisual();w.folderMotion.Children().InsertAtTop(w.panel);w.scrim=c.CreateSpriteVisual();w.root.Children().InsertAtBottom(w.scrim);
    w.hwnd=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_NOREDIRECTIONBITMAP,L"STATIC",L"Owned folder types",WS_POPUP,0,0,2400,1400,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    expect(w.hwnd&&!IsWindowVisible(w.hwnd),"Folder type fixture became visible");
    // Same allocation across virtual, directory, shortcut and remapped folders.
    {
        auto original=folder;
        std::ofstream report(std::filesystem::path(output)/L"strip.csv");
        report<<"dpi,source,layout,caption,names,main,mini,tile,pitch,firstY\n";
        bool consistent=true;
        for(int dpi:{96,144,192,240})for(bool names:{false,true}){
            w.dpi=static_cast<float>(dpi);
            board->stepX=board->stepY=96;
            app.model.preferences.Insert(L"collapsedFolderIconNames",JsonValue::CreateBooleanValue(names));
            auto file=output+L"/strip-"+std::to_wstring(dpi)+(names?L"-names.png":L".png");
            AppearancePng(app.graphics,file,448,426,w.dpi,[&](auto dc){
                dc->Clear(D2D1::ColorF(0x5b789a));
                for(int source=0;source<4;++source){
                    folder.sourceDirectory=source?L"C:\\owned-fixture":L"";
                    folder.hasSourceShortcut=source==2;folder.hasDirectoryLink=source==3;
                    folder.name=L"新文件夹";folder.showItemCount=false;
                    board->positions[folder.key]={source,0,1,4};
                    for(int mode=0;mode<4;++mode)for(bool title:{false,true}){
                        folder.coverLayout=std::array{L"",L"grid-3x3",L"hero",L"app-drawer"}[mode];
                        folder.showFolderName=title;
                        auto rect=w.RootBounds(folder.key);auto cover=w.PreviewFolderCover(folder,rect);
                        int total=static_cast<int>(folder.items.size()),main=cover.MainCount(total);
                        report<<dpi<<','<<source<<','<<mode<<','<<title<<','<<names<<','<<main<<','<<cover.PreviewCount(total)
                              <<','<<cover.tile<<','<<cover.pitchY<<','<<cover.startY<<'\n';
                        consistent&=main==6&&cover.PreviewCount(total)==4&&cover.MainCount(7)==7&&cover.PreviewCount(7)==0;
                        expect(cover.names==(names&&(mode==0||mode==3))&&!cover.drawer,"Strip changed icon name policy");
                        for(int i=0;i<main;++i){
                            auto box=cover.Item(i,total);
                            expect(cover.HitMain((box.left+box.right)/2,(box.top+box.bottom)/2,total)==i&&
                                cover.Name(i).bottom<=cover.Cell(i+1).top,"Strip hit or label overlap");
                        }
                        auto last=cover.Corner();
                        expect(cover.HitMain((last.left+last.right)/2,(last.top+last.bottom)/2,total)==-1&&
                            w.Hit((last.left+last.right)/2,(last.top+last.bottom)/2)==folder.key,"Overflow lost expand hit");
                        if(mode==(source==0?1:0)&&title==(source!=0))w.PaintTile(dc,folder,rect,0);
                    }
                }
            });++images;
        }
        report.close();
        expect(consistent,"1x4 must have seven slots across all sources and caption settings");
        folder=original;
    }
    struct Type{std::wstring layout,id;int rows,columns,lines;};
    std::vector<Type> types{{L"",L"cover:standard",2,2,2},{L"grid-3x3",L"cover:grid-3x3",2,3,3},{L"row-3",L"cover:standard",1,3,1},{L"hero",L"cover:hero",2,3,3}};
    for(auto const &type:types)for(float step:{72.f,96.f,128.f,165.5f})for(float dpi:{96.f,120.f,144.f,168.f,192.f,216.f,240.f,288.f})for(bool names:{false,true}){
        folder.coverLayout=type.layout;board->positions[folder.key]={0,0,2,type.rows};board->stepX=board->stepY=step;w.dpi=dpi;
        app.model.preferences.Insert(L"collapsedFolderIconNames",JsonValue::CreateBooleanValue(names));
        auto rect=w.RootBounds(folder.key);auto cover=w.CoverLayout(folder,rect);auto body=NativeCardGeometry::FromAllocated(rect,2,static_cast<float>(type.rows));
        expect(cover.columns==type.columns&&cover.rows==type.lines,"Preview density changed its footprint");
        expect(std::abs(cover.bounds.left-body.left)<.001f&&std::abs(cover.bounds.bottom-body.bottom)<.001f,"Cover no longer shares card body geometry");
        expect(cover.names==(names&&type.layout!=L"grid-3x3"&&type.layout!=L"hero"),"Compact cover displayed child names or changed the global preference");
        expect(Bool(app.model.preferences,L"collapsedFolderIconNames")==names,"Dense cover modified the global name setting");
        auto caption=cover.Caption();expect(caption.bottom>caption.top&&caption.top>body.bottom&&w.Hit((caption.left+caption.right)/2,(caption.top+caption.bottom)/2)==folder.key,"Folder caption was hidden or lost its hit area");
        int capacity=type.columns*type.lines-(type.layout==L"hero"?3:0);
        for(int i=0;i<capacity;++i){auto slot=cover.Cell(i);
            expect(slot.left>=body.left&&slot.top>=body.top&&slot.right<=body.right+.001f&&slot.bottom<=body.bottom+.001f,"Preview icon escaped the rounded body");
            expect(cover.HitMain((slot.left+slot.right)/2,(slot.top+slot.bottom)/2,13)==(i<capacity-1?i:-1),"Preview click target differs from the painted slot");
        }
        for(int count:{0,1,capacity-1,capacity,capacity+3,2000}){
            expect(cover.MainCount(count)==(count<=capacity?count:capacity-1)&&cover.VisibleCount(count)==std::min(count,capacity+3),"Cover omitted, duplicated or requested hidden files");
        }
        auto corner=cover.Corner();expect(w.Hit((corner.left+corner.right)/2,(corner.top+corner.bottom)/2)==folder.key,"Expand target cannot be hit");
    }
    board->stepX=board->stepY=165.5f;w.dpi=192;w.materialPreview=true;
    for(int theme=0;theme<3;++theme){Preview70Theme::systemDark=theme==1;auto bg=D2D1::ColorF(theme==0?0x6daee2:theme==1?0x242629:0xffffff);
        AppearancePng(app.graphics,output+L"/square-types-"+std::to_wstring(theme)+L".png",694,375,192,[&](auto dc){dc->Clear(bg);
            NativePaint p(dc,app.graphics,theme==1);p.Text(L"2×2 网格 · 原有四格",{16,4,320,28},12,p.theme.Ink());p.Text(L"2×2 网格 · 新增九宫格",{347,4,678,28},12,p.theme.Ink());
            board->originY=24;folder.coverLayout=L"";folder.name=L"常用应用";board->positions[folder.key]={0,0,2,2};w.PaintTile(dc,folder,w.RootBounds(folder.key),0);
            folder.coverLayout=L"grid-3x3";folder.name=L"课外项目";board->positions[folder.key]={2,0,2,2};w.PaintTile(dc,folder,w.RootBounds(folder.key),0);
        });++images;
        AppearancePng(app.graphics,output+L"/primary-icon-"+std::to_wstring(theme)+L".png",710,352,192,[&](auto dc){
            dc->Clear(bg);board->originY=12;folder.coverLayout=L"hero";folder.name=L"主图标";
            board->positions[folder.key]={0,0,2,2};w.selected.clear();w.focusKey.clear();
            w.PaintTile(dc,folder,w.RootBounds(folder.key),0);
            board->positions[folder.key]={2,0,2,2};w.selected={folder.key};
            w.PaintTile(dc,folder,w.RootBounds(folder.key),0);w.selected.clear();
        });++images;
        folder.coverLayout=L"row-3";folder.name=L"AI model";board->positions[folder.key]={0,0,2,1};
        for(bool names:{false,true}){app.model.preferences.Insert(L"collapsedFolderIconNames",JsonValue::CreateBooleanValue(names));
            AppearancePng(app.graphics,output+L"/row-type-"+std::to_wstring(theme)+(names?L"-names.png":L".png"),363,210,192,[&](auto dc){dc->Clear(bg);NativePaint p(dc,app.graphics,theme==1);p.Text(L"1 行 × 2 列网格 · 3 图标位",{16,4,347,28},12,p.theme.Ink());w.PaintTile(dc,folder,w.RootBounds(folder.key),0);});++images;
        }
    }
    // Transparent rendering isolates the folder's own alpha from the test wallpaper.
    auto alpha=[&](std::wstring const &path,float x,float y){
        com_ptr<IWICBitmapDecoder> decoder;
        check_hresult(app.graphics.wic->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,
            WICDecodeMetadataCacheOnLoad,decoder.put()));
        com_ptr<IWICBitmapFrameDecode> frame;check_hresult(decoder->GetFrame(0,frame.put()));
        com_ptr<IWICFormatConverter> pixels;check_hresult(app.graphics.wic->CreateFormatConverter(pixels.put()));
        check_hresult(pixels->Initialize(frame.get(),GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,
            nullptr,0,WICBitmapPaletteTypeCustom));
        WICRect probe{static_cast<INT>(std::floor(x*w.dpi/96)),static_cast<INT>(std::floor(y*w.dpi/96)),1,1};
        BYTE sample[4]{};check_hresult(pixels->CopyPixels(&probe,4,4,sample));return static_cast<int>(sample[3]);
    };
    board->originX=50;board->originY=40;board->positions[folder.key]={0,0,2,2};w.dpi=192;
    for(bool dark:{false,true})for(bool drawer:{false,true}){
        Preview70Theme::systemDark=dark;folder.coverLayout=drawer?L"app-drawer":L"hero";
        auto layout=w.CoverLayout(folder,w.RootBounds(folder.key));auto rect=layout.bounds;
        auto path=output+L"/glass-"+(drawer?L"drawer-":L"primary-")+(dark?L"dark":L"light");
        float x=(rect.left+rect.right)/2,y=(rect.top+rect.bottom)/2;
        int normalEdge=0;
        for(bool selected:{false,true}){
            w.selected=selected?std::set<std::wstring>{folder.key}:std::set<std::wstring>{};
            auto file=path+(selected?L"-selected.png":L".png");
            AppearancePng(app.graphics,file,430,410,w.dpi,[&](auto dc){w.PaintTile(dc,folder,w.RootBounds(folder.key),0);});
            ++images;
            int tint=dark?133:117;
            expect(std::abs(alpha(file,x,rect.top+9)-tint)<=2,"Shadow or selection has changed the folder glass alpha");
            int nearEdge=alpha(file,rect.left-3,y),tail=alpha(file,rect.left-11,y);
            expect(nearEdge>tail&&tail>0&&alpha(file,rect.left-22,y)==0,"Folder shadow is missing or has a second exterior rim");
            int edge=alpha(file,x,rect.top+2.25f);
            if(selected)expect(edge>=normalEdge+12,"Selected glass did not thicken its one border");
            else normalEdge=edge;
        }
    }
    w.selected.clear();w.materialPreview=false;board->originX=16;board->originY=16;Preview70Theme::systemDark=false;
    // The top choices change cover style at the current grid footprint.
    for(auto const &type:types){folder.coverLayout=type.layout;board->positions[folder.key]={0,0,2,type.rows};w.folderId.clear();w.selected={folder.key};w.focusKey=folder.key;
        NativeDesktopMenu menu(w,{});JsonArray rows;menu.Extras(rows);int chosen=0,options=0;
        for(auto const &value:rows){auto row=value.GetObject();auto id=Str(row,L"id");if(Str(row,L"control")==L"folder-style"){++options;if(Bool(row,L"checked")){++chosen;expect(id==type.id,"Menu checked a layout with the same footprint but a different density");}}}
        expect(options==4&&chosen==1,"Folder menu lacks four cover choices or selects two covers");
        app.pipe.outgoing.clear();menu.Action(type.id);expect(!app.pipe.outgoing.empty(),"Layout menu did not dispatch");
        auto packet=JsonObject::Parse(to_hstring(app.pipe.outgoing.back()));expect(Str(packet,L"op")==L"folder-action"&&Str(packet,L"kind")==L"resize"&&Str(packet,L"folderId")==folder.folder&&Num(packet,L"columns")==2&&Num(packet,L"rows")==type.rows&&Str(packet,L"coverLayout")== (type.layout==L"row-3"?L"":type.layout),"Menu packet lost the independent density");
        int main=w.CoverLayout(folder,w.RootBounds(folder.key)).MainCount(static_cast<int>(folder.items.size()));
        for(int i=0;i<main;++i){auto box=w.CoverLayout(folder,w.RootBounds(folder.key)).Cell(i);auto point=MAKELPARAM(static_cast<int>((box.left+box.right)*w.dpi/192),static_cast<int>((box.top+box.bottom)*w.dpi/192));auto before=app.nextId;
            w.Message(WM_LBUTTONDBLCLK,0,point);expect(app.nextId==before+1&&w.folderId.empty(),"Preview double click expanded the folder or dispatched twice");
            auto opened=JsonObject::Parse(to_hstring(app.pipe.outgoing.back()));expect(Str(opened,L"op")==L"open"&&Str(opened,L"folder")==folder.folder&&Str(opened,L"key")==folder.items[i].key,"Preview launched an item from the wrong slot");
        }
        JsonObject drag=JsonObject::Parse(LR"({"board":"owned-types","folder":"owned","anchor":"item:0","keys":["item:0"]})");auto cover=w.CoverLayout(folder,w.RootBounds(folder.key));float x=(cover.bounds.left+cover.bounds.right)/2,y=(cover.bounds.top+cover.bounds.bottom)/2;
        expect(w.DropFolder(drag,x,y)==folder.folder,"Collapsed new cover cannot accept the same folder's returning file");
        w.folderId=folder.folder;w.columns=5;w.folderVisibleRows=4;w.scrollRow=0;w.panelRect={400,200,960,700};w.contentRect={424,264,936,676};w.panel.Size({1120,1000});
        NativeFolderMorph morph;expect(morph.Prepare(w,false),"New cover cannot prepare opening motion");peak=std::max(peak,morph.bytes);
        int mapped=0;for(auto const &item:morph.icons)if(item.mapped)++mapped;
        expect(mapped==cover.VisibleCount(static_cast<int>(folder.items.size()))&&morph.bytes<=8*1024*1024,"Morph ignored the new visible slots or exceeded its resource cap");
        morph.Animate(w,false);expect(morph.frame.clip.TryGetAnimationController(L"Size")&&w.folderMotion.TryGetAnimationController(L"Offset"),"New cover lost native expansion animation");morph.Release(w);
        expect(morph.Prepare(w,true),"New cover cannot prepare closing motion");morph.Animate(w,true);morph.Release(w);expect(morph.bytes==0&&morph.icons.empty(),"New cover retained closing surfaces");
        w.folderId.clear();w.selected.clear();w.focusKey.clear();w.OpenFolder(folder.key);expect(w.folderId==folder.folder&&w.selected.empty()&&w.focusKey.empty(),"New cover selected the first item on opening");w.ResetFolderMorph();w.ClearFileSelectionScene();w.folderId.clear();
    }
    board->gridColumns=8;board->gridRows=7;board->stepX=board->stepY=128;
    board->positions[folder.key]={0,0,2,2};folder.coverLayout=L"grid-3x3";w.dpi=96;
    if(NativeMotion(app.model)&&NativeMotion(app.model,true)){
        w.providerState->hwnd=w.hwnd;
        SetWindowLongPtrW(w.hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&w));
        w.selected={folder.key};w.focusKey=folder.key;
        NativeDesktopMenu menu(w,{});menu.Action(L"cover:hero");
        expect(w.folderStyleScene&&w.FolderResizeOwns(folder.key),"Cover style change lost the previous icon geometry");
        auto key=folder.items[0].key;
        auto &icon=w.folderStyleScene->pieces.at(key).icon;
        auto visual=icon.visual;
        auto size=icon.size;
        folder.coverLayout=L"hero";
        auto success=JsonObject::Parse(LR"({"ok":true})");
        auto complete=std::move(app.callbacks.at(app.nextId));app.callbacks.erase(app.nextId);complete(success);
        expect(w.folderStyleScene&&icon.visual==visual&&icon.size!=size&&
            icon.visual.TryGetAnimationController(L"Size"),"Cover style rebuilt its icon instead of moving it to its new slot");
        w.Message(WM_TIMER,Window::FolderStyleTimer,0);
        expect(!w.folderStyleScene&&!w.FolderResizeOwns(folder.key),"Cover style change retained animation surfaces");
        folder.coverLayout=L"grid-3x3";
    }
    auto original=board->positions[folder.key];
    auto sizes=NativeFolderResize::Sizes(*board,folder.key,original,false);
    auto drawerSizes=NativeFolderResize::Sizes(*board,folder.key,original,true);
    expect(sizes.size()==55&&drawerSizes.size()==28,"Resize footprints must use the actual 8 by 7 desktop grid");
    for(auto size:sizes){
        auto snap=NativeFolderResize::Closest(sizes,original,original,(size.w-original.w)*128.f,(size.h-original.h)*128.f,128,128);
        expect(NativeFolderResize::SameSize(size,snap)&&snap.x==original.x&&snap.y==original.y,"Drag missed a legal exact size");
    }
    board->positions[L"owned-neighbour"]={2,1,1,1};
    auto freeSizes=NativeFolderResize::Sizes(*board,folder.key,original,false);
    expect(freeSizes.size()<sizes.size()&&std::none_of(freeSizes.begin(),freeSizes.end(),[](auto r){return r.w>2&&r.h>1;}),
        "Resize options cover a neighbour");
    board->positions.erase(L"owned-neighbour");
    w.selected={folder.key};w.focusKey=folder.key;
    auto cover=w.CoverLayout(folder,w.RootBounds(folder.key));
    auto pointer=[&](float dx,float dy){return MAKELPARAM(static_cast<int>(cover.bounds.right-5+dx),static_cast<int>(cover.bounds.bottom-5+dy));};
    w.ShowFolderResizeGrip(folder.key);
    auto before=app.nextId;
    w.Message(WM_LBUTTONDOWN,0,pointer(0,0));
    expect(w.folderResize&&w.FolderResizeOwns(folder.key)&&!w.pressed,"Grip did not start a distinct resize gesture");
    auto key=folder.items[3].key;
    auto &piece=w.folderResize->scene->pieces.at(key);
    auto positionBefore=piece.icon.offset;
    auto visual=piece.icon.visual;
    auto &frame=w.folderResize->scene->frame;
    expect(frame.rim.Shapes().Size()==2&&frame.shadow.visual&&
        frame.shadow.visual.Brush().as<CompositionNineGridBrush>().IsCenterHollow(),
        "Resize shows two outlines or lost the exterior-only shadow");
    w.Message(WM_MOUSEMOVE,MK_LBUTTON,pointer(256,128));
    expect(w.folderResize->target.w==4&&w.folderResize->target.h==3&&app.nextId==before,"Resize did not snap or committed before release");
    expect(piece.icon.visual==visual&&piece.icon.offset!=positionBefore&&w.folderResize->scene->pieces.size()==folder.items.size(),
        "Snap replaced existing icons or omitted newly visible items");
    if(NativeMotion(app.model)&&NativeMotion(app.model,true)){
        expect(frame.clip.TryGetAnimationController(L"Size")&&frame.shadow.visual.TryGetAnimationController(L"Size")&&
            piece.icon.visual.TryGetAnimationController(L"Offset"),
            "Snap skipped compositor interpolation of the frame or file");
    }
    w.Message(WM_MOUSEMOVE,MK_LBUTTON,pointer(0,0));
    expect(piece.icon.visual==visual&&piece.icon.offset==positionBefore&&w.folderResize->target.w==2,
        "Reversing the drag rebuilt icons or did not return them to their original slots");
    w.Message(WM_CAPTURECHANGED,0,0);w.Message(WM_LBUTTONUP,0,pointer(256,128));
    expect(!w.folderResize&&app.nextId==before,"Lost capture committed a draft");
    w.Message(WM_LBUTTONDOWN,0,pointer(0,0));
    w.Message(WM_MOUSEMOVE,MK_LBUTTON,pointer(256,128));
    w.Message(WM_LBUTTONUP,0,pointer(256,128));
    expect(w.folderResize&&w.folderResize->saving&&app.nextId==before+1,"Mouse release did not send one layout request");
    auto request=JsonObject::Parse(to_hstring(app.pipe.outgoing.back()));
    expect(Str(request,L"kind")==L"resize"&&Str(request,L"folderId")==folder.folder&&Str(request,L"coverLayout")==L"grid-3x3"&&
        Num(request,L"columns")==4&&Num(request,L"rows")==3&&Num(request,L"menuRevision")==app.model.revision,
        "Resize request lost its footprint, cover type or revision");
    expect(NativeFolderResize::SameSize(board->positions[folder.key],original),"Visual draft mutated the saved placement");
    w.folderResize->settleUntil=GetTickCount64()+900;
    board->positions[folder.key]={0,0,4,3};w.ValidateFolderResize();
    expect(w.folderResize&&w.folderResize->confirmed&&w.FolderResizeOwns(folder.key),
        "A fast save interrupted the final compositor transition");
    w.Message(WM_TIMER,Window::FolderResizeTimer,0);
    expect(!w.folderResize&&!w.FolderResizeOwns(folder.key),"Committed layout retained the resize scene");
    board->positions[folder.key]=original;
    w.ShowFolderResizeGrip(folder.key);before=app.nextId;
    w.Message(WM_LBUTTONDOWN,0,pointer(0,0));
    w.Message(WM_MOUSEMOVE,MK_LBUTTON,pointer(512,384));
    expect(w.folderResize&&w.folderResize->target.w==6&&w.folderResize->target.h==5,
        "Actual grip input remained capped at four cells");
    w.Message(WM_LBUTTONUP,0,pointer(512,384));
    request=JsonObject::Parse(to_hstring(app.pipe.outgoing.back()));
    expect(app.nextId==before+1&&Str(request,L"kind")==L"resize"&&Num(request,L"columns")==6&&Num(request,L"rows")==5&&
        Str(request,L"coverLayout")==L"grid-3x3"&&NativeFolderResize::SameSize(board->positions[folder.key],original),
        "Large resize did not dispatch exactly one bounded draft without changing saved state");
    w.EndFolderResize(false);
    for(auto mode:{L"",L"grid-3x3",L"row-3",L"hero",L"app-drawer"})for(bool name:{false,true})for(bool count:{false,true}){
        folder.coverLayout=mode;folder.showFolderName=name;folder.showItemCount=count;
        board->positions[folder.key]={0,0,2,std::wstring_view(mode)==L"row-3"?1:2};
        std::wstring expected=name?folder.name:L"";
        if(count)expected+=(name?L" (":L"(")+std::to_wstring(folder.items.size())+L")";
        expect(folder.DesktopCaption()==expected,"Folder caption mixed the title and count settings");
        auto caption=w.CoverLayout(folder,w.RootBounds(folder.key)).Caption();
        float center=(caption.left+caption.right)/2,middle=(caption.top+caption.bottom)/2;
        expect((w.Hit(center,middle)==folder.key)==(name||count)&&
            (w.DropTarget(center,middle)==&folder)==(name||count),"Hidden caption still intercepts desktop input");
        for(auto action:{L"folder-names",L"folder-count"}){
            NativeDesktopMenu menu(w,{});JsonArray rows;menu.Extras(rows);
            bool names=std::wstring_view(action)==L"folder-names";
            auto label=names?(name?L"隐藏文件名":L"显示文件名"):(count?L"隐藏文件数量":L"显示文件数量");
            expect(std::any_of(rows.begin(),rows.end(),[&](auto const &value){
                auto row=value.GetObject();return Str(row,L"id")==action&&Str(row,L"label")==label;
            }),"Menu verb does not match the caption on the desktop");
            auto nextId=app.nextId;menu.Action(action);
            auto packet=JsonObject::Parse(to_hstring(app.pipe.outgoing.back()));
            expect(app.nextId==nextId+1&&Str(packet,L"folderId")==folder.folder&&Str(packet,L"kind")==action&&
                Bool(packet,L"show")==!(names?name:count),"Menu sent the opposite of its caption command");
        }
    }
    folder.showFolderName=folder.showItemCount=true;folder.coverLayout=L"grid-3x3";
    {
        NativeDesktopMenu menu(w,{});
        board->positions[folder.key]={0,0,3,2};
        JsonArray rows;menu.Extras(rows);
        expect(std::any_of(rows.begin(),rows.end(),[](auto const &value){
            auto row=value.GetObject();return Str(row,L"id")==L"cover:app-drawer"&&!Bool(row,L"enabled");
        }),"Odd width offered the app drawer");
        board->positions[folder.key]=original;
    }
    for(float dpi:{96.f,144.f,192.f})for(bool dark:{false,true}){
        w.dpi=dpi;Preview70Theme::systemDark=dark;
        board->originX=76;board->originY=55;
        NativeDesktopMenu menu(w,{});JsonArray rows;menu.Extras(rows);
        NativePopup popup(app);popup.kind=L"@magic/context-menu";popup.generic=true;popup.materialPreview=true;popup.dpi=dpi;popup.dark=dark;
        popup.packet=JsonObject::Parse(LR"({"data":{"menuStyle":"desktop"},"payload":{"contextDepth":0}})");
        popup.Data().Insert(L"rows",rows);
        float scale=dpi/96;RECT avoid{};
        auto setAvoid=[&]{
            auto cover=w.CoverLayout(folder,w.RootBounds(folder.key));
            auto body=cover.bounds;
            avoid={static_cast<LONG>(std::floor(body.left*scale)),static_cast<LONG>(std::floor(body.top*scale)),
                static_cast<LONG>(std::ceil(body.right*scale)),static_cast<LONG>(std::ceil(cover.Caption().bottom*scale))};
            JsonObject bounds;
            Put(bounds,L"left",avoid.left);Put(bounds,L"top",avoid.top);
            Put(bounds,L"right",avoid.right);Put(bounds,L"bottom",avoid.bottom);
            popup.packet.GetNamedObject(L"payload").Insert(L"contextAvoidFolder",bounds);
        };
        setAvoid();
        auto placement=[&](float width,float height){
            RECT desktop{0,0,static_cast<LONG>(width*scale),static_cast<LONG>(height*scale)};
            auto area=popup.FitContextWork(desktop);
            expect(area.has_value(),"Folder context has no placement in usable space");
            auto host=popup.ContextBounds({avoid.right-6,avoid.bottom-25},*area);
            RECT overlap{};expect(!IntersectRect(&overlap,&host,&avoid),"Menu envelope covers the folder or resize grip");
            popup.BuildContextRows();
            expect(popup.rows[0].rect.top==popup.rows[3].rect.top&&popup.rows[0].rect.right<popup.rows[1].rect.left,
                "Cover choices are not laid out side by side");
            return host;
        };
        auto render=[&](std::wstring file){
            auto host=placement(760,800);
            w.materialPreview=true;
            AppearancePng(app.graphics,output+L"/"+file,760,800,dpi,[&](auto dc){
                dc->Clear(D2D1::ColorF(dark?0x303a48:0x8db9da));w.PaintTile(dc,folder,w.RootBounds(folder.key),0);
                D2D1_MATRIX_3X2_F old;dc->GetTransform(&old);
                dc->SetTransform(D2D1::Matrix3x2F::Translation(host.left/scale+popup.contentX,host.top/scale+popup.contentY)*old);
                popup.PaintContext(dc);
            });++images;w.materialPreview=false;
        };
        render((dark?L"resize-menu-dark-":L"resize-menu-light-")+std::to_wstring(static_cast<int>(dpi))+L".png");
        if(!dark&&dpi==96){
            folder.showFolderName=false;JsonArray countOnly;menu.Extras(countOnly);
            popup.Data().Insert(L"rows",countOnly);render(L"resize-menu-name-hidden-light-96.png");
            folder.showFolderName=true;popup.Data().Insert(L"rows",rows);
        }
        placement(760,355);
        placement(370,580);
        expect(popup.ContextOverflows(),"Constrained folder menu did not remain scrollable");
        popup.ScrollContext(popup.contextTotal-popup.ContextViewport());
        expect(!popup.rows.back().offscreen,"Could not reach the last menu action");
        board->originX=505;board->originY=528;setAvoid();
        auto above=placement(760,800);
        float center=above.left+(above.right-above.left)*.5f;
        expect(above.bottom<=avoid.top&&avoid.top-above.bottom<=40*scale&&center>=avoid.left&&center<=avoid.right,
            "The lower-right folder menu escaped horizontally instead of appearing above the folder");
        if(dpi==96&&!dark)render(L"resize-menu-bottom-right-light-96.png");
    }
    Preview70Theme::systemDark=false;
    app.callbacks.clear();app.pipe.outgoing.clear();DestroyWindow(w.hwnd);w.hwnd=nullptr;
    std::ofstream(std::filesystem::path(output)/L"checks.json")<<"{\"allPass\":true,\"checks\":"<<checks<<",\"images\":"<<images<<",\"peakMorphBytes\":"<<peak<<",\"visibleWindowsCreated\":false,\"formalDesktopLoaded\":false,\"realFileOperations\":false}";
    return 0;
}
