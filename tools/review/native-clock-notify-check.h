#pragma once
inline int CheckNativeClockNotify(std::wstring const& output){
    GUID unique{};winrt::check_hresult(CoCreateGuid(&unique));
    wchar_t id[42]{};StringFromGUID2(unique,id,42);
    auto path=std::wstring(L"Software\\MagicCommunity.ClockTest.")+id;
    HKEY key=nullptr;DWORD disposition=0;
    if(RegCreateKeyExW(HKEY_CURRENT_USER,path.c_str(),0,nullptr,REG_OPTION_VOLATILE,KEY_SET_VALUE,nullptr,&key,&disposition)!=ERROR_SUCCESS||disposition!=REG_CREATED_NEW_KEY)throw std::runtime_error("Owned registry fixture unavailable");
    struct Cleanup {HKEY key;std::wstring path;~Cleanup(){RegCloseKey(key);RegDeleteKeyW(HKEY_CURRENT_USER,path.c_str());}} cleanup{key,path};
    HWND receiver=CreateWindowExW(0,L"STATIC",L"",0,0,0,0,0,HWND_MESSAGE,nullptr,GetModuleHandleW(nullptr),nullptr);
    if(!receiver)throw std::runtime_error("Message-only fixture unavailable");
    struct Close {HWND hwnd;~Close(){DestroyWindow(hwnd);}} close{receiver};
    auto received=[&](unsigned timeout){
        auto deadline=GetTickCount64()+timeout;
        do {
            MSG m{};while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){
                if(m.hwnd==receiver&&m.message==NativeClockPreferenceMessage)return true;
                TranslateMessage(&m);DispatchMessageW(&m);
            }
            auto now=GetTickCount64();if(now>=deadline)break;
            MsgWaitForMultipleObjectsEx(0,nullptr,static_cast<DWORD>(deadline-now),QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        }while(true);return false;
    };
    auto change=[&](DWORD value){if(RegSetValueExW(key,L"ShowSecondsInSystemClock",0,REG_DWORD,reinterpret_cast<BYTE const*>(&value),sizeof(value))!=ERROR_SUCCESS)throw std::runtime_error("Fixture write failed");};
    bool on=false,off=false,format=false;
    {NativeClockPreferenceWatch watch;watch.Start(receiver,path.c_str());change(1);on=received(2000);watch.Arm();change(0);off=received(2000);watch.Arm();wchar_t value[]=L"HH:mm";RegSetValueExW(key,L"sShortTime",0,REG_SZ,reinterpret_cast<BYTE const*>(value),sizeof(value));format=received(2000);}
    change(1);bool released=!received(120);
    JsonObject result;result.Insert(L"on",JsonValue::CreateBooleanValue(on));result.Insert(L"off",JsonValue::CreateBooleanValue(off));result.Insert(L"unsubscribed",JsonValue::CreateBooleanValue(released));
    result.Insert(L"regionalFormatEvent",JsonValue::CreateBooleanValue(format));
    std::ofstream file{std::filesystem::path(output)};file<<winrt::to_string(result.Stringify());
    return on&&off&&format&&released?0:1;
}
