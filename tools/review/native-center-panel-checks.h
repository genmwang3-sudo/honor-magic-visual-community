#pragma once
// Product layout/hit/input paths with owned data. No visible windows or commands.
inline int CheckCenterPanels(std::wstring const &output)
{
    std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.preferences=JsonObject{};app.model.saverKnown=true;app.model.saverActive=false;int checks=0;
    auto expect=[&](bool ok,char const *why){if(!ok){std::ofstream failure{std::filesystem::path(output+L"/failure.txt")};failure<<checks<<" "<<why;throw std::runtime_error(why);}++checks;};
    auto quick=JsonObject::Parse(LR"({"payload":{"alignY":"Start"},"data":{"rows":[{"id":"volume:one","label":"音量","control":"range","value":0.15},{"id":"mute:one","label":"静音","control":"toggle"},{"id":"default:one","label":"扬声器","active":true,"detail":"当前输出设备"},{"id":"default:two","label":"蓝牙耳机"},{"id":"default:three","label":"显示器音频"},{"id":"display-settings","label":"显示与亮度"},{"id":"focus-settings","label":"通知与勿扰"},{"id":"quick-network","label":"网络"},{"id":"quick-bluetooth","label":"蓝牙"},{"id":"quick-power","label":"电源"},{"id":"quick-settings","label":"系统设置"}]}})");
    auto notices=JsonObject::Parse(LR"({"payload":{"alignY":"Start"},"data":{"rows":[{"id":"focus","label":"勿扰模式"},{"id":"clear","label":"清除全部"},{"id":"notification:one","label":"日历","detail":"设计评审\n请在评审开始前准备设计稿。"},{"id":"dismiss:one","label":"关闭通知"},{"id":"action:one","label":"查看"},{"id":"notification:two","label":"下载","detail":"下载完成\n文件已保存。"},{"id":"dismiss:two","label":"关闭通知"},{"id":"notification-settings","label":"通知设置"}]}})");
    for(bool dark:{false,true})for(float dpi:{96.f,144.f,192.f,288.f})for(float width:{280.f,360.f})for(float height:{240.f,420.f}){
        NativePopup center(app);center.kind=L"@magic/quick-settings";center.width=width;center.height=height;center.dpi=dpi;center.dark=dark;center.packet=quick;center.BuildRows();
        auto index=[&](std::wstring const &id){for(int i=0;i<static_cast<int>(center.rows.size());++i)if(center.rows[i].id==id)return i;throw std::runtime_error("Missing offered row");};
        auto row=[&](std::wstring const &id)->PopupRow const &{return center.rows[index(id)];};
        expect(center.rows.size()==12&&center.rows[0].id==L"volume:one"&&center.rows[10].id==L"quick-settings","Offered command rows reordered or removed");
        auto a=row(L"display-settings").rect,b=row(L"focus-settings").rect,c=row(L"quick-network").rect,d=row(L"quick-bluetooth").rect;
        expect(a.top==b.top&&b.top==c.top&&c.top==d.top&&c.right<d.left&&d.right<a.left&&a.right<b.left,"Four control-center shortcuts are not in one row with connectivity first");
        expect(row(L"default:one").offscreen&&row(L"default:two").rect.right<0,"Output device list leaked into main view");
        expect(center.functionalPinned.contains(L"quick-settings")&&center.functionalPinned.contains(L"quick-power"),"Footer is not pinned");
        auto track=center.RangeTrack(row(L"volume:one"));expect(track.left>row(L"mute:one").rect.right&&track.right<row(L"volume:one").rect.right-30,"Mute button/percentage overlaps slider track");
        auto mute=row(L"mute:one").rect;expect(std::abs(track.top+track.bottom-mute.top-mute.bottom)<.001f,"Mute button and volume track have different vertical centers");
        int selector=index(L"@layout:quick-devices");center.rows[selector].offscreen=false;auto sequence=app.nextId;center.Activate(selector);
        expect(center.quickDevices&&app.nextId==sequence,"Device disclosure issued a backend command");
        expect(row(L"default:one").rect.top==58&&row(L"default:two").rect.top>row(L"default:one").rect.bottom,"Device choices lost their own rows");
        expect(row(L"volume:one").offscreen&&row(L"quick-network").rect.right<0,"Device page retained hidden main controls");
        center.focus=-1;center.Key(VK_TAB);expect(center.focus>=0&&center.rows[center.focus].id.starts_with(L"default:"),"Keyboard focused hidden main controls");
        center.scroll=0;center.focus=index(L"quick-power")-1;center.Key(VK_TAB);expect(center.rows[center.focus].id==L"quick-power"&&center.scroll==0,"Pinned footer focus scrolled the body by command index");
        center.Activate(index(L"@layout:quick-back"));expect(!center.quickDevices&&app.nextId==sequence,"Device back invoked a command or failed");
        NativePopup popup(app);popup.kind=L"@magic/notifications";popup.width=width;popup.height=height;popup.dpi=dpi;popup.dark=dark;popup.packet=notices;popup.BuildRows();
        expect(popup.functionalPinned.contains(L"clear")&&popup.functionalPinned.contains(L"focus")&&popup.functionalPinned.contains(L"notification-settings"),"Notification header/footer scroll with body");
        expect(popup.functionalFrames.size()==2,"Notifications lost their semantic action groups");
        expect(popup.rows[3].rect.top>=popup.rows[2].rect.top&&popup.rows[3].rect.bottom<popup.rows[2].rect.bottom,"Dismiss button detached from notification");
        expect(popup.Hit(popup.rows[3].rect.left+10,popup.rows[3].rect.top+10)==3,"Notification click swallowed its dismiss action");
        float headerTop=popup.rows[0].rect.top;popup.scroll=99;popup.BuildRows();expect(popup.scroll<=static_cast<int>(std::ceil(popup.functionalOverflow/56)),"Notification scroll is not clamped");
        expect(popup.rows[0].rect.top==headerTop&&popup.rows.back().rect.bottom==height-18,"Notification chrome moved during scrolling");
        expect(popup.rows[1].rect.right-popup.rows[1].rect.left==30&&popup.rows[1].label==L"清除全部","Clear icon lost its compact target or accessible name");
        auto stops=Preview70Theme{dark}.Contour();expect(std::all_of(stops.begin(),stops.end(),[&](auto const &stop){return std::abs(stop.color.a-stops.front().color.a)<.001f;})&&stops.back().position==1,"Bright white top stripe returned");
    }
    for(auto kind:{L"@magic/notifications",L"@magic/quick-settings"})for(bool saver:{false,true}){
        NativePopup empty(app);empty.kind=kind;empty.width=360;empty.height=300;empty.packet=JsonObject::Parse(LR"({"data":{"rows":[{"id":"notification-settings","label":"通知设置"}]}})");
        if(std::wstring(kind)==L"@magic/quick-settings")empty.packet=quick;
        app.model.saverActive=saver;empty.materialPreview=true;empty.BuildRows();expect(empty.Glass()==!saver,"Center panel ignored shared saver material policy");
        if(empty.kind==L"@magic/notifications")expect(empty.rows.size()==1&&empty.functionalFrames.empty()&&empty.functionalPinned.contains(L"notification-settings"),"Empty notification settings became body content");
    }
    {auto longNotice=notices.GetNamedObject(L"data").GetNamedArray(L"rows").GetAt(2).GetObject();auto saved=Str(longNotice,L"detail");
        std::wstring body=L"长通知标题\n";for(int i=0;i<20;++i)body+=L"通知正文会按可用宽度换行。";Put(longNotice,L"detail",body);
        NativePopup full(app);full.kind=L"@magic/notifications";full.packet=notices;full.width=360;full.height=300;full.BuildRows();expect(full.rows[2].rect.bottom-full.rows[2].rect.top>180&&full.functionalOverflow>0,"Long notification used fixed-height clipping");Put(longNotice,L"detail",saved);}
    {NativePopup legacy(app);legacy.kind=L"@magic/quick-settings";legacy.width=360;legacy.height=440;legacy.packet=JsonObject::Parse(LR"({"data":{"rows":[{"id":"radio:WiFi","label":"Wi-Fi","control":"toggle","value":1},{"id":"radio:Bluetooth","label":"蓝牙","control":"toggle"},{"id":"night","label":"护眼模式","control":"toggle"},{"id":"dark","label":"深色模式","control":"toggle"},{"id":"brightness:one","label":"亮度","control":"range","value":0.7},{"id":"power","label":"电量与性能"},{"id":"system-power","label":"电源"}]}})");legacy.BuildRows();expect(legacy.rows.size()==7&&legacy.functionalPinned.contains(L"power")&&legacy.functionalPinned.contains(L"system-power"),"Legacy offered control-center operations lost");}
    {
        NativeShell shell(app);NativeBar bar(app,shell,L"fixture",false);bar.width=1920;bar.height=32;bar.padding=8;bar.iconSize=16;
        bar.data=JsonObject::Parse(LR"({"toolbar":{"left":[],"center":[],"right":[]}})");bar.settings=JsonObject{};bar.Layout();
        for(int i=0;i<static_cast<int>(bar.rows.size());++i)if(bar.rows[i].control==L"corner"){
            expect(Bool(bar.entries[i],L"corner"),"Corner metadata is not a real boolean");
            auto before=app.pipe.outgoing.size();bar.Activate(i);expect(app.pipe.outgoing.size()==before+1,"Corner click emitted no command");
            auto request=JsonObject::Parse(to_hstring(app.pipe.outgoing.back()));auto command=request.GetNamedObject(L"command");
            expect(Str(request,L"op")==L"shell-command"&&Str(command,L"id")==L"bar:toolbar"&&Str(command,L"verb")==L"show-desktop","Corner did not reach the independent ShowDesktop route");
            expect(NativeDockTooltipText(L"显示桌面").find(L'\n')==std::wstring::npos,"Corner/Dock tooltip wrapping returned");
        }
        app.pipe.outgoing.clear();
    }
    {
        NativePopup range(app);range.kind=L"@magic/quick-settings";range.width=360;range.height=600;range.token=L"owned-range";range.packet=JsonObject::Parse(LR"({"data":{"rows":[{"id":"volume:one","label":"音量","control":"range","value":0.1}]}})");range.BuildRows();range.visible=true;
        range.life=std::make_shared<PopupLife>();range.life->owner=&range;
        auto id=std::wstring(L"volume:one");auto before=app.pipe.outgoing.size();
        range.SetRangeValue(id,.2);range.SendRangeValue(true);
        for(int n=0;n<100;++n)range.SetRangeValue(id,n/100.);
        range.SetRangeValue(id,.92);range.SendRangeValue(true);
        expect(app.pipe.outgoing.size()==before+1&&range.rangeInFlight,"Continuous input flooded the pipe");
        expect(range.RangeValue(id,.1)==.92,"Old provider value replaced a pending drag");
        range.BuildRows();expect(range.rows[0].value==.92,"Provider-driven panel rebuild replaced the optimistic value");
        auto ack=[&](bool ok,double actual){auto request=JsonObject::Parse(to_hstring(app.pipe.outgoing.back()));auto number=static_cast<long long>(Num(request,L"id"));auto done=app.callbacks.at(number);app.callbacks.erase(number);JsonObject reply,result;reply.Insert(L"ok",JsonValue::CreateBooleanValue(ok));result.Insert(L"accepted",JsonValue::CreateBooleanValue(ok));Put(result,L"value",actual);if(ok)reply.Insert(L"result",result);done(reply);};
        ack(true,.2);expect(app.pipe.outgoing.size()==before+2&&range.rangeInFlight,"Latest/final value was not sent after the previous ack");
        auto last=JsonObject::Parse(to_hstring(app.pipe.outgoing.back()));expect(Str(last,L"token")==range.token&&Str(last,L"row")==id&&Num(last,L"value")==.92,"Range request lost offered token/row/value");
        ack(true,.91);expect(!range.rangeInFlight&&range.rows[0].value==.91,"Device-confirmed value ignored");
        expect(range.RangeValue(id,.1)==.91,"Late stale echo caused a jump after confirmation");
        expect(range.RangeValue(id,.91)==.91&&range.rangeEdits.empty(),"Matching echo did not release optimistic state");
        range.SetRangeValue(id,9);expect(range.rows[0].value==1,"Range upper clamp");range.SetRangeValue(id,-9);expect(range.rows[0].value==0,"Range lower clamp");
        range.SetRangeValue(L"forged",.5);expect(!range.rangeEdits.contains(L"forged"),"Un-offered range accepted");
        range.SendRangeValue(true);ack(false,-1);expect(!range.rangeInFlight&&range.rangeEdits.empty()&&range.rows[0].value==.91,"Rejected adjustment did not roll back");
        auto track=range.RangeTrack(range.rows[0]);int x=static_cast<int>((track.left+track.right)/2),y=static_cast<int>((track.top+track.bottom)/2);
        expect(range.RangePointer(WM_MOUSEWHEEL,MAKEWPARAM(0,WHEEL_DELTA),MAKELPARAM(x,y))&&std::abs(range.rows[0].value-.93)<.0001,"Wheel did not change the hovered slider");
        expect(!range.RangePointer(WM_MOUSEWHEEL,MAKEWPARAM(0,WHEEL_DELTA),MAKELPARAM(x,y-40)),"Wheel outside slider stole panel scrolling");
        range.visible=false;app.pipe.outgoing.clear();app.callbacks.clear();
    }
    {
        auto c=app.graphics.compositor;
        auto parent=c.CreateContainerVisual();
        auto next=c.CreateContainerVisual();
        for(float scale:{1.f,1.5f,2.f,3.f}){
            NativeSliderVisual slider;
            auto centers=D2D1::RectF(10,0,110,28);
            auto clip=D2D1::RectF(2,0,120,28);
            slider.Sync(c,parent,centers,clip,scale,0,true,false,true,Preview70Theme{false}.SectionFilm(),Preview70Theme{false}.Accent());
            expect(slider.root.Parent()==parent&&slider.root.Size()==float2{120*scale,20*scale}&&
                slider.viewport.LeftInset()==2*scale&&slider.root.Shapes().Size()==4,
                "Retained slider lost proportional size, clip or shapes at non-default DPI");
            auto shape=slider.root;
            auto palette=Preview70Theme{false};
            auto accent=D2D1::ColorF(0xe54449);
            slider.Sync(c,parent,centers,clip,scale,0,true,false,true,palette.SectionFilm(),accent);
            expect(slider.root==shape&&slider.fillBottom.Color()==NativeSlider::Color(accent),
                "Windows accent changes did not recolor the retained slider in place");
            slider.Target(.8f,true,true);
            expect(slider.held&&bool(slider.state.TryGetAnimationController(L"Progress"))&&
                slider.drag.Duration()==std::chrono::milliseconds(300),
                "Continuous range did not start the short drag interpolation");
            slider.Target(.3f,false,true);
            expect(!slider.held&&slider.displayedTarget==.3f&&bool(slider.state.TryGetAnimationController(L"Progress"))&&
                slider.rest.Duration()==std::chrono::milliseconds(480),
                "Reversing and releasing a continuous range dropped its damping tail");
            slider.Place(next,5);
            expect(parent.Children().Count()==0&&next.Children().Count()==1&&
                bool(slider.state.TryGetAnimationController(L"Progress")),
                "Reparenting a slider during panel resize cancelled its motion or left a ghost");
            slider.Target(.35f,false,false);
            float settled=0;
            expect(!slider.state.TryGetAnimationController(L"Progress")&&
                slider.state.TryGetScalar(L"Progress",settled)==CompositionGetValueStatus::Succeeded&&settled==.35f,
                "Reduced-motion range did not settle immediately");
            slider.Release();
            expect(next.Children().Count()==0&&!slider.root,"Closing a range retained its composition visuals");
        }
    }
    {
        auto fixturePacket=[&](int count,bool editing,int catalogCount,bool dockPinned=false,bool screenshot=false){
            JsonObject packet,data,payload;
            JsonArray entries;
            auto add=[&](std::wstring const &id,std::wstring const &label,std::wstring const &control=L"button",
                std::wstring const &module=L"",std::wstring const &glyph=L"",bool active=false){
                JsonObject row;
                Put(row,L"id",id);Put(row,L"label",label);Put(row,L"control",control);
                if(control==L"range")Put(row,L"value",id.starts_with(L"volume:")?.68:.42);
                Put(row,L"centerModule",module);Put(row,L"centerIcon",glyph);
                row.Insert(L"active",JsonValue::CreateBooleanValue(active));entries.Append(row);
            };
            data.Insert(L"nativeControlCenter",JsonValue::CreateBooleanValue(true));
            data.Insert(L"centerEditing",JsonValue::CreateBooleanValue(editing));
            Put(data,L"hostPid",static_cast<double>(GetCurrentProcessId()));
            add(L"center:edit",editing?L"完成":L"编辑",L"center-edit");
            if(editing)add(L"center:added",L"已添加");
            constexpr wchar_t const *labels[]={L"网络",L"蓝牙",L"显示与亮度",L"通知与勿扰",L"键盘布局",L"电量与性能",L"电源",L"台前调度"};
            constexpr wchar_t const *icons[]={L"wifi",L"bluetooth",L"sun",L"moon",L"keyboard",L"battery",L"power",L"panels-top-left"};
            for(int index=0;index<count;++index){
                auto key=std::to_wstring(index);
                if(index==0&&screenshot)add(L"center:tile:center.screenshot",L"截图",L"center-tile",L"center.screenshot",L"scissors");
                else if(index==8)add(L"center:tile:magic.dock-pin",L"固定",L"center-tile",L"magic.dock-pin",L"pin",dockPinned);
                else add(L"center:tile:"+key,index<8?labels[index]:L"组件 "+key,L"center-tile",L"magic.tile-"+key,index<8?icons[index]:L"blocks",index<2);
            }
            if(editing){
                add(L"center:available",L"可添加功能");
                for(int index=0;index<catalogCount;++index){
                    auto key=std::to_wstring(index);
                    add(L"center:add:"+key,L"候选模块 "+key,L"center-catalog",L"extension:fixture-"+key,L"blocks");
                }
            }else{
                add(L"brightness:owned",L"亮度-主屏幕",L"range");
                add(L"volume:one",L"音量",L"range");
                add(L"mute:one",L"静音",L"toggle");
                add(L"default:one",L"扬声器");
            }
            add(L"quick-power",L"电源");add(L"quick-settings",L"系统设置");
            Put(payload,L"alignY",std::wstring(L"Start"));
            data.Insert(L"rows",entries);packet.Insert(L"data",data);packet.Insert(L"payload",payload);
            Put(packet,L"token",std::wstring(L"owned-center"));return packet;
        };
        NativePopup grid(app);grid.kind=L"@magic/quick-settings";grid.width=360;grid.height=460;
        grid.packet=fixturePacket(8,false,0);grid.BuildRows();
        grid.height=grid.FunctionalHeight({0,0,1920,1080},1);grid.BuildRows();
        auto fixed=grid.CenterRows(false,false);
        expect(fixed.size()==8&&grid.rows[fixed[0]].rect.top==grid.rows[fixed[3]].rect.top&&
            grid.rows[fixed[4]].rect.top>grid.rows[fixed[3]].rect.top&&grid.rows[fixed[4]].rect.top==grid.rows[fixed[7]].rect.top,
            "Default Control Center must use two rows of four");
        expect(grid.functionalPinned.contains(L"center:edit")&&grid.functionalPinned.contains(L"quick-settings"),
            "Editor and footer lost their fixed header/footer positions");
        for(bool dark:{false,true}){
            grid.dark=dark;
            AppearancePng(app.graphics,output+(dark?L"/control-center-dark.png":L"/control-center-light.png"),
                grid.width,grid.height,144,[&](auto dc){dc->Clear(D2D1::ColorF(dark?0x30465e:0x9ec4e8));grid.PaintPreview70(dc);});
        }
        grid.packet=fixturePacket(9,false,0,true);grid.BuildRows();
        grid.height=grid.FunctionalHeight({0,0,1920,1080},1);grid.BuildRows();
        auto pin=grid.CenterRows(false,false).back();
        expect(grid.rows[pin].active&&grid.rows[pin].label==L"固定","Pinned Dock state did not reach the visible tile");
        AppearancePng(app.graphics,output+L"/control-center-pin-dark.png",grid.width,grid.height,144,
            [&](auto dc){dc->Clear(D2D1::ColorF(0x30465e));grid.PaintPreview70(dc);});
        grid.packet=fixturePacket(9,false,0);grid.BuildRows();
        expect(!grid.rows[grid.CenterRows(false,false).back()].active,"Unpinned Dock kept the active tile color");
        grid.packet=fixturePacket(8,true,70);grid.height=540;grid.BuildRows();
        expect(grid.ControlCenterEditing()&&grid.CenterRows(true,false).size()==70&&grid.functionalOverflow>1000,
            "Editor truncated its available modules or lost its scrolling body");
        expect(grid.functionalPinned.size()==1&&grid.functionalPinned.contains(L"center:edit"),
            "Editor retained the home footer or let the edit button scroll");
        auto catalog=grid.CenterRows(true,false);
        grid.centerDrag.emplace();grid.centerDrag->moving=true;grid.centerDrag->catalog=true;
        grid.centerDrag->from=0;grid.centerDrag->to=5;
        auto preview=grid.CenterRows(true,true);
        expect(preview[5]==catalog[0]&&preview[0]==catalog[1]&&preview[6]==catalog[6],
            "Catalog drag failed fixed-slot insertion/previews");
        expect(grid.CenterRows(false,true)==grid.CenterRows(false,false),"Catalog drag reordered the added grid");
        grid.centerDrag.reset();
        grid.scroll=1000;grid.BuildRows();
        catalog=grid.CenterRows(true,false);
        expect(!grid.rows[catalog.back()].offscreen&&grid.functionalPinned.contains(L"center:edit"),
            "Last catalog tile was unreachable after scrolling");
        grid.scroll=0;grid.BuildRows();grid.dark=false;
        AppearancePng(app.graphics,output+L"/control-center-editor.png",grid.width,grid.height,144,
            [&](auto dc){dc->Clear(D2D1::ColorF(0x9ec4e8));grid.PaintPreview70(dc);});

        for(float dpi:{96.f,144.f,192.f,288.f}){
            float unit=dpi/96;
            NativePopup p(app);p.kind=L"@magic/quick-settings";p.generic=true;p.width=340;p.dpi=dpi;p.height=450;
            p.visible=true;p.materialPreview=true;p.token=L"owned-center";p.packet=fixturePacket(8,false,0);
            p.popupScene=app.graphics.compositor.CreateContainerVisual();
            p.popupRoot=app.graphics.compositor.CreateContainerVisual();p.popupScene.Children().InsertAtTop(p.popupRoot);
            p.visual=app.graphics.compositor.CreateSpriteVisual();p.popupRoot.Children().InsertAtTop(p.visual);
            p.hwnd=CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP,L"STATIC",L"Magic hidden Control Center",
                WS_POPUP,26,36,static_cast<int>(p.width*unit),450,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
            expect(p.hwnd&&!IsWindowVisible(p.hwnd),"Control Center check created a visible window");
            SetWindowLongPtrW(p.hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&p));
            MONITORINFO monitor{sizeof(monitor)};GetMonitorInfoW(MonitorFromWindow(p.hwnd,MONITOR_DEFAULTTONEAREST),&monitor);
            p.BuildRows();p.height=p.FunctionalHeight(monitor.rcWork,unit);
            SetWindowPos(p.hwnd,nullptr,26,36,static_cast<int>(p.width*unit),static_cast<int>(std::ceil(p.height*unit)),SWP_NOZORDER|SWP_NOACTIVATE);
            p.BuildRows();p.Draw();
            if(dpi==96){
                p.materialPreview=false;p.Draw();
                expect(p.rangeVisuals.contains(L"brightness:owned")&&p.rangeVisuals.contains(L"volume:one")&&
                    p.rangeVisuals.at(L"volume:one").root.Parent()==p.popupRoot,
                    "Control Center did not mount its real range visuals");
                p.rangeDragging=L"volume:one";
                p.SetRangeValue(p.rangeDragging,.81);
                expect(p.rangeVisuals.at(L"volume:one").displayedTarget==.81f&&p.rangeVisuals.at(L"volume:one").held,
                    "Pointer range updates did not drive the retained slider");
                p.rangeDragging.clear();p.rangeEdits.clear();KillTimer(p.hwnd,90);p.rangeScheduled=false;
                for(auto &[_,slider]:p.rangeVisuals)slider.Release();
                p.rangeVisuals.clear();p.materialPreview=true;p.BuildRows();p.Draw();
            }
            auto installed=p.CenterRows(false,false);
            auto firstTile=p.rows[installed[0]].rect,lastTile=p.rows[installed[3]].rect;
            auto x=(firstTile.left+firstTile.right)/2,y=(firstTile.top+firstTile.bottom)/2;
            auto targetX=(lastTile.left+lastTile.right)/2,targetY=(lastTile.top+lastTile.bottom)/2;
            auto beforeDrag=app.nextId;
            expect(p.PressCenter(x,y),"The visible Control Center tile could not be grabbed");
            p.MoveCenter(targetX,targetY);
            p.Draw();
            expect(p.centerDrag&&p.centerDrag->moving&&p.centerDrag->to==3&&app.nextId==beforeDrag,
                "A drag did not preview insertion locally before release");
            if(NativeMotion(app.model)){
                expect(p.centerDrag->floating&&p.centerDrag->floating.Parent()==p.popupRoot&&
                   p.centerDrag->shiftLayer&&p.centerDrag->shiftLayer.Clip()&&!p.centerDrag->shifts.empty()&&
                   p.centerDrag->motionBytes<=NativeCenterDrag::MotionBudget,
                    "The floating tile shared the clipped shift layer or exceeded its budget");
                auto sprite=p.centerDrag->shifts.begin()->second.visual;
                expect(bool(sprite.TryGetAnimationController(L"Offset")),
                    "The neighboring tile snapped instead of animating to the free slot");
                p.MoveCenter(targetX,p.functionalTop-20);
                p.Draw();
                expect(p.centerDrag->floating.Offset().y<p.functionalTop*unit,
                    "The floating tile was unable to enter the panel header");
            }
            p.CancelCenter();
            expect(!p.centerDrag&&p.CenterRows(false,true)==installed&&app.nextId==beforeDrag,
                "Cancel retained temporary tiles or committed a reorder");
            auto oldHeight=p.height;auto sequence=app.nextId;
            p.Update(fixturePacket(8,true,11));
            expect(p.ControlCenterEditing(),"Control Center did not enter edit mode");
            expect(app.nextId==sequence,"Editing resize sent commands");
            if(dpi==96&&NativeMotion(app.model))expect(p.resizeMotion!=nullptr,"Editor lost its supported size transition");
            if(p.resizeMotion){
                auto motion=p.resizeMotion;
                expect(motion->previous.Scale().y==1&&motion->next.Scale().y==1&&
                    bool(motion->frame.clip.TryGetAnimationController(L"Size")),
                    "Control Center resize stretched glyphs or skipped rounded clipping");
                p.Update(fixturePacket(9,true,11));
                expect(p.resizeMotion==motion&&p.resizePending,"Rapid changes did not reuse the existing resize transaction");
                p.FinishResize();
            }
            p.FinishResize();expect(!p.resizeMotion&&!p.resizeInputsBlocked,"Editor resize did not release temporary visuals");
            p.Update(fixturePacket(3,false,0));p.FinishResize();
            expect(!p.ControlCenterEditing()&&p.CenterRows(false,false).size()==3&&p.height<=oldHeight,
                "Removing tile rows did not shrink the original view");
            int available=std::max(70,2*static_cast<int>(monitor.rcWork.bottom-monitor.rcWork.top)/static_cast<int>(50*unit)+6);
            app.model.saverActive=true;
            p.Update(fixturePacket(8,true,available));
            expect(p.ControlCenterEditing()&&!p.resizeMotion,"Reduced-power mode started a Control Center resize animation");
            expect(p.functionalOverflow>0,"Large available-module catalog did not scroll");
            app.model.saverActive=false;
            // Run the real press/release path against the disconnected queue.
            // An edit-mode click must never launch capture or dismiss the editor.
            for(bool editing:{true,false}){
                p.Update(fixturePacket(4,editing,0,false,true));
                p.FinishResize();
                auto first=p.CenterRows(false,false).front();
                auto box=p.rows[first].rect;
                auto label=NativeCenterTile::LabelBounds(box);
                expect(label.left-box.left>=NativePanelLayout::CompactPadding &&
                    box.right-label.right>=NativePanelLayout::CompactPadding && label.bottom<box.bottom,
                    "Control Center label reached a tile edge");
                float px=p.contentX+(label.left+label.right)/2,py=p.contentY+(label.top+label.bottom)/2;
                expect(p.CenterTileHit(px,py)==first && p.rows[first].handle==L"center.screenshot",
                    "Screenshot label escaped its interactive tile");
                auto previousHides=p.hides;
                auto previousRequests=app.nextId;
                expect(p.PressCenter(px,py)&&p.ReleaseCenter(px,py),"Screenshot press was not consumed");
                if(editing){
                    expect(p.visible && p.hides==previousHides && app.nextId==previousRequests,
                        "Editing an installed screenshot tile triggered capture");
                }else{
                    expect(!p.visible && !p.dismissing && !IsWindowVisible(p.hwnd) && p.hides==previousHides+1,
                        "Screenshot command left Control Center open");
                    expect(!app.pipe.outgoing.empty(),"Screenshot command did not reach the host queue");
                    auto request=JsonObject::Parse(to_hstring(app.pipe.outgoing.back()));
                    expect(Str(request,L"op")==L"popup-command" && Str(request,L"token")==L"owned-center" &&
                        Str(request.GetNamedObject(L"result"),L"id")==L"center:tile:center.screenshot",
                        "Screenshot command lost its offered popup or module");
                }
            }
        }
    }

    {
        NativePopup ai(app),tray(app);
        ai.kind=L"@magic/ai-web";
        tray.kind=L"@magic/system-tray";
        expect(ai.ToolbarDropdown()&&ai.MotionPanel()&&ai.HostStyle()==tray.HostStyle()&&
            ai.MaterialTier()==tray.MaterialTier()&&ai.MaterialRadius()==tray.MaterialRadius()&&ai.PanelCloseMs()==tray.PanelCloseMs(),
            "AI uses the tray popup host, material and open/close motion");
        ai.packet=JsonObject::Parse(LR"({"data":{"aiWebEditing":true,"aiWebCustom":true,"rows":[
            {"id":"ai-address","label":"https://example.test/","control":"label"},
            {"id":"ai-pin","label":"Pin"},{"id":"ai-launch","label":"Open"},
            {"id":"ai-title","label":"Edit address","control":"label"},
            {"id":"ai-site:deepseek","label":"DeepSeek"},{"id":"ai-site:qianwen","label":"Qianwen"},
            {"id":"ai-site:doubao","label":"Doubao"},{"id":"ai-site:custom","label":"Custom","active":true},
            {"id":"ai-custom-address","label":"HTTPS address","control":"text"},
            {"id":"ai-cancel","label":"Cancel"},{"id":"ai-save","label":"Save"}]}})");
        ai.width=430;ai.height=400;
        ai.BuildRows();ai.height=ai.AiWebHeight();ai.BuildRows();
        auto field=ai.rows[8].rect,save=ai.rows[10].rect;
        expect(ai.rows.size()==11&&!ai.rows[8].offscreen&&field.bottom<save.top&&save.bottom<ai.height&&
            ai.rows[0].rect.right<ai.rows[1].rect.left,"AI address, custom field and action buttons fit the common popup");
        ai.height=250;
        ai.BuildRows();
        expect(ai.functionalOverflow>0&&ai.rows[8].offscreen&&!ai.rows[10].offscreen,
            "a short display keeps AI actions visible and makes the editor scrollable");
        ai.scroll=8;ai.BuildRows();
        expect(!ai.rows[8].offscreen&&ai.rows[8].rect.bottom<=ai.functionalBottom,
            "scrolling brings the complete AI address field into view");
        expect(!ai.AiWebPinned(),"AI defaults to outside dismissal");
        ai.Data().Insert(L"aiWebPinned",JsonValue::CreateBooleanValue(true));
        expect(ai.AiWebPinned(),"Pin setting disables outside dismissal");
    }
    std::ofstream report{std::filesystem::path(output+L"/checks.json")};report<<"{\"allPass\":true,\"checks\":"<<checks<<",\"visibleWindowsCreated\":false,\"formalDesktopLoaded\":false}";return 0;
}
