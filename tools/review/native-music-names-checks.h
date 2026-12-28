#pragma once
inline int CheckMusicNames(std::wstring const &output){
    std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.synthetic=true;app.model.preferences=JsonObject{};
    int checks=0,images=0;auto expect=[&](bool pass,char const *name){if(!pass){std::ofstream file(std::filesystem::path(output)/L"failure.txt");file<<checks<<" "<<name;throw std::runtime_error(name);}++checks;};
    NativeShell shell(app,false);NativeBar bar(app,shell,L"owned",false);bar.iconSize=16;bar.width=296;bar.height=32;bar.padding=8;bar.settings=JsonObject{};bar.data=JsonObject{};
    auto music=JsonObject::Parse(LR"({"id":"music","nativeModule":"magic.music","type":"Music","playing":true,"hasPlayer":true,"enabled":true,"canPlay":true,"canPause":true,"canPrevious":true,"canNext":true,"lyricsText":"沿着微光，慢慢走向远方"})");
    PopupRow musicRow;musicRow.id=musicRow.key=L"music";musicRow.rect={0,0,296,32};bar.entries={music};bar.rows={musicRow};
    expect(bar.ItemWidth(music)==296,"Music slot is not fixed width");
    expect(bar.MediaButtonAt(0,16,16)==1&&bar.MediaButtonAt(0,115,16)==-1,"Playing music hit regions overlap lyrics");
    music.Insert(L"playing",JsonValue::CreateBooleanValue(false));
    for(int i:{0,1,2}){auto r=NativeMusicLayout::Button(i,296,32);expect(bar.MediaButtonAt(0,(r.left+r.right)/2,16)==(i==1?1:-1),"Only playback toggle belongs inline; title opens source panel");}
    music.Insert(L"canPrevious",JsonValue::CreateBooleanValue(false));auto prev=NativeMusicLayout::Button(0,296,32);expect(bar.MediaButtonAt(0,(prev.left+prev.right)/2,16)==-1,"Disabled previous action is hittable");music.Insert(L"canPrevious",JsonValue::CreateBooleanValue(true));
    Board board;board.id=L"owned";board.originX=20;board.originY=50;board.stepX=110;board.stepY=110;
    Tile folder;folder.key=L"folder";folder.folder=L"folder-owned";folder.name=L"常用应用";
    std::vector<std::pair<std::wstring,std::wstring>> apps={{L"文件资源管理器",L"explorer.exe"},{L"浏览器",L"msedge.exe"},{L"音乐播放器",L"QQMusic.exe"},{L"设置",L"SystemSettings.exe"},{L"文档",L"WINWORD.exe"}};
    for(auto const &[name,target]:apps){Tile child;child.key=L"item-"+std::to_wstring(folder.items.size());child.name=name;child.target=target;folder.items.push_back(child);}
    Tile file;file.key=L"file";file.name=L"项目说明文档";file.target=L"WINWORD.exe";board.tiles={folder,file};board.positions[folder.key]={0,0,2,2};board.positions[file.key]={3,0,1,1};app.model.boards.push_back(board);
    Window window(app,L"owned");window.width=800;window.height=600;window.root=app.graphics.compositor.CreateContainerVisual();window.pageLayer=app.graphics.compositor.CreateContainerVisual();window.root.Children().InsertAtTop(window.pageLayer);window.labelBackground.valid=true;
    for(int cols:{2,4})for(int rows:{2,4}){
        NativeFolderCover::Layout<D2D1_RECT_F> cover({0,0,cols*100.f,rows*100.f},cols,rows,true);
        for(int i=0;i<cover.Capacity();i++){auto label=cover.Name(i);expect(label.bottom<=cover.Caption().top+.01f,"Collapsed label collides with outer caption");if(i+1<cover.Capacity()&&i/cols==(i+1)/cols){auto other=cover.Name(i+1);expect(label.right<=other.left,"Collapsed icon names overlap horizontally");}}
        auto label=cover.Name(0);expect(cover.HitMain((label.left+label.right)/2,(label.top+label.bottom)/2,cover.Capacity())==0,"Visible folder name is not clickable");
    }
    app.model.preferences.Insert(L"desktopIconNames",JsonValue::CreateBooleanValue(false));window.SyncDesktopName(L"file");expect(window.desktopNameSurface&&window.desktopNameBytes>0&&window.desktopNameBytes<=512*1024,"Hovered name surface missing or exceeds limit");
    auto draws=window.desktopNameDraws;auto surface=window.desktopNameSurface;for(int i=0;i<50;i++)window.SyncDesktopName(L"file");expect(draws==window.desktopNameDraws&&surface==window.desktopNameSurface,"Same-icon pointer motion repaints name");
    window.SyncDesktopName(L"folder");expect(!window.desktopNameSurface&&!window.desktopNameBytes,"Folder hover retained ordinary name surface");
    window.SyncDesktopName(L"file");window.dragging=true;window.SyncDesktopName(L"file");expect(!window.desktopNameSurface,"Dragging retained hover name");window.dragging=false;
    window.SyncDesktopName(L"file");app.model.preferences.Insert(L"desktopIconNames",JsonValue::CreateBooleanValue(true));window.SyncDesktopName(L"file");expect(!window.desktopNameSurface&&!window.desktopNameBytes,"Setting change retained duplicate label");
    for(float dpi:{96.f,144.f,192.f,288.f})for(int origin:{0,-1920}){
        float scale=dpi/96;RECT work{origin,0,origin+static_cast<LONG>(1200*scale),static_cast<LONG>(800*scale)};int width=static_cast<int>(400*scale),gap=static_cast<int>(std::ceil(2*scale));
        auto right=NativeContextMotion::ChildX(origin+static_cast<int>(30*scale),origin+static_cast<int>(250*scale),width,work,scale);expect(!right.flipped&&right.x==origin+static_cast<int>(250*scale)+gap,"Right submenu gap differs from final width placement");
        auto left=NativeContextMotion::ChildX(origin+static_cast<int>(850*scale),origin+static_cast<int>(1070*scale),width,work,scale);expect(left.flipped&&left.x+width==origin+static_cast<int>(850*scale)-gap,"Left submenu retains stale preferred-width gap");
    }
    auto menuRows=[](std::vector<std::wstring> const &labels){
        std::map<std::wstring,std::wstring> glyphs={{L"恢复默认值",L"refresh"},{L"CPU",L"LuCpu"},{L"GPU",L"LuCpu"},{L"窗口标题",L"IoDesktopOutline"},{L"存储",L"BsDeviceHdd"},{L"当前应用",L"IoDesktopOutline"},{L"电池",L"MagicBatteryNormal10"},{L"电源",L"IoPower"},{L"音乐",L"MagicMusicNote"},{L"回收站",L"PiTrashDuotone"},{L"开始",L"BsWindows"},{L"快捷设置",L"LuSettings2"},{L"蓝牙",L"TbBluetooth"},{L"内存",L"FaMemory"},{L"时间",L"IoTimeOutline"},{L"输入法",L"BsKeyboard"},{L"通知",L"IoNotificationsOutline"},{L"网络",L"FaWifi"},{L"网速",L"FaWifi"},{L"系统托盘",L"IoChevronDownCircleOutline"},{L"显示桌面",L"FaComputer"},{L"锁定工具栏",L"lock"},{L"任务管理器",L"chart"},{L"临时显示Windows任务栏",L"shield"},{L"Windows 设置",L"BsWindows"},{L"magic视界设置",L"settings"}};
        JsonArray result;for(auto const &label:labels){JsonObject row;Put(row,L"id",label);Put(row,L"label",label);Put(row,L"detail",glyphs.contains(label)?glyphs.at(label):L"apps");if(label==L"模块")Put(row,L"control",std::wstring(L"submenu"));result.Append(row);}return result;
    };
    for(bool dark:{false,true})for(float dpi:{96.f,192.f}){
        Preview70Theme::systemDark=dark;bar.dark=dark;bar.dpi=dpi;window.dpi=dpi;window.labelBackground.available=true;window.labelBackground.background=dark?RGB(40,45,55):RGB(210,200,185);
        std::wstring suffix=(dark?L"dark-":L"light-")+std::to_wstring(static_cast<int>(dpi));
        auto backdrop=[&](auto c,float w,float h){NativePaint p(c,app.graphics,dark);p.Fill({0,0,w,h},D2D1::ColorF(dark?0x282d37:0xd2c8b9),0);};
        AppearancePng(app.graphics,output+L"/music-"+suffix+L".png",700,350,dpi,[&](auto c){backdrop(c,700,350);NativePaint p(c,app.graphics,dark);p.Text(L"音乐组件 · 状态对照",{20,12,680,46},20,p.theme.Ink(),600);
            std::vector<std::pair<std::wstring,std::wstring>> states={{L"播放 · 短歌词",L"沿着微光，慢慢走向远方"},{L"播放 · 完整利用剩余宽度",L"Let the morning light guide us home"},{L"播放 · 超宽后才省略",L"沿着微光慢慢走向远方，越过山丘与原野，让这一刻的风声留在心里"},{L"暂停 · 标题打开播放源面板",L""},{L"播放 · 暂无匹配歌词",L""},{L"没有媒体会话",L""}};
            for(int i=0;i<6;i++){float y=58+i*46.f;p.Text(states[i].first,{20,y,315,y+32},13,p.theme.Ink());music.Insert(L"hasPlayer",JsonValue::CreateBooleanValue(i!=5));music.Insert(L"playing",JsonValue::CreateBooleanValue(i!=3&&i!=5));Put(music,L"lyricsText",states[i].second);p.Fill({330,y,626,y+32},p.theme.Raised(),7);c->SetTransform(D2D1::Matrix3x2F::Translation(330,y));bar.PaintToolbarItem(c,0);c->SetTransform(D2D1::IdentityMatrix());}
        });++images;
        AppearancePng(app.graphics,output+L"/names-"+suffix+L".png",800,640,dpi,[&](auto c){backdrop(c,800,640);NativePaint p(c,app.graphics,dark);p.Text(L"图标名称 · 状态对照",{20,10,780,44},20,p.theme.Ink(),600);
            for(int i=0;i<2;i++){bool names=i==1;app.model.preferences.Insert(L"collapsedFolderIconNames",JsonValue::CreateBooleanValue(names));p.Text(names?L"大文件夹名称开启":L"大文件夹名称关闭（默认）",{20+i*270.f,48,290+i*270.f,76},13,p.theme.Ink());window.PaintTile(c,folder,{20+i*270.f,84,260+i*270.f,324},0);}
            p.Text(L"展开后始终显示",{566,48,790,76},13,p.theme.Ink());p.Material({566,84,780,324},NativeMaterial::Panel,false,14);window.PaintTile(c,folder.items[0],{580,130,676,224},0,true);window.PaintTile(c,folder.items[1],{680,130,776,224},1,true);
            for(int i=0;i<3;i++){float x=35+i*260.f;p.Text(i==0?L"桌面名称开启（默认）":i==1?L"桌面名称关闭":L"关闭后 · 鼠标悬停",{x,365,x+240,400},13,p.theme.Ink());app.model.preferences.Insert(L"desktopIconNames",JsonValue::CreateBooleanValue(i==0));D2D1_RECT_F r{x+55,430,x+165,540};window.PaintTile(c,file,r,0);if(i==2){window.PaintDesktopName(c,file,r,window.RootUnit());p.Icon(L"next",{r.right-8,r.top+18,r.right+12,r.top+38},p.theme.Ink());}}
            p.Text(L"两项开关独立生效；小缩略预览组保持预览，文件夹外侧名称保持显示。",{20,580,780,616},12,p.theme.Muted());
        });++images;
        for(bool flip:{false,true}){
            NativePopup parent(app),child(app);auto prepare=[&](NativePopup &popup,JsonArray values){popup.kind=L"@magic/context-menu";popup.dark=dark;popup.dpi=dpi;popup.materialPreview=true;popup.packet=JsonObject::Parse(LR"({"data":{"menuStyle":"toolbar"},"payload":{}})");popup.Data().Insert(L"rows",values);popup.LayoutContext(860,516,200);popup.BuildContextRows();popup.contextIcon=[&,p=&popup](ID2D1DeviceContext *c,std::wstring const &id,D2D1_RECT_F rect){for(auto const &row:p->rows)if(row.id==id)return bar.toolbarSvg.Draw(c,row.detail,rect,Preview70Theme{dark}.Muted());return false;};};
            prepare(parent,menuRows({L"模块",L"锁定工具栏",L"任务管理器",L"临时显示Windows任务栏",L"Windows 设置",L"magic视界设置"}));
            prepare(child,menuRows({L"恢复默认值",L"CPU",L"GPU",L"窗口标题",L"存储",L"当前应用",L"电池",L"电源",L"音乐",L"回收站",L"开始",L"快捷设置",L"蓝牙",L"内存",L"时间",L"输入法",L"通知",L"网络",L"网速",L"系统托盘",L"显示桌面"}));
            expect(child.contextColumns==2,"Menu fixture must exercise multi-column placement");int px=flip?650:30;auto side=NativeContextMotion::ChildX(px,px+200,static_cast<int>(child.width),{0,0,880,640},1);expect(side.flipped==flip,"Menu fixture opened on wrong side");
            AppearancePng(app.graphics,output+L"/menu-"+(flip?L"left-":L"right-")+suffix+L".png",880,640,dpi,[&](auto c){backdrop(c,880,640);NativePaint p(c,app.graphics,dark);p.Text(flip?L"右侧空间不足 → 紧贴向左展开":L"右侧空间足够 → 紧贴向右展开",{20,8,860,45},18,p.theme.Ink(),600);c->SetTransform(D2D1::Matrix3x2F::Translation(static_cast<float>(px),60));parent.PaintContext(c);c->SetTransform(D2D1::Matrix3x2F::Translation(static_cast<float>(side.x),60));child.PaintContext(c);c->SetTransform(D2D1::IdentityMatrix());});++images;
        }
    }
    window.ClearDesktopName();JsonObject report;Put(report,L"checks",static_cast<double>(checks));Put(report,L"images",static_cast<double>(images));report.Insert(L"allPass",JsonValue::CreateBooleanValue(true));Put(report,L"scope",std::wstring(L"Actual native painters with owned fixtures, bounded compositor objects, no HWND or live desktop switch."));std::ofstream fileOut(std::filesystem::path(output)/L"report.json");fileOut<<to_string(report.Stringify());return 0;
}
