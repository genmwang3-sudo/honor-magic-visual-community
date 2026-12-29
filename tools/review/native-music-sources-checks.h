#pragma once
#include <iomanip>
inline int CheckMusicSources(std::wstring const &output){
    std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.synthetic=true;app.model.preferences=JsonObject{};
    int checks=0,images=0;auto expect=[&](bool pass,char const *name){if(!pass)throw std::runtime_error(name);++checks;};
    auto data=[](int count){JsonObject result;result.Insert(L"nativeMusicView",JsonValue::CreateBooleanValue(true));JsonArray rows;
        if(!count){auto empty=JsonObject::Parse(LR"({"id":"music-empty","label":"暂无播放源","detail":"打开音乐或视频应用后，会在这里显示","enabled":false})");rows.Append(empty);}
        for(int i=0;i<count;++i){auto id=L"owned-"+std::to_wstring(i);for(auto action:{L"source",L"play",L"previous",L"next",L"pin"}){
            std::wstring part=action;JsonObject row;Put(row,L"id",L"music-"+part+L":"+id);Put(row,L"control",L"music-"+part);
            Put(row,L"label",part==L"source"?(i==0?L"窗外的微光，慢慢映亮回家的路":i==1?L"尚未播放的歌曲标题":L"这是一段很长的歌曲标题，超出空间时应该使用省略号而不是遮住右边的固定图标"):part);
            Put(row,L"detail",i==0?L"示例歌手 · Music Player":i==1?L"示例歌手 · Video Player":L"另一播放源 · Browser");
            row.Insert(L"active",JsonValue::CreateBooleanValue(i==0&&(part==L"source"||part==L"pin")));row.Insert(L"enabled",JsonValue::CreateBooleanValue(!(i==2&&part==L"previous")));
            row.Insert(L"playing",JsonValue::CreateBooleanValue(i!=1));rows.Append(row);
        }}result.Insert(L"rows",rows);return result;
    };
    {
        NativePopup panel(app);panel.kind=L"@magic/media-popup";panel.width=480;panel.height=330;panel.dpi=96;
        panel.packet=JsonObject::Parse(LR"({"payload":{}})");panel.packet.Insert(L"data",data(3));panel.BuildRows();
        panel.token=L"owned-music-popup";
        panel.hwnd=CreateWindowExW(WS_EX_NOACTIVATE,L"STATIC",L"",WS_POPUP,0,0,480,330,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        if(!panel.hwnd)throw_last_error();
        auto point=[&](size_t index){
            auto r=panel.rows.at(index).rect;
            return MAKELPARAM(static_cast<int>((r.left+r.right)/2),static_cast<int>((r.top+r.bottom)/2));
        };
        auto request=[&](std::wstring_view id,std::wstring_view destination){
            expect(app.pipe.outgoing.size()==1,"Music gesture did not send exactly one request");
            auto sent=JsonObject::Parse(to_hstring(app.pipe.outgoing.back()));auto result=sent.GetNamedObject(L"result");
            expect(Str(sent,L"op")==L"popup-command"&&Str(sent,L"token")==panel.token&&Str(result,L"id")==id&&
                Str(result,L"destination")==destination,"Music gesture routed a different source or operation");
            app.pipe.outgoing.clear();
        };
        for(size_t index:{0u,5u}){
            auto at=point(index);panel.MusicPointer(WM_LBUTTONDOWN,0,at);panel.MusicPointer(WM_LBUTTONUP,0,at);
            request(panel.rows[index].id,L"");
        }
        panel.Key(VK_RETURN);request(L"music-source:owned-1",L"");
        panel.MusicPointer(WM_LBUTTONDOWN,0,point(5));panel.MusicPointer(WM_MOUSEMOVE,MK_LBUTTON,point(10));panel.MusicPointer(WM_LBUTTONUP,0,point(10));
        request(L"music-source:owned-1",L"music-source:owned-2");
        panel.MusicPointer(WM_LBUTTONDOWN,0,point(0));panel.MusicPointer(WM_MOUSEMOVE,MK_LBUTTON,point(10));panel.MusicPointer(WM_LBUTTONUP,0,point(10));
        panel.MusicPointer(WM_LBUTTONDOWN,0,point(5));panel.MusicPointer(WM_KEYDOWN,VK_ESCAPE,0);panel.MusicPointer(WM_LBUTTONUP,0,point(5));
        panel.MusicPointer(WM_LBUTTONDOWN,0,point(5));panel.MusicPointer(WM_LBUTTONUP,0,point(10));
        expect(app.pipe.outgoing.empty(),"Pinned drag, cancellation or release on another source produced a command");
        panel.Activate(4);request(L"music-pin:owned-0",L"");
        panel.Activate(6);request(L"music-play:owned-1",L"");
    }
    for(float dpi:{96.f,144.f,192.f})for(bool dark:{false,true}){
        Preview70Theme::systemDark=dark;NativePopup panel(app);panel.kind=L"@magic/media-popup";panel.width=480;panel.height=380;panel.dpi=dpi;panel.dark=dark;panel.materialPreview=true;
        panel.packet=JsonObject::Parse(LR"({"data":{},"payload":{}})");panel.packet.Insert(L"data",data(3));panel.BuildRows();panel.height=panel.FunctionalHeight({0,0,3000,2160},dpi/96);panel.BuildRows();
        expect(panel.rows.size()==15,"Each source must retain five distinct command regions");expect(panel.functionalOverflow==0,"Three sources unexpectedly scroll");
        expect(panel.functionalTop==58&&panel.rows.front().rect.top==panel.functionalTop,"Music panel retained the removed help-text space");
        for(int group=0;group<3;group++){
            auto const &source=panel.rows[group*5];auto const &play=panel.rows[group*5+1];auto const &previous=panel.rows[group*5+2];auto const &next=panel.rows[group*5+3];auto const &pin=panel.rows[group*5+4];
            expect(play.rect.right<=previous.rect.left&&previous.rect.right<=next.rect.left&&next.rect.right<=source.rect.left&&source.rect.right<=pin.rect.left,"Music controls overlap or order differs");
            for(int offset=0;offset<5;offset++){int index=group*5+offset;auto rect=panel.rows[index].rect;
                expect(panel.Hit((rect.left+rect.right)/2,(rect.top+rect.bottom)/2)==(panel.rows[index].enabled?index:-1),"Paint bounds and mouse hit bounds differ");
                expect(rect.left>=18&&rect.right<=panel.width-18&&rect.top>=panel.functionalTop&&rect.bottom<=panel.functionalBottom,"Source row escapes content bounds");
            }
        }
        auto suffix=(dark?L"dark-":L"light-")+std::to_wstring(static_cast<int>(dpi));
        AppearancePng(app.graphics,output+L"/music-sources-"+suffix+L".png",panel.width,panel.height,dpi,[&](auto c){NativePaint p(c,app.graphics,dark);p.Fill({0,0,panel.width,panel.height},D2D1::ColorF(dark?0x332b32:0xbda898),0);panel.PaintPreview70(c);});++images;
        panel.packet.Insert(L"data",data(32));panel.height=360;panel.BuildRows();expect(panel.functionalOverflow>0,"Many sources must scroll");panel.scroll=999;panel.BuildRows();
        expect(panel.rows.back().rect.bottom<=panel.functionalBottom+.1f,"Last source cannot be reached by scrolling");expect(panel.Hit(100,panel.functionalTop-4)==-1,"Clipped row catches header clicks");
        panel.packet.Insert(L"data",data(0));panel.scroll=0;panel.BuildRows();panel.height=panel.FunctionalHeight({0,0,3000,2160},dpi/96);panel.BuildRows();expect(panel.height>=164&&panel.functionalOverflow==0,"Empty state does not fit");
        if(dpi==192){AppearancePng(app.graphics,output+L"/music-empty-"+suffix+L".png",panel.width,panel.height,dpi,[&](auto c){NativePaint p(c,app.graphics,dark);p.Fill({0,0,panel.width,panel.height},D2D1::ColorF(dark?0x332b32:0xbda898),0);panel.PaintPreview70(c);});++images;}
    }
    {
        NativePopup measured(app);measured.kind=L"@magic/media-popup";auto content=data(1);
        auto source=content.GetNamedArray(L"rows").GetAt(0).GetObject();source.Insert(L"label",JsonValue::CreateStringValue(std::wstring(23,L'音')));
        measured.packet=JsonObject{};measured.packet.Insert(L"data",content);measured.width=measured.MusicWidth();measured.height=200;measured.BuildRows();
        com_ptr<ID2D1DeviceContext> dc;check_hresult(app.graphics.d2d->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,dc.put()));NativePaint p(dc.get(),app.graphics,false);
        expect(measured.rows[0].rect.right-measured.rows[0].rect.left>=NativeCardTextWidth(p,Str(source,L"label"),NativePanelType::Body,500),"Measured music panel did not reserve its actual source title insets");
    }
    auto appendEditor=[](JsonArray const &controls){
        auto add=[&](std::wstring id,std::wstring label,std::wstring control){
            JsonObject row;Put(row,L"id",id);Put(row,L"label",label);Put(row,L"control",control);
            row.Insert(L"enabled",JsonValue::CreateBooleanValue(true));controls.Append(row);
        };
        add(L"music-edit",L"编辑顶栏文本",L"music-edit");
        add(L"music-custom-text",L"顶栏自定义文本",L"text");
        add(L"music-custom-fallback",L"仅无播放源时生效",L"music-setting");
        add(L"music-custom-always",L"始终生效",L"music-setting");
        add(L"music-custom-auto-width",L"根据实际文本调整宽度",L"toggle");
        add(L"music-custom-text-limit",L"文字上限",L"range");
        add(L"music-custom-preview",L"预览",L"music-preview");
        add(L"music-show-application-audio",L"显示应用音频",L"toggle");
    };
    {
        NativePopup editor(app);editor.kind=L"@magic/media-popup";editor.width=480;editor.height=460;
        auto content=data(1);auto controls=content.GetNamedArray(L"rows");
        appendEditor(controls);
        Put(content,L"musicCustomText",std::wstring(L"已保存的文字"));
        editor.packet=JsonObject{};editor.packet.Insert(L"data",content);editor.token=L"owned-music-editor";
        editor.hwnd=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,L"STATIC",L"",WS_POPUP,-30000,-30000,480,460,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        if(!editor.hwnd)throw_last_error();
        auto index=[&](std::wstring_view id){auto found=std::find_if(editor.rows.begin(),editor.rows.end(),[&](auto const &row){return row.id==id;});return static_cast<int>(found-editor.rows.begin());};
        editor.musicSubmittedText=Str(content,L"musicCustomText");editor.width=editor.MusicWidth();
        editor.BuildRows();editor.height=editor.FunctionalHeight({0,0,3840,2160},1);editor.BuildRows();
        auto fixedWidth=editor.width;editor.musicEditing=true;expect(editor.MusicWidth()==fixedWidth,"Editor changed its measured base width");editor.musicEditing=false;
        auto editIndex=index(L"music-edit");auto bounds=editor.rows[editIndex].rect;
        auto material=editor.MaterialBounds();
        expect(bounds.top-material.top==material.right-bounds.right&&bounds.top-material.top==8,"Header edit button has unequal visible-edge insets");
        expect(editor.Hit((bounds.left+bounds.right)/2,(bounds.top+bounds.bottom)/2)==editIndex,"Music editor header has no working hit target");
        editor.Activate(editIndex);expect(editor.musicEditing,"Pencil activation did not expand the editor");
        editor.height=editor.FunctionalHeight({0,0,3840,2160},1);editor.BuildRows();
        auto input=editor.EnsureInput(editor.rows[index(L"music-custom-text")]);
        wchar_t value[64]{};GetWindowTextW(input,value,64);expect(std::wstring(value)==L"已保存的文字","Editor did not read its saved text");
        SetWindowTextW(input,L"Native 原生输入");editor.BuildRows();
        GetWindowTextW(input,value,64);expect(std::wstring(value)==L"Native 原生输入","Source refresh overwrote an active draft");
        editor.visible=true;SetWindowLongPtrW(editor.hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&editor));
        NativePopup::Proc(editor.hwnd,WM_COMMAND,MAKEWPARAM(0,EN_CHANGE),reinterpret_cast<LPARAM>(input));
        editor.visible=false;
        expect(editor.musicDirty&&app.pipe.outgoing.empty(),"Typing did not coalesce into a bounded save");
        NativePopup::Proc(editor.hwnd,WM_TIMER,NativePopup::MusicSaveTimer,0);
        expect(app.pipe.outgoing.size()==1,"Text did not autosave without a save button");app.pipe.outgoing.clear();
        editor.composingInputs.insert(input);SetWindowTextW(input,L"输入法草稿");editor.ScheduleMusicSave(true);
        expect(app.pipe.outgoing.empty(),"An unfinished IME composition was saved");editor.composingInputs.erase(input);SetWindowTextW(input,L"Native 原生输入");
        editor.Activate(index(L"music-custom-always"));
        expect(app.pipe.outgoing.size()==1,"Mode selection did not commit text and mode together");
        auto request=JsonObject::Parse(to_hstring(app.pipe.outgoing.back()));auto result=request.GetNamedObject(L"result");
        expect(Str(result,L"id")==L"music-custom-text"&&Str(result,L"text")==L"Native 原生输入"&&Bool(result,L"always"),"Save omitted the native input or mode");app.pipe.outgoing.clear();
        editor.ScheduleMusicSave(true);expect(app.pipe.outgoing.empty(),"An unchanged mode or text wrote twice");
        SetWindowTextW(input,L"最后一次输入");editor.ScheduleMusicSave();editor.Key(VK_ESCAPE);
        expect(!editor.musicEditing&&app.pipe.outgoing.size()==1&&!editor.musicDirty,"Collapsing lost the pending final edit");app.pipe.outgoing.clear();
        expect(std::none_of(editor.rows.begin(),editor.rows.end(),[](auto const &r){return r.id==L"music-custom-save"||r.id==L"music-custom-clear"||r.id==L"music-custom-reset";}),"Removed footer commands remain in the native panel");
        for(bool dark:{false,true})for(float dpi:{96.f,144.f,192.f,288.f}){
            editor.dark=dark;editor.dpi=dpi;editor.musicEditing=true;editor.scroll=0;editor.BuildRows();
            editor.height=editor.FunctionalHeight({0,0,3840,2160},dpi/96);
            editor.BuildRows();
            // High DPI can constrain the glass surface to a single section. Walk each
            // reachable scroll stop and require every control to fit in full at least once.
            std::set<std::wstring> visible;
            const int last=static_cast<int>(std::ceil(editor.functionalOverflow/56));
            for(int step=0;step<=last;++step){
                editor.scroll=step;editor.BuildRows();
                expect(editor.scroll==step,"Unreachable music scroll stop");
                for(auto const &item:editor.rows){
                    if(item.rect.bottom<=item.rect.top||item.rect.top<editor.functionalTop||item.rect.bottom>editor.functionalBottom)continue;
                    expect(!item.offscreen,"Editor control inside viewport is incorrectly hidden");
                    visible.insert(item.id);
                }
            }
            expect(visible.contains(L"music-custom-always"),"Editor last mode control is clipped");
            for(auto id:{L"music-custom-text",L"music-custom-fallback",L"music-custom-auto-width",L"music-custom-text-limit",L"music-custom-preview",L"music-show-application-audio"})
                expect(visible.contains(id),"Music control never fits the scrollable viewport");
            auto const &audio=editor.rows[index(L"music-show-application-audio")];
            expect(!audio.offscreen&&!editor.functionalFrames.empty()&&editor.functionalFrames.back().label==L"music-editor-audio","Missing final audio section");
            auto footer=editor.functionalFrames.back().rect;
            expect(audio.rect.top==footer.top+4&&audio.rect.bottom==footer.bottom-4&&audio.rect.top>=editor.functionalTop&&audio.rect.bottom<=editor.functionalBottom,"Audio toggle clipped or outside its frame");
            // The glass budget may end at a fractional DIP. Verify exact layout offset
            // and the raster edge independently, without subtracting rounded floats twice.
            expect(footer.bottom==editor.functionalExtent-editor.functionalOverflow&&
                   std::lround(footer.bottom*dpi/96)==std::lround(editor.functionalBottom*dpi/96),"Music footer did not reach the viewport edge");
            std::ofstream(std::filesystem::path(output)/L"editor-geometry.txt",std::ios::app)
                <<std::setprecision(10)<<"dpi="<<dpi<<" dark="<<dark<<" height="<<editor.height<<" stops="<<last+1
                <<" audioBottom="<<audio.rect.bottom<<" frameBottom="<<footer.bottom<<" viewportBottom="<<editor.functionalBottom<<'\n';
            expect(editor.height-footer.bottom>=16&&editor.height-footer.bottom<=20,"Music editor retains unused footer height");
            AppearancePng(app.graphics,output+L"/music-editor-"+(dark?L"dark-":L"light-")+std::to_wstring(static_cast<int>(dpi))+L".png",editor.width,editor.height,dpi,[&](auto c){editor.PaintPreview70(c);});++images;
        }
        editor.musicEditing=true;SetWindowTextW(input,L"关闭时保存");editor.ScheduleMusicSave();editor.CloseInputs();
        expect(app.pipe.outgoing.size()==1&&!editor.musicDirty,"Closing native inputs lost a pending edit");app.pipe.outgoing.clear();
        editor.visible=false;DestroyWindow(editor.hwnd);editor.hwnd=nullptr;
    }
    for(bool animate:{false,true})for(float dpi:{96.f,144.f,192.f,288.f}){
        app.model.saverKnown=true;app.model.saverActive=false;app.model.preferences.Insert(L"windowAnimations",JsonValue::CreateBooleanValue(animate));
        NativePopup panel(app);panel.kind=L"@magic/media-popup";panel.token=L"owned-fixed-width";panel.dpi=dpi;panel.visible=true;panel.materialPreview=true;
        auto content=data(1);auto controls=content.GetNamedArray(L"rows");
        appendEditor(controls);
        panel.packet=JsonObject{};Put(panel.packet,L"token",panel.token);panel.packet.Insert(L"data",content);panel.width=panel.MusicWidth();panel.height=200;
        auto compositor=app.graphics.compositor;panel.popupScene=compositor.CreateContainerVisual();panel.popupRoot=compositor.CreateContainerVisual();panel.popupScene.Children().InsertAtTop(panel.popupRoot);panel.visual=compositor.CreateSpriteVisual();panel.popupRoot.Children().InsertAtTop(panel.visual);
        float unit=dpi/96;panel.hwnd=CreateWindowExW(panel.HostStyle()|WS_EX_NOACTIVATE,L"STATIC",L"Owned music resize",WS_POPUP,-30000,-30000,static_cast<int>(panel.width*unit),200,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        panel.BuildRows();MONITORINFO monitor{sizeof(monitor)};GetMonitorInfoW(MonitorFromWindow(panel.hwnd,MONITOR_DEFAULTTONEAREST),&monitor);
        panel.height=panel.FunctionalHeight(monitor.rcWork,unit);panel.BuildRows();SetWindowPos(panel.hwnd,nullptr,-30000,-30000,static_cast<int>(std::ceil(panel.width*unit)),static_cast<int>(std::ceil(panel.height*unit)),SWP_NOACTIVATE|SWP_NOZORDER);panel.Draw();
        auto width=panel.width,collapsed=panel.height;RECT before{};GetWindowRect(panel.hwnd,&before);
        auto pencil=std::find_if(panel.rows.begin(),panel.rows.end(),[](auto const &r){return r.id==L"music-edit";});panel.MusicAction(*pencil);
        expect(panel.width==width&&panel.height>collapsed,"Actual editor resize changed width or lost its expanded height");
        if(animate)expect(bool(panel.resizeMotion),"Editor disclosure bypassed the common native resize animation");
        if(panel.resizeMotion)expect(panel.resizeMotion->previous.Scale().x==1&&panel.resizeMotion->next.Scale().x==1,"Editor resize stretched text horizontally");
        panel.FinishResize();RECT expanded{};GetWindowRect(panel.hwnd,&expanded);expect(before.right-before.left==expanded.right-expanded.left,"Expanded native HWND widened");
        pencil=std::find_if(panel.rows.begin(),panel.rows.end(),[](auto const &r){return r.id==L"music-edit";});panel.MusicAction(*pencil);panel.FinishResize();
        expect(panel.width==width&&panel.height==collapsed,"Collapsing changed the original width or left footer space");
        expect(!IsWindowVisible(panel.hwnd)&&!panel.ResizeBytes(),"Resize fixture became visible or retained animation resources");
        panel.CloseInputs();panel.Release();panel.visible=false;DestroyWindow(panel.hwnd);panel.hwnd=nullptr;
    }
    app.model.preferences.Insert(L"windowAnimations",JsonValue::CreateBooleanValue(true));
    expect(NativeToolbarContrast::Light(NativeToolbarContrast::Luminance(0,0,0)),"Dark background requires light ink");
    expect(!NativeToolbarContrast::Light(NativeToolbarContrast::Luminance(255,255,255)),"White background requires dark ink");
    expect(NativeToolbarContrast::Light(.18,true)&&!NativeToolbarContrast::Light(.18,false),"Contrast hysteresis missing");
    NativeToolbarContrast contrast;for(size_t i=0;i<contrast.Columns;i++)contrast.luminance[i]=i<contrast.Columns/2?.02:.9;
    expect(NativeToolbarContrast::Light(contrast.At({0,0,200,32},600))&&!NativeToolbarContrast::Light(contrast.At({400,0,600,32},600)),"Per-module contrast must sample its own background");
    NativeShell shell(app,false);NativeBar bar(app,shell,L"owned",false);bar.width=296;bar.height=32;bar.iconSize=16;bar.padding=8;bar.settings=JsonObject{};bar.data=JsonObject{};
    auto music=JsonObject::Parse(LR"({"id":"music","nativeModule":"magic.music","type":"Music","hasPlayer":true,"enabled":true,"canPlay":true,"canPause":true,"playing":true,"lyricsText":"沿着微光，慢慢走向远方"})");
    PopupRow row;row.id=row.key=L"music";row.rect={0,0,296,32};bar.entries={music};bar.rows={row};
    expect(bar.ToolbarContentWidth(music)==288.f,"Music title alignment changed the reserved toolbar width");
    for(bool systemDark:{false,true}){bar.dark=systemDark;bar.toolbarInk[row.id]=true;expect(bar.ToolbarItemDark(0),"System light theme must not override dark background ink");bar.toolbarInk[row.id]=false;expect(!bar.ToolbarItemDark(0),"System dark theme must not override light background ink");}
    AppearancePng(app.graphics,output+L"/toolbar-contrast.png",640,144,192,[&](auto c){for(int i=0;i<2;i++){bool lightInk=i==0;float y=i*72.f;NativePaint background(c,app.graphics,false);background.Fill({0,y,640,y+72},D2D1::ColorF(lightInk?0x202028:0xf8f8f8),0);bar.toolbarInk[row.id]=lightInk;c->SetTransform(D2D1::Matrix3x2F::Translation(20,y+20));bar.PaintToolbarItem(c,0);c->SetTransform(D2D1::IdentityMatrix());NativePaint text(c,app.graphics,lightInk);text.Text(lightInk?L"深色背景 → 白色文本":L"浅色背景 → 黑色文本",{360,y+16,630,y+56},14,text.theme.Ink());}});++images;
    for(bool outline:{false,true}){app.model.preferences.Insert(L"toolbarOutline",JsonValue::CreateBooleanValue(outline));bar.dark=false;bar.dpi=192;
        AppearancePng(app.graphics,output+(outline?L"/outline-on.png":L"/outline-off.png"),296,32,192,[&](auto c){NativePaint background(c,app.graphics,false);background.Fill({0,0,296,32},D2D1::ColorF(0x594638),0);bar.PaintPreview70(c);});++images;
    }
    JsonObject report;Put(report,L"checks",static_cast<double>(checks));Put(report,L"images",static_cast<double>(images));report.Insert(L"allPass",JsonValue::CreateBooleanValue(true));Put(report,L"scope",std::wstring(L"Actual native painters, hit regions, source-bound gestures and layout, contrast math and contour preference. No live media commands or desktop takeover."));std::ofstream file(std::filesystem::path(output)/L"report.json");file<<to_string(report.Stringify());return 0;
}

