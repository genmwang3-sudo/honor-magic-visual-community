#pragma once
inline int CheckFlyouts(std::wstring const &output){
    std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.synthetic=true;app.model.cardData=JsonObject{};app.model.preferences=JsonObject{};
    int count=0;auto expect=[&](bool yes,char const *name){if(!yes)throw std::runtime_error(name);++count;};
    auto routing=JsonObject::Parse(LR"({"flyouts":{"showInputMethodChange":false,"showVolumeChange":false,"showBrightnessChange":true,"showNotifications":false,"showBrowserNotifications":true}})");
    expect(!NativeHintEnabled(routing,L"info",L"@magic/keyboard-selector"),"Disabled IME notice was eligible");
    expect(!NativeHintEnabled(routing,L"volume",L""),"Disabled volume feedback was eligible");
    expect(NativeHintEnabled(routing,L"brightness",L""),"Disabling volume also disabled brightness");
    expect(!NativeHintEnabled(routing,L"info",L"@magic/notifications"),"Disabled app notice was eligible");
    expect(NativeHintEnabled(routing,L"info",L"@magic/notifications",true),"Disabling applications also disabled browser notices");
    routing.Insert(L"magicNotificationQuiet",JsonValue::CreateBooleanValue(true));
    expect(!NativeHintEnabled(routing,L"info",L"@magic/notifications",true),"Quiet mode let browser notices through");
    expect(NativeHintEnabled(routing,L"brightness",L"")&&NativeHintEnabled(routing,L"info",L"@magic/media-popup"),
        "Application quiet mode affected brightness or media feedback");
    std::wstring longText;for(int i=0;i<40;i++)longText+=L"这是一条用于验证完整展开与滚动的通知。过长内容默认只展示三行，所有文字保留在原始通知中。\n";
    for(bool dark:{false,true})for(float dpi:{96.f,192.f})for(bool level:{false,true}){
        NativePopup popup(app);popup.kind=L"@magic/flyouts";popup.width=380;popup.dpi=dpi;popup.dark=dark;
        JsonObject data,packet;Put(data,L"title",level?std::wstring(L"音量 42%"):std::wstring(L"通知标题较长时保留单行并使用省略号，而正文支持展开全文"));
        Put(data,L"levelKind",level?std::wstring(L"volume"):std::wstring(L"info"));
        Put(data,L"text",level?L"":longText);Put(data,L"value",level?.42:-1);Put(data,L"levelLabel",std::wstring(L"音量"));data.Insert(L"rows",JsonArray{});packet.Insert(L"data",data);popup.packet=packet;popup.BuildRows();
        expect(level?!popup.flyoutOverflow:popup.flyoutOverflow,"overflow detection");
        expect(level?popup.rows.size()==2:popup.rows.size()==2,"only required controls");
        expect(popup.height<210,"collapsed flyout too tall");
        auto name=output+L"/"+(level?L"volume":L"notification")+(dark?L"-dark":L"-light")+L"-"+std::to_wstring(static_cast<int>(dpi));
        AppearancePng(app.graphics,name+L"-collapsed.png",popup.width,popup.height,dpi,[&](auto c){popup.PaintFlyout(c);});
        for(auto const &r:popup.rows)expect(popup.Hit((r.rect.left+r.rect.right)/2,(r.rect.top+r.rect.bottom)/2)>=0,"row hit differs from painting");
        if(level){
            auto r=popup.rows.back();auto t=popup.RangeTrack(r);expect(t.right>t.left&&t.top>=r.rect.top&&t.bottom<=r.rect.bottom,"slider track");
            popup.SetFlyoutValue(.527);expect(std::abs(Num(popup.Data(),L"value")-.527)<.0001,"continuous value was quantized in renderer");
            popup.SetFlyoutValue(-.5);expect(Num(popup.Data(),L"value")==0,"lower clamp");
            popup.SetFlyoutValue(2);expect(Num(popup.Data(),L"value")==1,"upper clamp");
            popup.visible=true;popup.life=std::make_shared<PopupLife>();popup.life->owner=&popup;
            popup.SetFlyoutPresentation(.42,true);
            expect(popup.caption==L"已静音 · 42%"&&Bool(popup.Data(),L"muted"),"Muted volume did not retain both mute and the selected level");
            std::vector<double> sent;NativePopup::FlyoutAcknowledgement ack;
            popup.flyoutAdjust=[&](double v,bool,NativePopup::FlyoutAcknowledgement done){sent.push_back(v);ack=done;};
            Put(popup.Data(),L"value",.1);popup.flyoutPending=true;popup.SendFlyoutValue();
            Put(popup.Data(),L"value",.2);popup.flyoutPending=true;popup.SendFlyoutValue();
            Put(popup.Data(),L"value",.9);popup.flyoutPending=true;popup.SendFlyoutValue();
            expect(sent.size()==1&&popup.flyoutInFlight,"more than one outstanding adjustment");
            auto done=ack;done(true,.1,true);expect(sent.size()==2&&sent.back()==.9,"latest drag value not coalesced");
            done=ack;done(true,.89,true);expect(!popup.flyoutInFlight&&!popup.flyoutPending&&Num(popup.Data(),L"value")==.89,"completed request not released or actual device value ignored");
            expect(popup.caption==L"已静音 · 89%"&&Bool(popup.Data(),L"muted"),"The device acknowledgement discarded mute");
            auto wheelTrack=popup.RangeTrack(popup.rows.back());int wx=static_cast<int>((wheelTrack.left+wheelTrack.right)*dpi/192),wy=static_cast<int>((wheelTrack.top+wheelTrack.bottom)*dpi/192);
            expect(popup.FlyoutPointer(WM_MOUSEWHEEL,MAKEWPARAM(0,WHEEL_DELTA),MAKELPARAM(wx,wy))&&std::abs(Num(popup.Data(),L"value")-.91)<.0001,"Flyout wheel did not adjust hovered track");
            expect(!popup.FlyoutPointer(WM_MOUSEWHEEL,MAKEWPARAM(0,WHEEL_DELTA),MAKELPARAM(wx,0)),"Flyout wheel outside track was consumed");
            popup.visible=false;popup.life->owner=nullptr;
        }else{
            auto original=Str(popup.Data(),L"text");popup.flyoutExpanded=true;popup.BuildRows();expect(popup.height<460&&popup.flyoutFullHeight>popup.flyoutBodyLimit,"expanded text not bounded");
            expect(Str(popup.Data(),L"text")==original,"expand destroyed original text");
            AppearancePng(app.graphics,name+L"-expanded.png",popup.width,popup.height,dpi,[&](auto c){popup.PaintFlyout(c);});
            popup.flyoutExpanded=false;popup.BuildRows();expect(popup.height<210&&Str(popup.Data(),L"text")==original,"collapse lost full text");
            Put(data,L"text",std::wstring(L"短通知"));popup.BuildRows();expect(!popup.flyoutOverflow&&popup.rows.size()==1,"short text has unnecessary expand button");
        }
    }
    {
        auto path=(std::filesystem::path(output)/L"owned-截图.png").make_preferred().wstring();
        AppearancePng(app.graphics,path,72,48,96,[](auto dc){dc->Clear(D2D1::ColorF(0x176a9d));});
        WIN32_FILE_ATTRIBUTE_DATA file{};
        expect(GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&file)!=FALSE,"Owned capture file missing");
        auto stamp=(static_cast<ULONGLONG>(file.ftLastWriteTime.dwHighDateTime)<<32)|file.ftLastWriteTime.dwLowDateTime;
        std::ifstream pngFile(std::filesystem::path(path),std::ios::binary);
        std::vector<BYTE> png{std::istreambuf_iterator<char>(pngFile),std::istreambuf_iterator<char>{}};
        DWORD encoded=0;expect(CryptBinaryToStringW(png.data(),static_cast<DWORD>(png.size()),CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,nullptr,&encoded),"Capture transport encoding size");
        std::wstring b64(encoded,L'\0');
        expect(CryptBinaryToStringW(png.data(),static_cast<DWORD>(png.size()),CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,b64.data(),&encoded),"Capture transport encoding");
        b64.resize(encoded);
        JsonObject capture;
        Put(capture,L"path",path);
        Put(capture,L"fileTime",std::to_wstring(stamp));
        Put(capture,L"length",std::to_wstring(png.size()));
        Put(capture,L"png",b64);
        auto dataObject=NativeCaptureFileData(NativeCaptureCurrentPath(capture));
        expect(dataObject&&HasFiles(dataObject.get()),"External drag does not provide the Windows file format");
        auto dropped=DropFiles(dataObject.get());
        expect(dropped.Size()==1&&dropped.GetStringAt(0)==path,"External file drops did not expose the original screenshot");
        Put(capture,L"length",std::wstring(L"0"));
        expect(NativeCaptureCurrentPath(capture).empty(),"Replaced capture still eligible for dragging");
        Put(capture,L"length",std::to_wstring(png.size()));

        NativePopup toast(app);
        toast.kind=L"@magic/flyouts";toast.width=380;
        JsonObject toastData,packet;
        toastData.Insert(L"openSource",JsonValue::CreateBooleanValue(true));
        toastData.Insert(L"capture",capture);
        Put(toastData,L"notificationId",std::wstring(L"owned"));
        Put(toastData,L"title",std::wstring(L"截图工具"));
        Put(toastData,L"text",std::wstring(L"截图已保存"));
        packet.Insert(L"data",toastData);toast.packet=packet;
        toast.BuildFlyout();
        expect(toast.captureImages.values.contains(L"capture:owned")&&toast.captureImages.bytes<=128*128*4,
            "Toast did not retain only the bounded thumbnail");
        int opened=0,copied=0;
        toast.passiveClick=[&]{++opened;};toast.passiveCaptureCopy=[&]{++copied;};
        int body=toast.Hit(51,70),preview=toast.Hit(310,82);
        expect(body>=0&&preview>=0&&body!=preview&&toast.rows[preview].control==L"capture-preview",
            "Preview intercepted notification body clicks");
        toast.Activate(body);toast.Activate(preview);
        expect(opened==1&&copied==1,"Open and copy were not separate actions");
        AppearancePng(app.graphics,output+L"/capture-toast.png",toast.width,toast.height,96,[&](auto dc){toast.PaintFlyout(dc);});

        NativePopup center(app);
        center.kind=L"@magic/notifications";center.width=360;center.height=340;
        JsonObject centerData,centerPacket;
        auto centerRows=JsonArray::Parse(LR"([{"id":"notification:owned","label":"Screenshot","detail":"Saved","enabled":true},
            {"id":"dismiss:owned","label":"Dismiss","enabled":true}])");
        centerRows.GetObjectAt(0).Insert(L"capture",capture);
        centerData.Insert(L"rows",centerRows);centerPacket.Insert(L"data",centerData);center.packet=centerPacket;
        center.BuildRows();
        auto found=std::find_if(center.rows.begin(),center.rows.end(),[](auto const &row){return row.control==L"capture-preview";});
        expect(found!=center.rows.end()&&center.rows[1].rect.right<found->rect.left&&
            center.Hit((found->rect.left+found->rect.right)/2,(found->rect.top+found->rect.bottom)/2)==found-center.rows.begin(),
            "The capture overlapped notification dismissal or had the wrong hit range");
        AppearancePng(app.graphics,output+L"/capture-center.png",center.width,center.height,96,[&](auto dc){center.PaintPreview70(dc);});
    }
    expect(NativeInteractionMotion::DockSpring(0)==0&&NativeInteractionMotion::DockSpring(1)==1,"Dock spring endpoints");
    expect(NativeInteractionMotion::DockSpring(.33f)>1,"Dock rebound lost");
    std::ofstream receipt{std::filesystem::path(output+L"/checks.json")};receipt<<"{\"allPass\":true,\"checks\":"<<count<<",\"visibleWindowsCreated\":false,\"physicalLevelsChanged\":false}";
    return 0;
}
