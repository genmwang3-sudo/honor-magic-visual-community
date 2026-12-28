#include "system.h"
#include "metrics.h"
#include "dock-progress.h"
#include "desktop-action-cancel.h"
#include "desktop-parking.h"
#include "../window-action-helper/window-action.h"
#include <appmodel.h>
#include <wtsapi32.h>
#include "window-taskbar-compat.h"
#include "window-application-identity.h"
#include "../shared/foreground-fullscreen.h"
#pragma comment(lib,"wtsapi32.lib")
namespace magic::system
{
constexpr UINT ConfigureMessage = WM_APP + 1, EventMessage = WM_APP + 2, RefreshMessage = WM_APP + 3,
               ShortcutsMessage = WM_APP + 4, StartFallbackMessage = WM_APP + 6, VolumeKeysMessage = WM_APP + 7, DesktopShortcutMessage = WM_APP + 8, InputCapsMessage = WM_APP + 9, DesktopForegroundMessage = WM_APP + 11;
constexpr int StartHotkey = 1;
Broker::Broker(DWORD delegatePid) : metrics(std::make_unique<Metrics>()), foregroundDelegate(delegatePid)
{
    Check(changed.value && stop.value && wake->volumeKeys.ReadyEvent());
    dockProgress = std::make_unique<DockProgressProvider>(wake);
    current = this;
    WNDCLASSW wc{};
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"MagicNativeSystemEvents";
    Check(RegisterClassW(&wc) != 0);
    relay = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, nullptr, nullptr, wc.hInstance, this);
    Check(relay != nullptr);
    desktopEvents.notify=[state=wake]{state->Notify(DesktopShortcutEvents::topic);};
    desktopRepair.platform.diagnostics=&desktopEvents;
    desktopRepair.platform.isolate=[this](auto const&id){
        auto park=Parking();return park&&park->Begin(id,desktopRepair.platform.chordInput.time);
    };
}
Broker::~Broker()
{
    ConfigureVolumeKeys(false);
    ConfigureShortcuts(false);
    Configure(false, false);
    desktopRepair.platform.isolate={};
    parkingActive.store(false);
    desktopParking.store(nullptr);
    if (relay)
        DestroyWindow(relay);
    UnregisterClassW(L"MagicNativeSystemEvents", GetModuleHandleW(nullptr));
    current = nullptr;
}
void Broker::ConfigureMetrics(bool gpu, bool storage)
{
    std::scoped_lock lock(samplingGate);
    metrics->Configure(gpu, storage);
}
void Broker::ConfigureShortcuts(bool enabled)
{
    DWORD_PTR result = 0;
    Check(SendMessageTimeoutW(relay, ShortcutsMessage, enabled, 0, SMTO_ABORTIFHUNG, 4000, &result) != 0);
    if (result != 1)
        throw std::runtime_error("Native start shortcut hook unavailable");
}
void Broker::ConfigureVolumeKeys(bool enabled)
{
    DWORD_PTR result = 0;
    Check(SendMessageTimeoutW(relay, VolumeKeysMessage, enabled, 0, SMTO_ABORTIFHUNG, 4000, &result) != FALSE);
    if (result != 1) throw std::runtime_error("Native volume key hook unavailable");
}
void Broker::SetShortcutModes(bool win,bool winA,bool winN,bool winShiftS,std::wstring const& winDDesktop)
{
    GUID id{};
    if(!winDDesktop.empty()&&(winDDesktop.size()!=38||winDDesktop.front()!=L'{'||winDDesktop.back()!=L'}'||
        FAILED(CLSIDFromString(winDDesktop.c_str(),&id))||id==GUID_NULL))
        throw std::invalid_argument("Invalid reserved desktop");
    std::scoped_lock configuration(parkingConfiguration);
    auto old=Parking();
    bool change=old?!old->Matches(id):id!=GUID_NULL;
    auto next=change&&id!=GUID_NULL?DesktopParking::Create(wake,id):nullptr;
    if(change&&id!=GUID_NULL&&!next)throw std::runtime_error("Desktop isolation unavailable");
    DWORD_PTR result=0;
    Check(SendMessageTimeoutW(relay,ShortcutsMessage,(win?1:0)|(winA?2:0)|(winN?4:0)|(winShiftS?8:0),1,SMTO_ABORTIFHUNG,4000,&result)!=0);
    if(result!=1)throw std::runtime_error("Native shortcut configuration rejected");
    // Never discard a live return ticket. Report the unchanged state to the
    // settings client, which will roll the checkbox back and explain why.
    if(!change||(old&&!old->CloseIfIdle()))return;
    desktopParking.store(next);
    desktopEvents.enabled=bool(next);
    parkingActive.store(bool(next));
    if(next)desktopEvents.Record(L"enabled");
}
LRESULT CALLBACK Broker::KeyboardEvent(int code, WPARAM message, LPARAM value)
{
    auto self = current;
    if (code != HC_ACTION || !self || !value)
        return CallNextHookEx(nullptr, code, message, value);
    auto const &key = *reinterpret_cast<KBDLLHOOKSTRUCT const *>(value);
    bool down = message == WM_KEYDOWN || message == WM_SYSKEYDOWN, up = message == WM_KEYUP || message == WM_SYSKEYUP;
    if (const unsigned bit = VolumeKeyQueue::Bit(key.vkCode)) {
        if (up && (self->capturedVolumeKeys & bit)) {
            self->capturedVolumeKeys &= ~bit;
            return 1;
        }
        if (down && self->volumeKeyCapture.load() && !self->winHeld &&
            !(key.flags & LLKHF_ALTDOWN) &&
            !((GetAsyncKeyState(VK_CONTROL) | GetAsyncKeyState(VK_SHIFT)) & 0x8000) &&
            self->wake->volumeKeys.TryPush(key.vkCode)) {
            self->capturedVolumeKeys |= bit;
            self->wake->Notify(2);
            return 1;
        }
        if (down) self->capturedVolumeKeys &= ~bit;
    }
    // Only while one observed desktop handoff is queued. Never extend its
    // original 90 ms deadline, even on an otherwise legitimate key release.
    auto &handoff=self->desktopForegrounds[self->desktopForegroundSerial%self->desktopForegrounds.size()];
    if(handoff.showInput){
        bool release=up&&!(key.flags&LLKHF_INJECTED)&&(key.vkCode=='D'||key.vkCode==VK_LWIN||key.vkCode==VK_RWIN);
        LASTINPUTINFO last{sizeof(last)};
        handoff.AdvanceRelease(release&&GetLastInputInfo(&last)?last.dwTime:0,key.time,release);
    }
    // OEM Fn utilities can emit injected volume keys. Other injected shortcuts
    // keep their existing pass-through behavior.
    if (key.flags & LLKHF_INJECTED){
        if(self->parkingActive.load()&&(key.vkCode=='D'||key.vkCode==VK_LWIN||key.vkCode==VK_RWIN))
            self->desktopChordSeen=GetTickCount64();
        return CallNextHookEx(nullptr, code, message, value);
    }
    if(key.vkCode=='D'&&self->desktopChord.Observe(key.vkCode,down,up,false,
        self->winHeld||(down&&self->parkingActive.load()&&((GetAsyncKeyState(VK_LWIN)|GetAsyncKeyState(VK_RWIN))&0x8000)),
        ((GetAsyncKeyState(VK_CONTROL)|GetAsyncKeyState(VK_MENU)|GetAsyncKeyState(VK_SHIFT))&0x8000)!=0)&&
        self->shortcutsSubscribed&&self->wantWindows){
        self->desktopChordSeen=GetTickCount64();
        self->desktopRepair.platform.chordInput.Begin(key.time);
        if(self->desktopPressCount<self->desktopPresses.size())
            self->desktopPresses[self->desktopPressCount++]=DesktopShortcutPress::Capture();
        else self->desktopPressOverflow=true;
        self->desktopRepairPending.store(true);
        if(!PostMessageW(self->relay,DesktopShortcutMessage,0,0)){
            self->desktopPressCount=0;self->desktopPressOverflow=false;
            self->desktopRepairPending.store(self->desktopRepair.target.has_value());
        }
    }
    else if(self->desktopPressCount||self->desktopRepair.NeedsTimer()||
        (self->desktopRepair.target&&self->desktopRepair.ReclaimInputWindow(GetTickCount64()))){
        auto &input=self->desktopRepair.platform.chordInput;
        if(up&&(key.vkCode=='D'||key.vkCode==VK_LWIN||key.vkCode==VK_RWIN)){
            LASTINPUTINFO previous{sizeof(previous)};
            input.Release(GetLastInputInfo(&previous)?previous.dwTime:0,key.time);
        }else input.invalidated=true;
    }
    if(up&&(key.vkCode=='D'||key.vkCode==VK_LWIN||key.vkCode==VK_RWIN))if(auto park=self->Parking()){
        LASTINPUTINFO previous{sizeof(previous)};
        if(GetLastInputInfo(&previous))park->KeyReleased(previous.dwTime,key.time);
    }
    if (key.vkCode == VK_LWIN || key.vkCode == VK_RWIN)
    {
        if (down)
        {
            self->startKeyDowns.fetch_add(1);
            unsigned asynchronous=((GetAsyncKeyState(VK_LWIN)&0x8000)?1u:0u)|((GetAsyncKeyState(VK_RWIN)&0x8000)?2u:0u);
            unsigned recovered=ReconcileStartWinKeys(self->winKeys,asynchronous);
            if(recovered!=self->winKeys){
                self->winKeys=recovered;self->winHeld=recovered!=0;
                if(!self->winHeld)self->winCombo=false;
                self->startStateRecoveries.fetch_add(1);
            }
            unsigned bit = key.vkCode == VK_LWIN ? 1 : 2;
            if (self->winKeys && !(self->winKeys & bit))
                self->winCombo = true;
            bool first = !self->winKeys;
            self->winKeys |= bit;
            self->winHeld = true;
            if(first&&self->parkingActive.load())self->desktopChord.Reconcile((GetAsyncKeyState('D')&0x8000)!=0);
            if (first) self->capturedChord=0;
            if (first)
                self->winCombo = ((GetAsyncKeyState('A') | GetAsyncKeyState('N')) & 0x8000) || (GetAsyncKeyState(VK_CONTROL) & 0x8000) || (GetAsyncKeyState(VK_MENU) & 0x8000) ||
                                 (GetAsyncKeyState(VK_SHIFT) & 0x8000);
        }
        else if (up && self->winHeld)
        {
            self->startKeyUps.fetch_add(1);
            self->winKeys &= ~(key.vkCode == VK_LWIN ? 1 : 2);
            self->winHeld = self->winKeys != 0;
            if (self->winHeld)
                return CallNextHookEx(nullptr, code, message, value);
            if (!self->winCombo && (self->shortcutModes.load() & 1))
            {
                // Let Windows handle the original key-up in fullscreen
                // and when dismissing its own Start menu.
                HWND foreground = GetForegroundWindow();
                if (magic::shell::FullscreenMonitor(foreground) || magic::shell::IsWindowsStartWindow(foreground)){
                    self->startPassThrough.fetch_add(1);
                    return CallNextHookEx(nullptr, code, message, value);
                }

                INPUT inputs[3]{};
                for (auto &input : inputs)
                {
                    input.type = INPUT_KEYBOARD;
                    input.ki.dwExtraInfo = 0x4d47434b;
                }
                inputs[0].ki.wVk = VK_NONAME;
                inputs[1].ki.wVk = VK_NONAME;
                inputs[1].ki.dwFlags = KEYEVENTF_KEYUP;
                inputs[2].ki.wVk = WORD(key.vkCode);
                inputs[2].ki.dwFlags = KEYEVENTF_KEYUP | KEYEVENTF_EXTENDEDKEY;
                auto press=self->pendingShortcutModes.Push(1);
                if(!press){self->startQueueFull.fetch_add(1);return CallNextHookEx(nullptr, code, message, value);}
                if (SendInput(3, inputs, sizeof(INPUT)) == 3)
                {
                    self->startQueued.fetch_add(1);
                    // A registered mask hotkey can still lose its WM_HOTKEY.
                    // The explicit token is the only delivery acknowledgment.
                    if(PostMessageW(self->relay,StartFallbackMessage,press,1))self->startBackupPosted.fetch_add(1);
                    else self->pendingShortcutModes.Cancel(press);
                    return 1;
                }
                self->startInputFailures.fetch_add(1); // UIPI is possible, not inferable from GetLastError.
                self->pendingShortcutModes.Cancel(press);
            }
        }
    }
    else if(key.vkCode==self->swallowedChord)
    {
        if(up)self->swallowedChord=0;
        return 1;
    }
    else if(self->winHeld && down)
    {
        unsigned mode=key.vkCode=='A'?2u:key.vkCode=='N'?4u:key.vkCode=='S'?8u:0u;
        bool enabled=self->shortcutsSubscribed && (self->shortcutModes.load()&mode)!=0;
        bool chord=enabled && mode!=8 && self->capturedChord==key.vkCode;
        bool first=enabled && AcceptShortcutPress(mode,self->winCombo,(GetAsyncKeyState(VK_SHIFT)&0x8000)!=0,
            ((GetAsyncKeyState(VK_CONTROL)|GetAsyncKeyState(VK_MENU))&0x8000)!=0,mode==8&&(GetAsyncKeyState('S')&0x8000)!=0);
        self->winCombo=true;
        if(first)
        {
            // Mark the already-forwarded Win as used, so releasing it cannot open
            // Windows Start after the letter press has been consumed.
            INPUT mask[2]{};
            for(auto &input:mask){input.type=INPUT_KEYBOARD;input.ki.wVk=VK_NONAME;input.ki.dwExtraInfo=0x4d47434b;}
            mask[1].ki.dwFlags=KEYEVENTF_KEYUP;
            auto press=self->pendingShortcutModes.Push(mode);
            if(!press){self->startQueueFull.fetch_add(1);return CallNextHookEx(nullptr, code, message, value);}
            if (SendInput(2, mask, sizeof(INPUT)) != 2)
            {
                self->startInputFailures.fetch_add(1);
                self->pendingShortcutModes.Cancel(press);
                return CallNextHookEx(nullptr, code, message, value);
            }
            self->startQueued.fetch_add(1);
            if (!PostMessageW(self->relay, StartFallbackMessage, press, mode))
            {
                self->pendingShortcutModes.Cancel(press);
                return CallNextHookEx(nullptr, code, message, value);
            }
            self->startBackupPosted.fetch_add(1);
            self->capturedChord = key.vkCode;
        }
        if(first||chord){self->swallowedChord=key.vkCode;return 1;}
        self->capturedChord=0;
    }
    return CallNextHookEx(nullptr, code, message, value);
}
void Broker::AppendInputLocks(JsonObject const &input)
{
    InputCapsSample sample;
    HWND expected=reinterpret_cast<HWND>(static_cast<uintptr_t>(_wcstoui64(input.GetNamedString(L"foregroundWindow",L"0").c_str(),nullptr,10)));
    if(!input.GetNamedBoolean(L"available",false)||!expected)sample.error=ERROR_NOT_READY;
    else {
        DWORD_PTR packed=0;SetLastError(0);
        // Only scalar values cross the timeout: no pointer into a sender stack
        // can outlive a stalled receiver. Sample on its actual input queue.
        if(SendMessageTimeoutW(relay,InputCapsMessage,reinterpret_cast<WPARAM>(expected),0,SMTO_ABORTIFHUNG|SMTO_BLOCK,50,&packed))
            sample=InputCapsSample::Unpack(static_cast<uint64_t>(packed));
        else {sample.error=GetLastError();if(!sample.error)sample.error=ERROR_TIMEOUT;}
    }
    Flag(input,L"capsLockAvailable",sample.available);
    Flag(input,L"capsLockEvent",sample.capsEvent);
    Text(input,L"capsLockSource",L"input-relay-thread");
    if(sample.available)Flag(input,L"capsLock",sample.locked);
    else Number(input,L"capsLockError",sample.error);
}
// Runs on the broker queue, never in the keyboard hook. No scan for a
// "likely" game: check only the immediately preceding foreground object.
void Broker::RecoverDesktopTransition(DesktopShortcutForeground const &event,ULONGLONG now)
{
    if(!parkingActive.load()||!desktopShortcutObserverActive.load()||desktopPressCount||desktopPressOverflow||
       event.serial!=desktopForegroundSerial||event.serial<=1||
       (desktopChordSeen&&now-desktopChordSeen<=400))return;
    auto const &prior=desktopForegrounds[(event.serial-1)%desktopForegrounds.size()];
    if(!event.Follows(prior,now)||event.window!=GetForegroundWindow()||
       !(event.marker||DesktopShortcutWindows::HasClass(event.window,L"MagicCompositionTrialWindow")||event.window==GetShellWindow()||DesktopShortcutWindows::HasClass(event.window,L"WorkerW"))||
       !DesktopShortcutWindows::Desktop(event.window))return;
    RECT bounds{};
    if(!GetWindowRect(prior.window,&bounds)||!EqualRect(&prior.bounds,&bounds))return;
    auto press=DesktopShortcutPress::Capture(prior.window);
    if(!press.fullscreen||press.pid!=prior.pid||press.thread!=prior.thread||
       DesktopShortcutWindows::Desktop(prior.window))return;
    if(!event.showInput){
        desktopEvents.Record(L"foreground_unconfirmed",prior.pid,event.at);
        return;
    }
    press.at=event.at;
    desktopRepair.platform.chordInput.Begin(event.showInput);
    if(!desktopRepair.platform.IntentCurrent()){
        desktopEvents.Record(L"handoff_input_changed",prior.pid,event.at);
        return;
    }
    desktopChordSeen=now;
    if(!desktopRepair.RecoverTransition(prior,event,press,GetTickCount64()))
        desktopEvents.Record(L"handoff_rejected",prior.pid,event.at);
}
void Broker::ArmDesktopRepair()
{
    desktopRepairPending.store(desktopRepair.target.has_value()||desktopPressCount!=0);
    if(!desktopRepair.NeedsTimer()){
        if(desktopTimerArmed)KillTimer(relay,3);
        desktopTimerArmed=false;
    }else if(!desktopTimerArmed){
        desktopTimerArmed=SetTimer(relay,3,30,nullptr)!=0;
        if(!desktopTimerArmed)desktopRepair.Timeout();
    }
    desktopRepairPending.store(desktopRepair.target.has_value()||desktopPressCount!=0);
}
void Broker::Configure(bool w, bool s, bool input)
{
    wantWindows = w;
    wantSystem = s;
    wantInput = input;
    DWORD_PTR result = 0;
    Check(SendMessageTimeoutW(relay, ConfigureMessage, 0, 0, SMTO_ABORTIFHUNG, 4000, &result) != 0);
    if (result != 1)
        throw std::runtime_error("Event subscription failed");
}
void Broker::ConfigureOnThread()
{
    // Reconcile the shared hook when window demand changes, including when
    // custom Win/Win+A/Win+N modes are all off. Test-only enumeration stays unhooked.
    if(shortcutsSubscribed)SendMessageW(relay,VolumeKeysMessage,volumeKeyCapture.load(),0);
    desktopShortcutObserverActive=keyboardHook&&shortcutsSubscribed&&wantWindows;
    if(!wantWindows){desktopForegrounds={};desktopChord={};desktopChordSeen=0;desktopRepair.Close();desktopRepairPending=false;desktopPressCount=0;desktopPressOverflow=false;KillTimer(relay,3);desktopTimerArmed=false;}
    if (wantInput)
    {
        if (!rawInputActive)
        {
            RAWINPUTDEVICE keyboard{1, 6, RIDEV_INPUTSINK, relay}; // Generic Desktop keyboard
            rawInputActive = RegisterRawInputDevices(&keyboard, 1, sizeof(keyboard)) != FALSE;
            rawInputError = rawInputActive ? 0 : GetLastError();
        }
        if (!shellInputActive)
        {
            if (!shellInputMessage) shellInputMessage = RegisterWindowMessageW(L"SHELLHOOK");
            shellInputActive = shellInputMessage && RegisterShellHookWindow(relay);
            shellInputError = shellInputActive ? 0 : GetLastError();
        }
    }
    else
    {
        if (rawInputActive)
        {
            RAWINPUTDEVICE keyboard{1, 6, RIDEV_REMOVE, nullptr};
            RegisterRawInputDevices(&keyboard, 1, sizeof(keyboard));
            rawInputActive = false;
        }
        if (shellInputActive) DeregisterShellHookWindow(relay);
        shellInputActive = false;
        rawInputError = shellInputError = 0;
        if (inputTimerArmed) KillTimer(relay, 2);
        inputTimerArmed = false;
        inputSamplesPending = 0;
        inputGesture = {};inputCapsCause.Reset();
    }
    if (wantWindows && hooks.empty())
    {
        for (auto range : std::vector<std::pair<DWORD, DWORD>>{{EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND},
                                                               {EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND},
                                                               {EVENT_SYSTEM_MOVESIZESTART, EVENT_SYSTEM_MOVESIZEEND},
                                                               {EVENT_OBJECT_CREATE, EVENT_OBJECT_NAMECHANGE},
                                                               {EVENT_OBJECT_CLOAKED, EVENT_OBJECT_UNCLOAKED}})
        {
            auto hook = SetWinEventHook(range.first, range.second, nullptr, WindowEvent, 0, 0,
                                        WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
            if (!hook)
                winrt::throw_last_error();
            hooks.push_back(hook);
        }
        hookCount = unsigned(hooks.size());
        windowSessionEvents=WTSRegisterSessionNotification(relay,NOTIFY_FOR_THIS_SESSION)!=FALSE;
        Refresh();
    }
    else if (!wantWindows && !hooks.empty())
    {
        for (auto hook : hooks)
            UnhookWinEvent(hook);
        hooks.clear();
        if(windowSessionEvents)WTSUnRegisterSessionNotification(relay);
        windowSessionEvents=false;
        hookCount = 0;
        KillTimer(relay, 1);
        pending.clear();
        std::scoped_lock lock(gate);
        windows.clear();taskbarPrompts={};inputTarget={};inputThread=0;inputUntil=0;
        Signal();
    }
    if (wantSystem && !systemListeners)
    {
        systemListeners = true;
        ac = RegisterPowerSettingNotification(relay, &GUID_ACDC_POWER_SOURCE, DEVICE_NOTIFY_WINDOW_HANDLE);
        battery =
            RegisterPowerSettingNotification(relay, &GUID_BATTERY_PERCENTAGE_REMAINING, DEVICE_NOTIFY_WINDOW_HANDLE);
        saver = RegisterPowerSettingNotification(relay, &GUID_POWER_SAVING_STATUS, DEVICE_NOTIFY_WINDOW_HANDLE);
        if (NotifyIpInterfaceChange(AF_UNSPEC, NetworkEvent, this, FALSE, &network) != NO_ERROR)
            network = nullptr;
        powerCount = unsigned(bool(ac)) + unsigned(bool(battery)) + unsigned(bool(saver));
        networkActive = network != nullptr;
    }
    else if (!wantSystem)
    {
        for (auto n : {ac, battery, saver})
            if (n)
                UnregisterPowerSettingNotification(n);
        ac = battery = saver = nullptr;
        if (network)
        {
            CancelMibChangeNotify2(network);
            network = nullptr;
        }
        powerCount = 0;
        networkActive = false;
        systemListeners = false;
    }
}
void Broker::QueueInputSamples()
{
    if (!wantInput) return;
    // A switch can take effect after the key-up or shell event. Bound the
    // catch-up to two reads and keep the first deadline during input bursts.
    inputSamplesPending = 2;
    if (inputTimerArmed) return;
    inputTimerArmed = SetTimer(relay, 2, 35, nullptr) != 0;
    if (!inputTimerArmed)
    {
        inputSamplesPending = 0;
        wake->Notify(256);
    }
}

LRESULT CALLBACK Broker::WindowProc(HWND hwnd, UINT message, WPARAM w, LPARAM l)
{
    auto *self = reinterpret_cast<Broker *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE)
    {
        self = static_cast<Broker *>(reinterpret_cast<CREATESTRUCTW *>(l)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (self)
        try
        {
            if(message==InputCapsMessage){
                auto expected=reinterpret_cast<HWND>(w);InputCapsPlatform platform;
                auto sample=ReadInputCaps(platform,expected,self->wantInput.load(),
                    self->inputCapsCause.Current(expected,GetTickCount64()));
                return static_cast<LRESULT>(sample.Pack());
            }
            if (message == ShortcutsMessage || message == VolumeKeysMessage)
            {
                const bool volumeMessage = message == VolumeKeysMessage;
                bool subscribed = (volumeMessage || l) ? self->shortcutsSubscribed : w != 0;
                unsigned modes = !volumeMessage && l ? static_cast<unsigned>(w) & 15u : self->shortcutModes.load();
                bool volume = volumeMessage ? w != 0 : self->volumeKeyCapture.load();
                const bool shortcutsNeeded = subscribed && modes;
                bool needed = shortcutsNeeded || (subscribed&&self->wantWindows) || volume; // Observe Win+D only during a live window subscription.
                if (needed && !self->keyboardHook)
                {
                    self->keyboardHook = SetWindowsHookExW(WH_KEYBOARD_LL, KeyboardEvent, GetModuleHandleW(nullptr), 0);
                    if (!self->keyboardHook) return 0;

                }
                else if (!needed && self->keyboardHook)
                {
                    if (!UnhookWindowsHookEx(self->keyboardHook)) return 0;
                    if (self->startHotkeyRegistered) UnregisterHotKey(hwnd, StartHotkey);
                    self->startHotkeyRegistered = false;
                    self->keyboardHook = nullptr;
                    self->swallowedChord = 0;
                    self->capturedVolumeKeys = 0;
                }
                if (shortcutsNeeded && !self->startHotkeyRegistered && self->foregroundDelegate)
                    self->startHotkeyRegistered = RegisterHotKey(hwnd, StartHotkey, MOD_WIN | MOD_NOREPEAT, VK_NONAME) != FALSE;
                else if (!shortcutsNeeded && self->startHotkeyRegistered) {
                    UnregisterHotKey(hwnd, StartHotkey);
                    self->startHotkeyRegistered = false;
                }
                if (modes != self->shortcutModes.load() || subscribed != self->shortcutsSubscribed)
                {
                    self->pendingShortcutModes.clear();
                    self->winHeld = self->winCombo = false;
                    self->capturedChord = 0;
                    self->winKeys = 0;
                }
                if(!subscribed){
                    if(auto park=self->Parking())park->Disarm();
                    self->desktopChord={};self->desktopRepair.Close();self->desktopRepairPending=false;
                    self->desktopForegrounds={};self->desktopChordSeen=0;
                    self->desktopPressCount=0;self->desktopPressOverflow=false;KillTimer(hwnd,3);self->desktopTimerArmed=false;
                }
                self->shortcutsSubscribed = subscribed;
                self->desktopShortcutObserverActive=self->keyboardHook&&subscribed&&self->wantWindows;
                self->shortcutModes.store(modes);
                self->volumeKeyCapture.store(volume);
                self->shortcutHookActive.store(self->keyboardHook && shortcutsNeeded);
                self->volumeKeyHookActive.store(self->keyboardHook && volume);
                return 1;
            }
            if(message==DesktopShortcutMessage){
                if(!self->shortcutsSubscribed||!self->wantWindows||self->desktopPressOverflow){
                    if(auto park=self->Parking())park->Disarm();
                    self->desktopRepair.Clear();
                }else for(unsigned i=0;i<self->desktopPressCount;++i){
                    auto const&press=self->desktopPresses[i];
                    if(auto park=self->Parking()){
                        // The original repair owns its own reversal. Never turn a
                        // burst, new app or normal minimize into an old lab return.
                        if(!self->desktopRepair.target&&self->desktopPressCount==1&&
                           self->desktopRepair.platform.OriginDesktop(press)&&GetTickCount64()-press.at<=400&&
                           self->desktopRepair.platform.IntentCurrent()&&
                           park->Return(parking::Flow::ReturnReason::WinD,{},
                               self->desktopRepair.platform.chordInput.time))continue;
                        park->Disarm();
                    }
                    self->desktopRepair.Press(press,GetTickCount64());
                }
                self->desktopPressCount=0;self->desktopPressOverflow=false;
                self->ArmDesktopRepair();return 0;
            }
            if(message==DesktopForegroundMessage){
                auto serial=static_cast<unsigned>(w);
                auto &slot=self->desktopForegrounds[serial%self->desktopForegrounds.size()];
                if(slot.serial==serial){
                    const auto event=slot;
                    slot.showInput=0;
                    auto now=GetTickCount64();
                    if(!self->desktopRepair.target&&event.observed)
                        self->RecoverDesktopTransition(event,now);
                    else self->desktopRepair.ObserveForeground(event,now);
                }
                else self->desktopRepair.Timeout(); // Overflow never invents a desktop witness.
                self->ArmDesktopRepair();return 0;
            }
            if(message==DesktopActionCancelMessage){
                if(auto park=self->Parking())park->Disarm();
                self->desktopPressCount=0;self->desktopPressOverflow=false;
                self->desktopForegrounds={};
                self->desktopRepair.Clear();self->ArmDesktopRepair();return 1;
            }
            if(message==WM_TIMER&&w==3){
                KillTimer(hwnd,3);self->desktopTimerArmed=false;
                self->desktopRepair.Tick(GetTickCount64());
                self->ArmDesktopRepair();return 0;
            }
            bool registeredStart = message == WM_HOTKEY && w == StartHotkey &&
                (LOWORD(l) & ~MOD_NOREPEAT) == MOD_WIN && HIWORD(l) == VK_NONAME;
            if (registeredStart || message == StartFallbackMessage)
            {
                // WM_HOTKEY has no request identity. It grants foreground rights,
                // but must never pop a later Win+A/N when an old hotkey is late.
                if(registeredStart){if(self->keyboardHook&&self->startHotkeyRegistered&&self->foregroundDelegate)AllowSetForegroundWindow(self->foregroundDelegate);return 0;}
                if(!self->keyboardHook||!w||!self->pendingShortcutModes.Acknowledge(static_cast<std::uintptr_t>(w)))return 0;
                while(unsigned mode=self->pendingShortcutModes.TakeReady()){
                    if (!self->shortcutsSubscribed || !(self->shortcutModes.load() & mode)) continue;
                    if (self->foregroundDelegate) AllowSetForegroundWindow(self->foregroundDelegate);
                    if (mode == 2) self->quickSettingsEpoch.fetch_add(1);
                    else if (mode == 4) self->notificationsEpoch.fetch_add(1);
                    else if (mode == 1) self->startMenuEpoch.fetch_add(1);
                    self->startDelivered.fetch_add(1);self->startBackupUsed.fetch_add(1);
                    auto sequence=(self->shortcutDelivery.load()>>4)+1;
                    self->shortcutDelivery.store((sequence<<4)|mode);
                    self->wake->Notify(1024);
                }
                return 0;
            }
            // Reuse an existing Shell notification only as a reason to recheck.
            // Flashing alone neither identifies a request nor activates a window.
            if (self->wantWindows && self->shellInputActive && message == self->shellInputMessage && w == HSHELL_FLASH && l)
                PostMessageW(hwnd, EventMessage, EVENT_OBJECT_STATECHANGE, l);
            if ((self->shellInputActive && message == self->shellInputMessage && w == HSHELL_LANGUAGE) ||
                message == WM_INPUTLANGCHANGE)
                self->QueueInputSamples();
            if (message == WM_INPUT && self->wantInput)
            {
                RAWINPUT input{};
                UINT bytes = sizeof(input);
                UINT read = GetRawInputData(reinterpret_cast<HRAWINPUT>(l), RID_INPUT, &input, &bytes,
                                            sizeof(RAWINPUTHEADER));
                if (read != UINT(-1) && read >= sizeof(RAWINPUTHEADER) + sizeof(RAWKEYBOARD) &&
                    input.header.dwType == RIM_TYPEKEYBOARD && self->inputGesture.Observe(input.data.keyboard))
                {
                    self->inputCapsCause.Observe(input.data.keyboard,GetForegroundWindow(),GetTickCount64());
                    self->QueueInputSamples();
                }
                return DefWindowProcW(hwnd, message, w, l);
            }
            if (message == WM_TIMER && w == 2)
            {
                KillTimer(hwnd, 2);
                self->inputTimerArmed = false;
                if (self->wantInput && self->inputSamplesPending)
                {
                    self->wake->Notify(256);
                    if (--self->inputSamplesPending)
                        self->inputTimerArmed = SetTimer(hwnd, 2, 115, nullptr) != 0;
                }
                return 0;
            }
            // Resolve the broadcast id once per relay. Retry a failed registration
            // only on registered messages, never on every window update.
            if (!self->taskbarCreatedMessage && message >= 0xC000)
                self->taskbarCreatedMessage = RegisterWindowMessageW(L"TaskbarCreated");
            if (self->taskbarCreatedMessage && message == self->taskbarCreatedMessage)
            {
                self->wake->Notify(512);
                return 0;
            }
            if (message == ConfigureMessage)
            {
                self->ConfigureOnThread();
                return 1;
            }
            if(self->wantWindows){
                auto change=WindowSessionPolicy(message,w);
                if(change==WindowSessionChange::Clear){
                    self->desktopRepair.Clear();self->desktopRepairPending=false;self->desktopPressCount=0;self->desktopPressOverflow=false;KillTimer(hwnd,3);self->desktopTimerArmed=false;
                    KillTimer(hwnd,1);self->pending.clear();self->movingWindow=0;
                    {std::scoped_lock lock(self->gate);self->windows.clear();self->taskbarPrompts={};self->inputTarget={};self->inputThread=0;self->inputUntil=0;}
                    self->Signal();return TRUE;
                }
                if(change==WindowSessionChange::Refresh){self->Refresh();return TRUE;}
            }
            if (message == RefreshMessage)
            {
                self->Refresh();
                return 1;
            }
            if (message == EventMessage)
            {
                if (!self->wantWindows)
                    return 0;

                if (w == EVENT_OBJECT_DESTROY)
                    self->wake->TrayWindowDestroyed(reinterpret_cast<HWND>(l));
                self->events.fetch_add(1);
                bool signal = w == EVENT_SYSTEM_FOREGROUND;
                if (w == EVENT_SYSTEM_MOVESIZESTART)
                {
                    self->movingWindow = static_cast<uintptr_t>(l);
                    signal = true;
                }
                if (w == EVENT_SYSTEM_MOVESIZEEND ||
                    (w == EVENT_OBJECT_DESTROY && self->movingWindow == static_cast<uintptr_t>(l)))
                {
                    self->movingWindow = 0;
                    signal = true;
                }
                HWND target = reinterpret_cast<HWND>(l);
                bool replace = w == EVENT_OBJECT_DESTROY || w == EVENT_OBJECT_CREATE;
                if (replace || w == EVENT_OBJECT_HIDE || w == EVENT_OBJECT_CLOAKED)
                {
                    std::scoped_lock identityLock(self->gate);
                    if (replace && self->inputTarget.hwnd == target)
                    {
                        self->inputTarget = {}; self->inputThread = 0; self->inputUntil = 0;
                    }
                    signal |= self->taskbarPrompts.Update(target, 0, TaskbarPrompt::None);
                    if (replace) signal |= self->windows.erase(target) != 0;
                }
                // Publish a single complete transition, still before the 75 ms scan.
                if (signal) self->Signal();
                bool first = self->pending.empty();
                if (self->pending.size() < 512)
                    self->pending.insert(target);
                else if (!self->pending.contains(target))
                    self->overflow = true;
                if (first)
                    SetTimer(hwnd, 1, 75, nullptr);
                return 0;
            }
            if (message == WM_TIMER && w == 1)
            {
                KillTimer(hwnd, 1);
                self->Flush();
                return 0;
            }
            if ((message == WM_POWERBROADCAST && self->wantSystem) ||
                (message == WM_DISPLAYCHANGE && (self->wantSystem || self->wantWindows)))
            {
                if (message == WM_DISPLAYCHANGE) self->displayEpoch.fetch_add(1);
                self->Signal();
                return TRUE;
            }
        }
        catch (...)
        {
            self->RequestStop();
            return 0;
        }
    return DefWindowProcW(hwnd, message, w, l);
}
void CALLBACK Broker::WindowEvent(HWINEVENTHOOK, DWORD event, HWND hwnd, LONG object, LONG child, DWORD, DWORD eventTime)
{
    if (!current || !hwnd)
        return;
    if (event >= EVENT_OBJECT_CREATE && (object != OBJID_WINDOW || child != CHILDID_SELF))
        return;
    if (event >= EVENT_OBJECT_CREATE && event != EVENT_OBJECT_CREATE && event != EVENT_OBJECT_DESTROY &&
        event != EVENT_OBJECT_SHOW && event != EVENT_OBJECT_HIDE && event != EVENT_OBJECT_NAMECHANGE &&
        event != EVENT_OBJECT_LOCATIONCHANGE && event != EVENT_OBJECT_STATECHANGE &&
        event != EVENT_OBJECT_CLOAKED && event != EVENT_OBJECT_UNCLOAKED)
        return;
    // Invalidate immediately on this hook thread, before a queued D press can
    // resolve a destroyed/reused handle. The receipt property also guards reuse.
    if(event==EVENT_OBJECT_CREATE||event==EVENT_OBJECT_DESTROY)
        for(unsigned i=0;i<current->desktopPressCount;++i)
            if(current->desktopPresses[i].foreground==hwnd)current->desktopPresses[i].valid=false;
    if(event==EVENT_OBJECT_CREATE||event==EVENT_OBJECT_DESTROY)
        for(auto &receipt:current->desktopForegrounds)if(receipt.window==hwnd)receipt.valid=false;
    if(event==EVENT_SYSTEM_FOREGROUND){
        auto receipt=DesktopShortcutForeground::Capture(hwnd,eventTime);
        auto serial=++current->desktopForegroundSerial;if(!serial)serial=++current->desktopForegroundSerial;
        receipt.serial=serial;
        if(receipt.valid&&current->parkingActive.load()&&current->desktopShortcutObserverActive.load()&&
            hwnd==GetForegroundWindow()){
            receipt.observed=true;
            // Existing foreground event only. Never infer Win+D from a focus
            // change, a virtual desktop switch, or a renderer marker alone.
            auto now=GetTickCount64();
            auto const &prior=current->desktopForegrounds[(serial-1)%current->desktopForegrounds.size()];
            if(!current->desktopRepair.target&&!current->desktopPressCount&&receipt.Follows(prior,now)&&
               (receipt.marker||DesktopShortcutWindows::HasClass(hwnd,L"MagicCompositionTrialWindow")||hwnd==GetShellWindow()||DesktopShortcutWindows::HasClass(hwnd,L"WorkerW"))){
                bool windows=((GetAsyncKeyState(VK_LWIN)|GetAsyncKeyState(VK_RWIN))&0x8000)!=0;
                bool d=(GetAsyncKeyState('D')&0x8000)!=0;
                LASTINPUTINFO last{sizeof(last)};
                bool modified=((GetAsyncKeyState(VK_SHIFT)|GetAsyncKeyState(VK_CONTROL)|GetAsyncKeyState(VK_MENU)|
                    GetAsyncKeyState(VK_LBUTTON)|GetAsyncKeyState(VK_RBUTTON)|GetAsyncKeyState(VK_MBUTTON))&0x8000)!=0;
                if(windows&&d&&GetLastInputInfo(&last)&&DesktopShortcutChord::Fresh(now,current->desktopChordSeen,last.dwTime,windows,d,modified)){
                    receipt.showInput=last.dwTime;
                    if(current->winHeld)current->winCombo=true;
                }
            }
        }
        current->desktopForegrounds[serial%current->desktopForegrounds.size()]=receipt;
        if(!PostMessageW(current->relay,DesktopForegroundMessage,serial,0)){
            current->desktopForegrounds[serial%current->desktopForegrounds.size()].showInput=0;
            current->desktopRepair.Timeout();current->ArmDesktopRepair();
        }
    }
    // Foreground events go through the posted queue so an earlier physical
    // D press establishes its restore context before Windows restores other apps.
    if(event!=EVENT_SYSTEM_FOREGROUND){
        current->desktopRepair.Observe(event,hwnd,GetTickCount64());
        current->ArmDesktopRepair();
    }
    if(auto park=current->Parking();park&&(event==EVENT_OBJECT_DESTROY||event==EVENT_OBJECT_CREATE||
       event==EVENT_OBJECT_UNCLOAKED||event==EVENT_OBJECT_CLOAKED||event==EVENT_SYSTEM_MINIMIZEEND))
        park->WindowChanged(hwnd,event==EVENT_OBJECT_DESTROY||event==EVENT_OBJECT_CREATE);
    current->dockProgress->Observe(event, hwnd);
    PostMessageW(current->relay, EventMessage, event, reinterpret_cast<LPARAM>(hwnd));
}
void CALLBACK Broker::NetworkEvent(PVOID context, MIB_IPINTERFACE_ROW *, MIB_NOTIFICATION_TYPE)
{
    static_cast<Broker *>(context)->Signal();
}
bool Broker::ReadWindow(HWND hwnd, WindowInfo &out, TaskbarPrompt *prompt) const
{
    if (prompt) *prompt = TaskbarPrompt::None;
    if (!IsWindowVisible(hwnd) || GetAncestor(hwnd, GA_ROOT) != hwnd || hwnd == GetShellWindow())
        return false;
    if (!WindowTaskbarStyle(hwnd))
        return false;
    DWORD cloaked = 0;
    const bool cloakKnown = SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked)));
    if (cloaked)
        return false;
    GetWindowThreadProcessId(hwnd, &out.pid);
    if (!out.pid || out.pid == GetCurrentProcessId())
        return false;
    Handle process{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, out.pid)};
    if (!process.value)
    {
        const DWORD error = GetLastError();
        identityReadFailures.fetch_add(1);
        if (prompt && ProtectedInterimWindow(hwnd, error, cloakKnown)) *prompt = TaskbarPrompt::Review;
        return false;
    }
    try
    {
        out.path = Image(process);
        if (SystemConsentImage(out.path))
        {
            if (prompt) *prompt = TaskbarPrompt::Verified;
            return false; // Keep the system entry out of generic Dock actions.
        }
        out.aumid=WindowPropertyApplicationId(hwnd);
        if(out.aumid.empty())out.aumid=ProcessApplicationId(process);
        if(out.aumid.empty())out.aumid=HostedApplicationId(hwnd,out.pid,out.path);
        out.created = Created(process);
        if(SecurityApplication(out.aumid)||StartMenuSurface(out.aumid))return false;
        out.applicationName=RegisteredBrowserAppName(out.path,out.aumid);
    }
    catch (...)
    {
        return false;
    }
    wchar_t title[513]{};
    GetWindowTextW(hwnd, title, 513);
    out.title = title;
    if (out.title.empty())
        return false;
    out.hwnd = hwnd;
    out.id = std::to_wstring(reinterpret_cast<uintptr_t>(hwnd)) + L":" + std::to_wstring(out.pid) + L":" +
             std::to_wstring(out.created);
    GetWindowRect(hwnd, &out.rect);
    out.dpi = GetDpiForWindow(hwnd);
    out.minimized = IsIconic(hwnd) != FALSE;
    return true;
}
BOOL CALLBACK Broker::Enumerate(HWND hwnd, LPARAM context)
{
    auto *self = reinterpret_cast<Broker *>(context);
    WindowInfo row;
    TaskbarPrompt prompt;
    if (self->ReadWindow(hwnd, row, &prompt))
    {
        if (self->collecting->size() < 512)
        {
            row.id += L":" + std::to_wstring(++self->windowGeneration);
            (*self->collecting)[hwnd] = std::move(row);
        }
        else
            self->windowLimitReached = true;
    }
    else if (prompt != TaskbarPrompt::None)
        self->collectingPrompts.Update(hwnd, row.pid, prompt);
    return TRUE;
}
void Broker::Refresh()
{
    std::map<HWND, WindowInfo> next;
    collecting = &next;
    collectingPrompts = {};
    overflow = false;
    windowLimitReached = false;
    enumerations.fetch_add(1);
    EnumWindows(Enumerate, reinterpret_cast<LPARAM>(this));
    collecting = nullptr;
    {
        std::scoped_lock lock(gate);
        windows.swap(next);
        taskbarPrompts = std::move(collectingPrompts);
    }
    Signal();
}
void Broker::Flush()
{
    if (overflow)
    {
        pending.clear();
        Refresh();
        return;
    }
    bool changedState = false;
    for (HWND hwnd : pending)
    {
        WindowInfo row;
        TaskbarPrompt prompt;
        bool valid = ReadWindow(hwnd, row, &prompt);
        std::scoped_lock lock(gate);
        changedState |= taskbarPrompts.Update(hwnd, row.pid, prompt);
        auto it = windows.find(hwnd);
        if (valid)
        {
            bool same = it != windows.end() && it->second.pid == row.pid && it->second.created == row.created &&
                        it->second.title == row.title && it->second.path == row.path && it->second.aumid == row.aumid &&
                        it->second.applicationName == row.applicationName &&
                        EqualRect(&it->second.rect, &row.rect) && it->second.dpi == row.dpi &&
                        it->second.minimized == row.minimized;
            if (!same && (it != windows.end() || windows.size() < 512))
            {
                if (it != windows.end() && it->second.pid == row.pid && it->second.created == row.created)
                    row.id = it->second.id;
                else
                    row.id += L":" + std::to_wstring(++windowGeneration);
                windows[hwnd] = std::move(row);
                changedState = true;
            }
            else if (!same)
                windowLimitReached = true;
        }
        else if (it != windows.end())
        {
            windows.erase(it);
            changedState = true;
        }
    }
    pending.clear();
    if (changedState)
        Signal();
}
JsonObject Broker::Health()
{
    JsonObject o;
    Text(o, L"protocol", Protocol);
    Text(o, L"implementation", L"win32-native");
    Number(o, L"pid", GetCurrentProcessId());
    Number(o, L"revision", double(Revision()));
    Flag(o, L"windowsSubscribed", wantWindows);
    Flag(o,L"windowSessionEvents",windowSessionEvents);
    Number(o, L"startMenuEpoch", double(startMenuEpoch.load()));
    Number(o, L"quickSettingsEpoch", double(quickSettingsEpoch.load()));
    Number(o, L"notificationsEpoch", double(notificationsEpoch.load()));
    Number(o, L"shortcutModes", shortcutModes.load());
    Flag(o,L"winDActive",parkingActive.load());
    JsonObject start;
    Number(start,L"keyDowns",double(startKeyDowns.load()));Number(start,L"keyUps",double(startKeyUps.load()));
    Number(start,L"queued",double(startQueued.load()));Number(start,L"delivered",double(startDelivered.load()));
    Number(start,L"inputFailures",double(startInputFailures.load()));Number(start,L"backupPosted",double(startBackupPosted.load()));
    Number(start,L"backupUsed",double(startBackupUsed.load()));Number(start,L"queueFull",double(startQueueFull.load()));
    Number(start,L"stateRecoveries",double(startStateRecoveries.load()));Number(start,L"passThrough",double(startPassThrough.load()));
    o.Insert(L"startShortcut",start);
    auto delivered=shortcutDelivery.load();
    Number(o,L"shortcutSequence",double(delivered>>4));Number(o,L"shortcutMode",double(delivered&15));
    Flag(o, L"shortcutHookActive",shortcutHookActive.load());
    Flag(o,L"desktopShortcutObserverActive",desktopShortcutObserverActive.load());
    Number(o,L"desktopShortcutMinimized",static_cast<double>(desktopRepair.minimized.load()));
    Number(o,L"desktopShortcutRestored",static_cast<double>(desktopRepair.restored.load()));
    Flag(o, L"volumeKeyCapture", volumeKeyCapture.load());
    Flag(o, L"volumeKeyHookActive", volumeKeyHookActive.load());
    Flag(o, L"inputSubscribed", wantInput);
    Flag(o, L"inputRawEvents", rawInputActive);
    Flag(o, L"inputShellEvents", shellInputActive);
    Number(o, L"inputRawError", rawInputError.load());
    Number(o, L"inputShellError", shellInputError.load());
    Flag(o, L"systemSubscribed", wantSystem);
    Number(o, L"windowEvents", double(events.load()));
    Number(o, L"windowIdentityReadFailures", double(identityReadFailures.load()));
    Number(o, L"windowEnumerations", double(enumerations.load()));
    Number(o, L"systemSamples", double(samples.load()));
    Number(o, L"nativeHooks", hookCount);
    Number(o, L"powerRegistrations", powerCount);
    Flag(o, L"networkNotificationActive", networkActive);
    JsonArray implemented;
    for (auto s : {L"system-memory",
                   L"system-cpu",
                   L"power",
                   L"network-interfaces",
                   L"displays",
                   L"window-tracking",
                   L"window-actions",
                   L"audio-output-volume",
                   L"media-sessions",
                   L"keyboard-layouts",
                   L"wifi-interfaces",
                   L"wifi-profile-actions",
                   L"bluetooth-paired-devices",
                   L"notifications-access",
                   L"tsf-profile-enumeration",
                   L"native-config-storage",
                   L"native-tray-capture-actions",
                   L"notification-independent-identity-consent",
                   L"audio-default-device-compat",
                   L"audio-input-volume-settings",
                   L"application-mixer",
                   L"bluetooth-pair-connect-radio",
                   L"wifi-user-network-create",
                   L"gpu-metrics-on-demand",
                   L"fixed-volume-storage",
                   L"network-rates",
                   L"configuration-launch-resolution"})
        implemented.Append(JsonValue::CreateStringValue(s));
    o.Insert(L"implemented", implemented);
    Flag(o, L"manualAcceptanceRequired", true);
    JsonArray pendingCapabilities;
    for (auto s : {L"tsf-foreground-profile-events", L"third-party-plugins"})
        pendingCapabilities.Append(JsonValue::CreateStringValue(s));
    o.Insert(L"unavailable", pendingCapabilities);
    return o;
}
static BOOL CALLBACK Monitor(HMONITOR monitor, HDC, LPRECT, LPARAM list)
{
    auto *rows = reinterpret_cast<JsonArray *>(list);
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(monitor, &info))
        return TRUE;
    JsonObject o;
    Text(o, L"id", info.szDevice);
    Number(o, L"left", info.rcMonitor.left);
    Number(o, L"top", info.rcMonitor.top);
    Number(o, L"width", info.rcMonitor.right - info.rcMonitor.left);
    Number(o, L"height", info.rcMonitor.bottom - info.rcMonitor.top);
    Number(o, L"workTop", info.rcWork.top);
    Number(o, L"workBottom", info.rcWork.bottom);
    UINT x = 96, y = 96;
    GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &x, &y);
    Number(o, L"dpi", x);
    Flag(o, L"primary", (info.dwFlags & MONITORINFOF_PRIMARY) != 0);
    rows->Append(o);
    return TRUE;
}
JsonObject Broker::Snapshot(bool sampleSystem)
{
    std::scoped_lock sampling(samplingGate);
    JsonObject o = Health();
    if(auto park=Parking())park->Snapshot(o);
    JsonArray rows;
    HWND foreground = GetForegroundWindow();
    if (wantInput)
        Text(o, L"inputForegroundWindow", std::to_wstring(reinterpret_cast<uintptr_t>(foreground)));
    size_t estimatedBytes = 0;
    bool truncated = windowLimitReached;
    {
        std::scoped_lock lock(gate);
        for (auto const &[hwnd, row] : windows)
        {
            estimatedBytes += 6 * (row.title.size() + row.path.size() + row.id.size() + row.aumid.size() + row.applicationName.size()) + 512;
            if (estimatedBytes > 750000)
            {
                truncated = true;
                break;
            }
            JsonObject w;
            Text(w, L"id", row.id);
            Text(w, L"hwnd", std::to_wstring(reinterpret_cast<uintptr_t>(hwnd)));
            Text(w, L"processCreated", std::to_wstring(row.created));
            Number(w, L"pid", row.pid);
            Text(w, L"title", row.title);
            Text(w, L"executable", row.path);
            Text(w, L"aumid", row.aumid);
            if(!row.applicationName.empty())Text(w,L"applicationName",row.applicationName);
            Number(w, L"dpi", row.dpi);
            Number(w, L"left", row.rect.left);
            Number(w, L"top", row.rect.top);
            Number(w, L"right", row.rect.right);
            Number(w, L"bottom", row.rect.bottom);
            Flag(w, L"minimized", row.minimized);
            Flag(w, L"focused", foreground == hwnd);
            rows.Append(w);
        }
    }
    o.Insert(L"windows", rows);
    Flag(o, L"windowsTruncated", truncated);
    Flag(o, L"windowMoving", movingWindow.load() != 0);
    {
        std::scoped_lock identityLock(gate);
        const auto promptState = taskbarPrompts.Current([](HWND window, DWORD pid, TaskbarPrompt kind) {
            DWORD livePid = 0;
            if (!GetWindowThreadProcessId(window, &livePid) || livePid != pid || !IsWindowVisible(window)) return false;
            return kind != TaskbarPrompt::Review || IsIconic(window) != FALSE;
        });
        Flag(o, L"uacPending", promptState == TaskbarPrompt::Verified);
        Flag(o, L"taskbarReviewPending", promptState == TaskbarPrompt::Review);
    }
    Number(o, L"displayEpoch", double(displayEpoch.load()));
    JsonArray monitors;
    EnumDisplayMonitors(nullptr, nullptr, Monitor, reinterpret_cast<LPARAM>(&monitors));
    o.Insert(L"displays", monitors);
    if (sampleSystem)
    {
        samples.fetch_add(1);
        MEMORYSTATUSEX memory{};
        memory.dwLength = sizeof(memory);
        Check(GlobalMemoryStatusEx(&memory) != FALSE);
        JsonObject data;
        Number(data, L"memoryTotalBytes", double(memory.ullTotalPhys));
        Number(data, L"memoryAvailableBytes", double(memory.ullAvailPhys));
        Number(data, L"memoryLoadPercent", memory.dwMemoryLoad);
        FILETIME idle{}, kernel{}, user{};
        Check(GetSystemTimes(&idle, &kernel, &user) != FALSE);
        auto i = Ticks(idle), k = Ticks(kernel), u = Ticks(user);
        if (priorKernel && k + u > priorKernel + priorUser)
        {
            double busy = 1.0 - double(i - priorIdle) / double(k - priorKernel + u - priorUser);
            Number(data, L"cpuPercent", std::clamp(busy * 100.0, 0.0, 100.0));
        }
        else
            data.Insert(L"cpuPercent", JsonValue::CreateNullValue());
        priorIdle = i;
        priorKernel = k;
        priorUser = u;
        SYSTEM_POWER_STATUS power{};
        if (GetSystemPowerStatus(&power))
        {
            JsonObject p;
            Number(p, L"acLineStatus", power.ACLineStatus);
            if (power.BatteryLifePercent <= 100)
                Number(p, L"batteryPercent", power.BatteryLifePercent);
            else
                p.Insert(L"batteryPercent", JsonValue::CreateNullValue());
            Number(p, L"batteryFlags", power.BatteryFlag);
            Number(p, L"powerSaver", power.SystemStatusFlag);
            ReadPowerMode(p,power);
            auto tick=GetTickCount64();
            if(!batteryDetailsTick || tick-batteryDetailsTick>=300000){
                batteryDetails=ReadBatteryDetails();batteryDetailsTick=tick;
            }
            p.Insert(L"batteries",batteryDetails);
            data.Insert(L"power", p);
        }
        data.Insert(L"metrics", metrics->Sample());
        JsonArray interfaces;
        std::map<uint64_t, std::pair<uint64_t, uint64_t>> networkNow;
        double receivedRate = 0, sentRate = 0;
        ULONGLONG nowTick = GetTickCount64();
        MIB_IF_TABLE2 *table = nullptr;
        if (GetIfTable2(&table) == NO_ERROR)
        {
            for (ULONG n = 0; n < table->NumEntries && interfaces.Size() < 128; n++)
            {
                auto const &item = table->Table[n];
                if (item.Type == IF_TYPE_SOFTWARE_LOOPBACK)
                    continue;
                JsonObject itemJson;
                Text(itemJson, L"name", item.Alias);
                Number(itemJson, L"index", item.InterfaceIndex);
                Flag(itemJson, L"up", item.OperStatus == IfOperStatusUp);
                Text(itemJson, L"receivedBytes", std::to_wstring(item.InOctets));
                Text(itemJson, L"sentBytes", std::to_wstring(item.OutOctets));
                if (item.OperStatus == IfOperStatusUp && item.InterfaceAndOperStatusFlags.HardwareInterface)
                {
                    auto key = item.InterfaceLuid.Value;
                    networkNow[key] = {item.InOctets, item.OutOctets};
                    auto prior = priorNetwork.find(key);
                    if (networkTick && nowTick > networkTick && prior != priorNetwork.end())
                    {
                        if (item.InOctets >= prior->second.first)
                            receivedRate +=
                                double(item.InOctets - prior->second.first) * 1000 / (nowTick - networkTick);
                        if (item.OutOctets >= prior->second.second)
                            sentRate += double(item.OutOctets - prior->second.second) * 1000 / (nowTick - networkTick);
                    }
                }
                interfaces.Append(itemJson);
            }
            FreeMibTable(table);
        }
        data.Insert(L"networkInterfaces", interfaces);
        if (networkTick)
        {
            Number(data, L"receivedBytesPerSecond", receivedRate);
            Number(data, L"sentBytesPerSecond", sentRate);
        }
        priorNetwork = std::move(networkNow);
        networkTick = nowTick;
        o.Insert(L"system", data);
    }
    return o;
}
namespace {
bool ReadInputIdentity(HWND hwnd, WindowInfo &out, DWORD &thread)
{
    if(!hwnd || !IsWindowVisible(hwnd) || IsIconic(hwnd))return false;
    thread=GetWindowThreadProcessId(hwnd,&out.pid);
    if(!thread || !out.pid)return false;
    DWORD cloaked=0;DwmGetWindowAttribute(hwnd,DWMWA_CLOAKED,&cloaked,sizeof(cloaked));
    if(cloaked)return false;
    Handle process{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,out.pid)};
    if(!process.value)return false;
    try{
        out.created=Created(process);
        UINT32 count=0;
        if(GetApplicationUserModelId(process,&count,nullptr)==ERROR_INSUFFICIENT_BUFFER && count<=512){
            std::wstring app(count,L'\0');
            if(GetApplicationUserModelId(process,&count,app.data())==ERROR_SUCCESS){
                app.resize(wcslen(app.c_str()));if(SecurityApplication(app))return false;
            }
        }
    }catch(...){return false;}
    DWORD finalPid=0;
    if(GetWindowThreadProcessId(hwnd,&finalPid)!=thread || finalPid!=out.pid)return false;
    out.hwnd=hwnd;return true;
}
}
JsonObject Broker::CaptureInputTarget(DWORD popupProcess)
{
    JsonObject result;Flag(result,L"available",false);
    HWND foreground=GetForegroundWindow();DWORD pid=0;
    GetWindowThreadProcessId(foreground,&pid);
    wchar_t cls[96]{};GetClassNameW(foreground,cls,96);
    bool ownPopup=pid==popupProcess && (wcscmp(cls,L"MagicCompositionPopupWindow")==0 ||
        wcscmp(cls,L"MagicCompositionInputHost")==0 || wcscmp(cls,L"MagicCompositionNativeBar")==0 ||
        wcscmp(cls,L"MagicNativeDwmPreview")==0);
    if(ownPopup){
        std::wstring id;{std::scoped_lock lock(gate);id=inputTarget.id;}
        if(!id.empty())try{auto target=ResolveInputWindow(id);Text(result,L"id",target.id);Flag(result,L"available",true);return result;}catch(std::invalid_argument const&){}
    }else{
        WindowInfo target;DWORD thread=0;
        if(ReadInputIdentity(foreground,target,thread) && foreground==GetForegroundWindow()){
            std::scoped_lock lock(gate);
            target.id=L"input:"+std::to_wstring(reinterpret_cast<uintptr_t>(target.hwnd))+L":"+
                std::to_wstring(target.pid)+L":"+std::to_wstring(target.created)+L":"+std::to_wstring(++inputGeneration);
            inputTarget=target;inputThread=thread;inputUntil=GetTickCount64()+120000;
            Text(result,L"id",target.id);Flag(result,L"available",true);return result;
        }
    }
    Text(result,L"status",L"input_target_unavailable");return result;
}
WindowInfo Broker::ResolveInputWindow(std::wstring const &id)
{
    WindowInfo selected;DWORD thread=0;
    {
        std::scoped_lock lock(gate);
        if(id.empty() || inputTarget.id!=id || GetTickCount64()>inputUntil)
            throw std::invalid_argument("Input target expired; reopen the keyboard panel");
        selected=inputTarget;thread=inputThread;
    }
    WindowInfo now;DWORD nowThread=0;
    if(!ReadInputIdentity(selected.hwnd,now,nowThread) || now.pid!=selected.pid ||
        now.created!=selected.created || nowThread!=thread)
        throw std::invalid_argument("Input target expired; reopen the keyboard panel");
    now.id=selected.id;return now;
}
WindowInfo Broker::ResolveWindow(std::wstring const &id)
{
    WindowInfo selected;
    {
        std::scoped_lock lock(gate);
        auto found =
            std::find_if(windows.begin(), windows.end(), [&](auto const &item) { return item.second.id == id; });
        if (found == windows.end())
            throw std::invalid_argument("Window identity expired");
        selected = found->second;
    }
    WindowInfo now;
    if (!ReadWindow(selected.hwnd, now) || now.pid != selected.pid || now.created != selected.created)
        throw std::invalid_argument("Window identity expired");
    now.id = selected.id;
    return now;
}
// Drain only on the authenticated change stream. Never replay a move in
// ordinary provider reads, cached snapshots or diagnostics.
void Broker::AppendDesktopEvents(JsonObject const&result)
{
    if(!desktopEvents.enabled||!desktopEvents.ready)return;
    auto batch=desktopEvents.Drain();
    if(!batch.notes.empty()){
        JsonArray rows;
        auto now=GetTickCount64();
        for(auto const&n:batch.notes){
            JsonObject row;
            Text(row,L"stage",n.stage);Number(row,L"pid",n.pid);
            Number(row,L"ageMs",double(now-n.tick));Number(row,L"elapsedMs",n.elapsed);
            rows.Append(row);
        }
        result.Insert(L"winDTrace",rows);
        if(batch.lost)Number(result,L"winDLost",batch.lost);
    }
    if(batch.transfer){
        auto const&t=*batch.transfer;
        wchar_t source[40]{},destination[40]{};
        if(!StringFromGUID2(t.origin,source,40)||!StringFromGUID2(t.reserved,destination,40)){
            desktopEvents.Reply(t.request,DesktopShortcutEvents::Outcome::Declined);return;
        }
        JsonObject move;
        Text(move,L"request",std::to_wstring(t.request));
        Text(move,L"hwnd",std::to_wstring(reinterpret_cast<UINT_PTR>(t.window)));
        Text(move,L"pid",std::to_wstring(t.pid));Text(move,L"thread",std::to_wstring(t.thread));
        Text(move,L"created",std::to_wstring(t.created));Text(move,L"path",t.image);
        Text(move,L"windowClass",t.windowClass);Text(move,L"receipt",std::to_wstring(t.receipt));
        Text(move,L"origin",source);Text(move,L"reserved",destination);
        Text(move,L"queued",std::to_wstring(t.queued));Text(move,L"input",std::to_wstring(t.input));
        Flag(move,L"back",t.back);result.Insert(L"winDMove",move);
    }
}
JsonObject Broker::Action(JsonObject const &request)
{
    auto action = RequiredText(request, L"action", 32);
    if(action==L"wind-result"){
        using Outcome=DesktopShortcutEvents::Outcome;
        auto id=RequiredText(request,L"request",20);
        auto result=RequiredText(request,L"outcome",10);
        JsonObject reply;
        bool valid=id.find_first_not_of(L"0123456789")==id.npos&&
            (result==L"submitted"||result==L"declined"||result==L"uncertain");
        auto serial=valid?std::stoull(id):0;
        auto outcome=result==L"submitted"?Outcome::Submitted:result==L"declined"?Outcome::Declined:Outcome::Uncertain;
        bool accepted=serial&&desktopEvents.Reply(serial,outcome);
        if(serial&&!accepted){
            if(auto park=Parking())accepted=park->LateReply(serial,outcome==Outcome::Declined);
            if(accepted)desktopEvents.Record(outcome==Outcome::Declined?L"late_declined":L"late_ack");
        }
        Flag(reply,L"accepted",accepted);
        return reply;
    }
    if(action==L"parked-return"){
        JsonObject reply;
        auto park=Parking();
        bool accepted=park&&park->Return(parking::Flow::ReturnReason::Dock,RequiredText(request,L"windowId",32));
        Flag(reply,L"accepted",accepted);
        Text(reply,L"status",accepted?L"queued":L"expired");
        return reply;
    }
    auto now = ResolveWindow(RequiredText(request, L"windowId"));
    JsonObject o;
    Text(o,L"action",action);
    if(action==L"inspect") {
        Flag(o,L"accepted",true);Text(o,L"hwnd",std::to_wstring(reinterpret_cast<uintptr_t>(now.hwnd)));
        Text(o,L"pid",std::to_wstring(now.pid));Text(o,L"created",std::to_wstring(now.created));Text(o,L"path",now.path);
        return o;
    }
    if(action!=L"close" && action!=L"minimize" && action!=L"restore" && action!=L"activate")throw std::invalid_argument("Unsupported window action");
    // A validated user Dock/action request supersedes both queued Win+D work
    // and its retained receipt. A delayed repair must not re-minimize it.
    if(!CancelDesktopBeforeWindowAction(relay,desktopRepairPending.load())){
        Flag(o,L"accepted",false);Flag(o,L"needsElevation",false);
        Text(o,L"status",L"desktop_session_cancel_timeout");return o;
    }
    now=ResolveWindow(RequiredText(request,L"windowId")); // Revalidate after the bounded own-relay wait.
    Handle process{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,now.pid)};
    HANDLE rawToken=nullptr;TOKEN_ELEVATION elevation{};DWORD count=0;
    bool known=process.value&&OpenProcessToken(process,TOKEN_QUERY,&rawToken);
    Handle token{rawToken};
    known=known&&GetTokenInformation(token,TokenElevation,&elevation,sizeof(elevation),&count);
    if(!known || elevation.TokenIsElevated) {
        Flag(o,L"accepted",false);Flag(o,L"needsElevation",true);
        // The adapter delegated its click grant to this broker. A second grant
        // to a different PID revokes the first one; return it before the adapter
        // hands this same interaction to its authenticated elevated helper.
        Flag(o,L"foregroundReturned",(action==L"activate"||action==L"restore") &&
            foregroundDelegate && AllowSetForegroundWindow(foregroundDelegate));
        Text(o,L"status",L"elevation_required");return o;
    }
    auto result=magic::window_action::Perform(now.hwnd,action);
    if(result.error==ERROR_ACCESS_DENIED && (action==L"activate"||action==L"restore"))
        Flag(o,L"foregroundReturned",foregroundDelegate && AllowSetForegroundWindow(foregroundDelegate));
    Flag(o,L"accepted",result.accepted);Flag(o,L"needsElevation",result.error==ERROR_ACCESS_DENIED);
    Flag(o,L"restored",result.restored);Flag(o,L"activated",result.activated);Flag(o,L"minimized",result.minimized);
    Flag(o,L"closeRequested",action==L"close"&&result.accepted);
    Number(o,L"win32Error",result.error);Text(o,L"status",result.accepted?(action==L"close"?L"close_requested":L"completed"):L"state_not_reached");
    return o;
}
void Broker::Pump(HANDLE parent)
{
    HANDLE waits[]{parent, stop};
    bool done = false;
    while (!done)
    {
        DWORD result = MsgWaitForMultipleObjectsEx(2, waits, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (result == WAIT_OBJECT_0 || result == WAIT_OBJECT_0 + 1)
            break;
        if (result == WAIT_FAILED)
            winrt::throw_last_error();
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
        {
            if (message.message == WM_QUIT)
            {
                done = true;
                break;
            }
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    SetEvent(stop);
}
} // namespace magic::system