// Actual GDI sampling, restricted to a short-lived, non-activating owned window.
// Never samples other application content or changes their state.
inline int CheckToolbarContrastSampling(std::wstring const &output){
    std::filesystem::create_directories(output);WNDCLASSW type{};type.lpfnWndProc=DefWindowProcW;type.hInstance=GetModuleHandleW(nullptr);type.lpszClassName=L"MagicOwnedContrastFixture";RegisterClassW(&type);
    RECT work{};SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0);int x=(work.left+work.right)/2-320,y=(work.top+work.bottom)/2-24;
    HWND window=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_TOPMOST,type.lpszClassName,L"Magic owned contrast check",WS_POPUP,x,y,640,48,nullptr,nullptr,type.hInstance,nullptr);
    if(!window)throw std::runtime_error("Could not create owned contrast fixture");
    struct Release{HWND hwnd;~Release(){DestroyWindow(hwnd);UnregisterClassW(L"MagicOwnedContrastFixture",GetModuleHandleW(nullptr));}} release{window};
    NativeToolbarContrast sample;if(sample.Sample(window,96))throw std::runtime_error("Hidden toolbar must not be sampled");
    SetWindowPos(window,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_SHOWWINDOW);std::vector<double> milliseconds;DWORD before=0;int checks=1;
    std::vector<DWORD> gdiSamples;
    for(COLORREF color:{RGB(0,0,0),RGB(255,255,255)}){
        RECT rect{0,0,640,48};auto dc=GetDC(window);auto brush=CreateSolidBrush(color);FillRect(dc,&rect,brush);DeleteObject(brush);ReleaseDC(window,dc);GdiFlush();DwmFlush();
        NativeToolbarBackground::Capture background;
        background.Read({x,y+16,x+640,y+20});
        const auto expected= color==RGB(0,0,0)?0u:0xffffffu;
        if(!background.available||!std::all_of(background.colors.begin(),background.colors.end(),
            [expected](auto entry){return entry==expected;}))
            throw std::runtime_error("Actual strip sample picked the wrong background color");
        ++checks;
        // Warm up the owned window DC and DWM binding before measuring steady resources.
        if(!before){if(!sample.Sample(window,96))throw std::runtime_error("Owned warm-up sample failed");before=GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS);}
        for(int i=0;i<20;i++){auto start=std::chrono::steady_clock::now();if(!sample.Sample(window,96))throw std::runtime_error("Owned sample failed");milliseconds.push_back(std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count());gdiSamples.push_back(GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS));
            if(NativeToolbarContrast::Light(sample.At({0,0,640,48},640))!=(color==RGB(0,0,0)))throw std::runtime_error("Actual screen sample picked wrong text color");++checks;
        }
    }
    DWORD after=GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS);if(after>before||*std::max_element(gdiSamples.begin(),gdiSamples.end())>before)throw std::runtime_error("GDI objects grew after warm-up: "+std::to_string(before)+" -> "+std::to_string(after));++checks;
    std::vector<std::shared_ptr<NativeToolbarContrastWork::State>> jobs;auto dispatchStart=std::chrono::steady_clock::now();unsigned peak=0;
    for(int i=0;i<20;i++){if(auto job=NativeToolbarContrastWork::Queue(window,96))jobs.push_back(job);peak=std::max(peak,NativeToolbarContrastWork::pending.load());if(peak>2)throw std::runtime_error("Too many simultaneous readbacks");}
    double dispatchMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-dispatchStart).count();
    auto deadline=GetTickCount64()+5000;while(std::any_of(jobs.begin(),jobs.end(),[](auto const &job){return !job->ready.load(std::memory_order_acquire);})&&GetTickCount64()<deadline)Sleep(1);
    if(jobs.empty()||NativeToolbarContrastWork::pending!=0)throw std::runtime_error("Background readbacks did not finish");
    for(auto const &job:jobs){if(!job->ready.load(std::memory_order_acquire)||!job->result.available||NativeToolbarContrast::Light(job->result.At({0,0,640,48},640)))throw std::runtime_error("Background result differs from owned white background");++checks;}
    auto cancel=NativeToolbarContrastWork::Queue(window,96);if(!cancel)throw std::runtime_error("Could not queue cancel fixture");auto observer=cancel;NativeToolbarContrastWork::Cancel(cancel);
    deadline=GetTickCount64()+5000;while(!observer->ready.load(std::memory_order_acquire)&&GetTickCount64()<deadline)Sleep(1);
    if(cancel||!observer->cancelled||!observer->ready.load(std::memory_order_acquire)||NativeToolbarContrastWork::pending!=0)throw std::runtime_error("Cancelled sample retained work");++checks;ShowWindow(window,SW_HIDE);
    double total=0;for(auto ms:milliseconds)total+=ms;std::sort(milliseconds.begin(),milliseconds.end());JsonObject report;report.Insert(L"allPass",JsonValue::CreateBooleanValue(true));Put(report,L"checks",static_cast<double>(checks));Put(report,L"sampleCount",static_cast<double>(milliseconds.size()));Put(report,L"averageMs",total/milliseconds.size());Put(report,L"p95Ms",milliseconds[static_cast<size_t>(milliseconds.size()*.95)-1]);Put(report,L"maxMs",milliseconds.back());Put(report,L"gdiBefore",static_cast<double>(before));Put(report,L"gdiAfter",static_cast<double>(after));Put(report,L"sampleBytes",2048.);Put(report,L"dispatch20AttemptsMs",dispatchMs);Put(report,L"peakReadbacks",static_cast<double>(peak));Put(report,L"backgroundJobs",static_cast<double>(jobs.size()));Put(report,L"scope",std::wstring(L"Forty samples of an owned non-activating solid-color window, bounded asynchronous readback and cancellation. Not whole-app CPU/GPU or mixed-DPI acceptance."));std::ofstream file(std::filesystem::path(output)/L"report.json");file<<to_string(report.Stringify());return 0;
}
