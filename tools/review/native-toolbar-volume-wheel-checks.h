#pragma once
struct ToolbarVolumeWheelProbe{
    int activations=0,shows=0,focusChanges=0;
    static LRESULT CALLBACK Proc(HWND window,UINT message,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR context){
        auto &probe=*reinterpret_cast<ToolbarVolumeWheelProbe*>(context);
        if(message==WM_ACTIVATE&&LOWORD(w)!=WA_INACTIVE)++probe.activations;
        if(message==WM_SHOWWINDOW&&w)++probe.shows;
        if(message==WM_SETFOCUS)++probe.focusChanges;
        if(message==WM_MOUSEWHEEL||message==WM_MOUSEACTIVATE||message==WM_MOUSELEAVE)return NativeBar::Proc(window,message,w,l);
        return DefSubclassProc(window,message,w,l);
    }
};
inline int CheckToolbarVolumeWheel(std::wstring const &output){
    std::filesystem::create_directories(output);App app;app.model.synthetic=true;app.model.preferences=JsonObject::Parse(LR"({"windowAnimations":false})");app.graphics.Start();
    std::ofstream trace(std::filesystem::path(output)/L"trace.txt");trace<<std::unitbuf;
    int checks=0;auto expect=[&](bool ok,char const *why){++checks;trace<<checks<<" "<<why<<" "<<ok<<"\n";if(!ok)throw std::runtime_error(std::string(why)+" at "+std::to_string(checks));};
    JsonArray replay;NativeShell shell(app,false);
    for(float dpi:{96.f,144.f,192.f,288.f}){
        NativeBar bar(app,shell,L"owned-volume-wheel",false);bar.data=JsonObject::Parse(LR"({"hostPid":0,"focused":{}})");bar.settings=JsonObject::Parse(LR"({"position":"Top","hideMode":"Never"})");bar.dpi=dpi;bar.width=300;bar.height=36;bar.visible=true;
        bar.entries={JsonObject::Parse(LR"({"id":"audio","commandId":"audio","nativeModule":"magic.audio","type":"Plugin"})"),JsonObject::Parse(LR"({"id":"clock","nativeModule":"magic.clock","type":"Plugin"})"),JsonObject::Parse(LR"({"id":"audio-two","commandId":"audio-two","nativeModule":"magic.audio","type":"Plugin"})")};
        for(int i=0;i<3;++i){PopupRow row;row.id=i==0?L"audio":i==1?L"clock":L"audio-two";row.rect={10.f+i*95,0,90.f+i*95,36};row.enabled=true;bar.rows.push_back(row);}
        bar.hwnd=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,L"STATIC",L"Owned audio wheel",WS_POPUP,-30000,-30000,LONG(300*dpi/96),LONG(36*dpi/96),nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);expect(bar.hwnd&&!IsWindowVisible(bar.hwnd),"Wheel fixture created a visible HWND");
        SetWindowLongPtrW(bar.hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&bar));ToolbarVolumeWheelProbe probe;SetWindowSubclass(bar.hwnd,ToolbarVolumeWheelProbe::Proc,1,reinterpret_cast<DWORD_PTR>(&probe));
        auto compositor=app.graphics.compositor;bar.toolbarRoot=compositor.CreateContainerVisual();bar.toolbarLayer=compositor.CreateContainerVisual();bar.visual=compositor.CreateSpriteVisual();bar.toolbarRoot.Children().InsertAtBottom(bar.visual);bar.toolbarRoot.Children().InsertAtTop(bar.toolbarLayer);
        auto messages=[&](){std::vector<JsonObject> commands;for(auto const &text:app.pipe.outgoing){auto packet=JsonObject::Parse(to_hstring(text));if(Str(packet,L"op")==L"shell-command")commands.push_back(packet.GetNamedObject(L"command"));else expect(Str(packet,L"op")==L"telemetry","Wheel sent popup or other operations");}app.pipe.outgoing.clear();return commands;};
        auto wheel=[&](int row,int delta){trace<<"wheel "<<dpi<<" "<<row<<" "<<delta<<"\n";POINT point{LONG((row<0?295:50+95*row)*dpi/96),LONG(18*dpi/96)};ClientToScreen(bar.hwnd,&point);SendMessageW(bar.hwnd,WM_MOUSEWHEEL,MAKEWPARAM(0,static_cast<WORD>(delta)),MAKELPARAM(point.x,point.y));return messages();};
        auto result=[&](std::vector<JsonObject> const &commands,int steps,wchar_t const *id=L"audio"){
            expect(commands.size()==(steps?1u:0u),"Wheel did not emit one aggregated action per complete delta");if(!steps)return;
            auto command=commands.front();expect(Str(command,L"verb")==L"volume-wheel"&&Str(command,L"id")==id&&Num(command,L"steps")==steps,"Wrong wheel target, action or accumulated step count");replay.Append(command);
        };
        for(int delta:{30,30,30})result(wheel(0,delta),0);result(wheel(0,30),1);
        result(wheel(0,360),3);result(wheel(0,-240),-2);
        result(wheel(0,80),0);result(wheel(0,-40),0);result(wheel(0,80),1);
        result(wheel(0,-119),0);result(wheel(0,-1),-1);result(wheel(0,0),0);
        for(int i=0;i<12;++i)result(wheel(0,i%2?-120:120),i%2?-1:1);
        result(wheel(0,90),0);result(wheel(2,30),0);result(wheel(2,90),1,L"audio-two");
        result(wheel(0,90),0);result(wheel(1,120),0);result(wheel(0,30),0);result(wheel(-1,120),0);result(wheel(0,90),0);
        SendMessageW(bar.hwnd,WM_MOUSELEAVE,0,0);messages();result(wheel(0,30),0);result(wheel(0,90),1);
        bar.rows[0].enabled=false;result(wheel(0,120),0);bar.rows[0].enabled=true;
        bar.rows[0].offscreen=true;result(wheel(0,120),0);bar.rows[0].offscreen=false;
        result(wheel(0,32767),273);result(wheel(0,-32768),-273);result(wheel(0,1),0); // residual returns to zero
        expect(bar.volumeWheelDelta==0,"Signed large delta lost its remainder");
        bar.Activate(0);auto clicked=messages();expect(clicked.size()==1&&Str(clicked[0],L"verb")==L"activate"&&!clicked[0].HasKey(L"steps"),"Ordinary click no longer uses its original panel action");
        // The legacy ID and Dock keep their previous sign-only branch.
        auto saved=bar.entries[0];bar.entries[0]=JsonObject::Parse(LR"({"type":"Plugin"})");bar.rows[0].id=L"toolbar:@seelen/tb-media-popup";
        auto legacy=wheel(0,30);expect(legacy.size()==1&&Str(legacy[0],L"verb")==L"volume-up","Legacy toolbar module behavior changed");
        bar.entries[0]=saved;bar.rows[0].id=L"audio";bar.entries[0].Insert(L"plugin",JsonValue::CreateStringValue(L"@magic/dock-media-popup"));bar.dock=true;
        auto dock=wheel(0,-30);expect(dock.size()==1&&Str(dock[0],L"verb")==L"volume-down","Dock media wheel behavior changed");bar.dock=false;
        expect(SendMessageW(bar.hwnd,WM_MOUSEACTIVATE,0,0)==MA_NOACTIVATE&&probe.activations==0&&probe.shows==0&&probe.focusChanges==0&&!IsWindowVisible(bar.hwnd),"Wheel activated, focused or showed its HWND");
        expect(!bar.menuOpen&&!bar.nativeTooltip&&Menus(app).visibleLevels==0,"Wheel created a popup/menu/tooltip");
        RemoveWindowSubclass(bar.hwnd,ToolbarVolumeWheelProbe::Proc,1);bar.Close();messages();
    }
    std::ofstream(std::filesystem::path(output)/L"native-commands.json")<<to_string(replay.Stringify());
    std::ofstream(std::filesystem::path(output)/L"checks.json")<<"{\"allPass\":true,\"checks\":"<<checks<<",\"commands\":"<<replay.Size()<<",\"realVolumeChanged\":false,\"inputInjected\":false,\"visibleWindowsCreated\":false,\"scope\":\"Actual WM_MOUSEWHEEL through hidden owned HWND and production Send; disconnected adapter\"}";return 0;
}
