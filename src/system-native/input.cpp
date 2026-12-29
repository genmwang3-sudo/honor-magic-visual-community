#include "providers.h"
#include <msctf.h>
#include <imm.h>
#include "../window-action-helper/window-action.h"
namespace magic::system
{
namespace
{
std::wstring GuidText(GUID const &guid)
{
    wchar_t text[40]{};
    Check(StringFromGUID2(guid, text, 40) != 0);
    return text;
}
std::wstring ProfileId(TF_INPUTPROCESSORPROFILE const &p)
{
    return std::to_wstring(p.dwProfileType) + L":" + std::to_wstring(p.langid) + L":" + GuidText(p.clsid) + L":" +
           GuidText(p.guidProfile) + L":" + std::to_wstring(reinterpret_cast<uintptr_t>(p.hkl));
}
std::wstring LanguageName(LANGID language)
{
    wchar_t locale[LOCALE_NAME_MAX_LENGTH]{}, name[256]{};
    if (LCIDToLocaleName(MAKELCID(language, SORT_DEFAULT), locale, LOCALE_NAME_MAX_LENGTH, 0))
        GetLocaleInfoEx(locale, LOCALE_SLOCALIZEDDISPLAYNAME, name, 256);
    return name;
}
std::wstring LayoutId(HKL layout)
{
    return std::to_wstring(reinterpret_cast<uintptr_t>(layout));
}
LANGID LayoutLanguage(HKL layout)
{
    return LOWORD(reinterpret_cast<uintptr_t>(layout));
}
bool KeyboardProfile(TF_INPUTPROCESSORPROFILE const &p)
{
    return p.dwProfileType == TF_PROFILETYPE_KEYBOARDLAYOUT ||
           (p.dwProfileType == TF_PROFILETYPE_INPUTPROCESSOR && IsEqualGUID(p.catid, GUID_TFCAT_TIP_KEYBOARD));
}
std::vector<HKL> LoadedLayouts()
{
    int count = GetKeyboardLayoutList(0, nullptr);
    if (count < 0 || count > 128) throw std::runtime_error("Keyboard layout count exceeds bound");
    std::vector<HKL> layouts(size_t(count), nullptr);
    if (count) layouts.resize(std::clamp(GetKeyboardLayoutList(count, layouts.data()), 0, count));
    return layouts;
}
struct Profiles
{
    winrt::com_ptr<ITfInputProcessorProfiles> descriptions;
    winrt::com_ptr<ITfInputProcessorProfileMgr> manager;
    std::vector<TF_INPUTPROCESSORPROFILE> rows;
    Profiles()
    {
        winrt::check_hresult(CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER,
                                              __uuidof(ITfInputProcessorProfiles), descriptions.put_void()));
        manager = descriptions.as<ITfInputProcessorProfileMgr>();
        winrt::com_ptr<IEnumTfInputProcessorProfiles> enumeration;
        winrt::check_hresult(manager->EnumProfiles(0, enumeration.put()));
        if (!enumeration)
            throw std::runtime_error("Windows returned no input profile enumerator");
        TF_INPUTPROCESSORPROFILE profile{};
        ULONG fetched = 0;
        HRESULT enumerationResult = S_OK;
        while ((enumerationResult = enumeration->Next(1, &profile, &fetched)) == S_OK && fetched)
        {
            if (rows.size() >= 128)
                throw std::runtime_error("Input profile count exceeds bound");
            if (profile.dwProfileType == TF_PROFILETYPE_INPUTPROCESSOR ||
                profile.dwProfileType == TF_PROFILETYPE_KEYBOARDLAYOUT)
                rows.push_back(profile);
        }
        winrt::check_hresult(enumerationResult);
    }
    std::wstring Name(TF_INPUTPROCESSORPROFILE const &p) const
    {
        if (p.dwProfileType == TF_PROFILETYPE_INPUTPROCESSOR)
        {
            BSTR description = nullptr;
            HRESULT hr = descriptions->GetLanguageProfileDescription(p.clsid, p.langid, p.guidProfile, &description);
            std::wstring name;
            if (SUCCEEDED(hr) && description) name.assign(description, std::min<UINT>(SysStringLen(description), 512));
            SysFreeString(description);
            if (!name.empty()) return name;
        }
        return LanguageName(p.langid);
    }
};

std::wstring BaseKeyboardName(HKL layout)
{
    // Variant HKLs can contain a runtime identifier instead of a registered KLID.
    if (!layout || HIWORD(reinterpret_cast<uintptr_t>(layout)) != LayoutLanguage(layout)) return {};
    wchar_t key[96]{}, name[256]{};
    swprintf_s(key, L"SYSTEM\\CurrentControlSet\\Control\\Keyboard Layouts\\%08x", unsigned(LayoutLanguage(layout)));
    HKEY keyboard = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, key, 0, KEY_QUERY_VALUE, &keyboard) != ERROR_SUCCESS) return {};
    DWORD bytes = sizeof(name);
    auto status = RegLoadMUIStringW(keyboard, L"Layout Display Name", name, sizeof(name), &bytes, 0, nullptr);
    if (status != ERROR_SUCCESS) {
        bytes = sizeof(name);
        status = RegGetValueW(keyboard, nullptr, L"Layout Text", RRF_RT_REG_SZ, nullptr, name, &bytes);
    }
    RegCloseKey(keyboard);
    return status == ERROR_SUCCESS ? name : L"";
}

JsonObject LayoutRow(std::wstring const &id, LANGID language, bool selected, bool selectable)
{
    JsonObject row;
    Text(row, L"id", id);
    wchar_t locale[LOCALE_NAME_MAX_LENGTH]{};
    LCIDToLocaleName(MAKELCID(language, SORT_DEFAULT), locale, LOCALE_NAME_MAX_LENGTH, 0);
    Text(row, L"locale", locale);
    Text(row, L"name", LanguageName(language));
    Flag(row, L"selected", selected);
    Flag(row, L"selectable", selectable);
    return row;
}

JsonArray SelectorLayouts(JsonArray const &legacy, std::vector<HKL> const &layouts, HKL current, bool listed)
{
    Profiles profiles;
    std::vector<TF_INPUTPROCESSORPROFILE const *> offered;
    std::set<LANGID> serviceLanguages;
    std::set<HKL> represented;
    for (auto const &p : profiles.rows)
    {
        if (!KeyboardProfile(p) || !(p.dwFlags & TF_IPP_FLAG_ENABLED)) continue;
        if (p.dwProfileType == TF_PROFILETYPE_KEYBOARDLAYOUT &&
            (!p.hkl || (p.dwFlags & TF_IPP_FLAG_SUBSTITUTEDBYINPUTPROCESSOR))) continue;
        offered.push_back(&p);
        if (p.dwProfileType == TF_PROFILETYPE_INPUTPROCESSOR)
        {
            serviceLanguages.insert(p.langid);
            if (p.hklSubstitute) represented.insert(p.hklSubstitute);
            if (p.hkl) represented.insert(p.hkl);
        }
    }
    if (offered.empty()) return legacy;
    // A language's loaded HKL may only be the carrier for several text services.
    for (auto const &p : profiles.rows)
        if (p.dwProfileType == TF_PROFILETYPE_KEYBOARDLAYOUT && (p.dwFlags & TF_IPP_FLAG_SUBSTITUTEDBYINPUTPROCESSOR) &&
            serviceLanguages.contains(p.langid))
            represented.insert(p.hkl);

    BOOL local = TRUE;
    bool shared = SystemParametersInfoW(SPI_GETTHREADLOCALINPUTSETTINGS, 0, &local, 0) && !local;
    TF_INPUTPROCESSORPROFILE const *active = nullptr;
    TF_INPUTPROCESSORPROFILE const *candidate = nullptr;
    unsigned matches = 0;
    for (auto p : offered)
    {
        if (!current || p->langid != LayoutLanguage(current)) continue;
        if (p->dwProfileType == TF_PROFILETYPE_KEYBOARDLAYOUT && p->hkl != current) continue;
        if (p->dwProfileType == TF_PROFILETYPE_INPUTPROCESSOR && !represented.contains(current) &&
            HIWORD(reinterpret_cast<uintptr_t>(current)) != p->langid) continue;
        if (shared && (p->dwFlags & TF_IPP_FLAG_ACTIVE)) { active = p; break; }
        if (p->hklSubstitute && p->hklSubstitute != current) continue;
        candidate = p;
        ++matches;
    }
    if (!active && matches == 1) active = candidate;

    JsonArray choices;
    for (auto p : offered)
    {
        bool layout = p->dwProfileType == TF_PROFILETYPE_KEYBOARDLAYOUT;
        bool loaded = layout && (p->hkl != current || listed) &&
                      std::find(layouts.begin(), layouts.end(), p->hkl) != layouts.end();
        if (layout) represented.insert(p->hkl);
        auto row = LayoutRow(loaded ? LayoutId(p->hkl) : L"profile:" + ProfileId(*p), p->langid, p == active, true);
        auto name = layout ? BaseKeyboardName(p->hkl) : profiles.Name(*p);
        if (!name.empty()) Text(row, L"methodName", name);
        Flag(row, L"desktopScope", !loaded && !shared);
        choices.Append(row);
    }
    for (HKL layout : layouts)
    {
        if (!layout || represented.contains(layout)) continue;
        LANGID lang = LayoutLanguage(layout);
        if (serviceLanguages.contains(lang) && HIWORD(reinterpret_cast<uintptr_t>(layout)) == lang) continue;
        choices.Append(LayoutRow(LayoutId(layout), lang, layout == current && !active, layout != current || listed));
    }
    return choices;
}
WindowInfo FocusInputTarget(Broker &broker, std::wstring const &id)
{
    auto window = broker.ResolveInputWindow(id);
    if (window.hwnd != GetForegroundWindow() && !magic::window_action::Perform(window.hwnd, L"activate").accepted)
        throw std::invalid_argument("Input target could not be activated");
    if (window.hwnd != GetForegroundWindow()) throw std::invalid_argument("Foreground window changed");
    return broker.ResolveInputWindow(id);
}

JsonObject RequestLayout(HWND window, HKL selected)
{
    DWORD thread = GetWindowThreadProcessId(window, nullptr);
    GUITHREADINFO focus{sizeof(focus)};
    HWND receiver = window;
    if (GetGUIThreadInfo(thread, &focus) && focus.hwndFocus && GetAncestor(focus.hwndFocus, GA_ROOT) == window &&
        GetWindowThreadProcessId(focus.hwndFocus, nullptr) == thread) receiver = focus.hwndFocus;
    if (window != GetForegroundWindow()) throw std::invalid_argument("Foreground window changed");
    SetLastError(0);
    ULONGLONG begin = GetTickCount64();
    DWORD_PTR processed = 0;
    bool delivered = SendMessageTimeoutW(receiver, WM_INPUTLANGCHANGEREQUEST, INPUTLANGCHANGE_SYSCHARSET,
        reinterpret_cast<LPARAM>(selected), SMTO_ABORTIFHUNG | SMTO_BLOCK, 1000, &processed) != 0;
    DWORD error = delivered ? 0 : GetLastError();
    JsonObject result;
    Flag(result, L"accepted", delivered && GetKeyboardLayout(thread) == selected);
    Flag(result, L"delivered", delivered);
    Number(result, L"deliveryMs", double(GetTickCount64() - begin));
    Number(result, L"win32Error", error);
    return result;
}
} // namespace
JsonObject InputProfiles()
{
    JsonObject result;
    JsonArray rows;
    try
    {
        Profiles profiles;
        for (auto const &p : profiles.rows)
        {
            JsonObject row;
            Text(row, L"id", ProfileId(p));
            Number(row, L"languageId", p.langid);
            Text(row, L"languageName", LanguageName(p.langid));
            Text(row, L"kind", p.dwProfileType == TF_PROFILETYPE_INPUTPROCESSOR ? L"text-service" : L"keyboard-layout");
            Text(row, L"layoutId", std::to_wstring(reinterpret_cast<uintptr_t>(p.hkl)));
            Flag(row, L"enabled", (p.dwFlags & TF_IPP_FLAG_ENABLED) != 0);
            Flag(row, L"keyboard", KeyboardProfile(p));
            // TSF active flags describe the querying thread, not an arbitrary foreground app.
            Flag(row, L"activeInBackendThread", (p.dwFlags & TF_IPP_FLAG_ACTIVE) != 0);
            Text(row, L"name", profiles.Name(p));
            rows.Append(row);
        }
        Flag(result, L"available", true);
    }
    catch (winrt::hresult_error const &error)
    {
        Flag(result, L"available", false);
        Number(result, L"errorCode", error.code().value);
    }
    Text(result, L"selectionScope", L"current-desktop-explicit");
    Flag(result, L"foregroundProfileSelectionKnown", false);
    result.Insert(L"profiles", rows);
    return result;
}
JsonObject InputProfileSelect(JsonObject const &args, Broker &broker)
{
    // Session-wide activation is never inferred from a foreground-only request.
    if (RequiredText(args, L"scope", 32) != L"current-desktop")
        throw std::invalid_argument("Input profile activation requires explicit current-desktop scope");
    auto id = RequiredText(args, L"profileId", 256);
    auto targetId = RequiredText(args, L"windowId");
    bool fromSelector = targetId.starts_with(L"input:");
    Profiles profiles;
    for (auto const &p : profiles.rows)
        if (ProfileId(p) == id && (p.dwFlags & TF_IPP_FLAG_ENABLED) && (!fromSelector || KeyboardProfile(p)))
        {
            auto window = fromSelector ? FocusInputTarget(broker, targetId) : broker.ResolveWindow(targetId);
            if (window.hwnd != GetForegroundWindow()) throw std::invalid_argument("Foreground window changed");
            DWORD thread = GetWindowThreadProcessId(window.hwnd, nullptr);
            HKL previous = GetKeyboardLayout(thread), carrier = nullptr;
            if (fromSelector && LayoutLanguage(previous) != p.langid)
            {
                // DONTCARECURRENTINPUTLANGUAGE alone only queues a different-language
                // profile. First switch the captured input window to its backing layout.
                auto layouts = LoadedLayouts();
                carrier = p.dwProfileType == TF_PROFILETYPE_KEYBOARDLAYOUT ? p.hkl : p.hklSubstitute;
                if (p.dwProfileType == TF_PROFILETYPE_INPUTPROCESSOR &&
                    (LayoutLanguage(carrier) != p.langid || std::find(layouts.begin(), layouts.end(), carrier) == layouts.end()))
                {
                    auto sameLanguage = std::find_if(layouts.begin(), layouts.end(), [&](HKL h){ return LayoutLanguage(h) == p.langid; });
                    carrier = sameLanguage == layouts.end() ? nullptr : *sameLanguage;
                }
                if (!carrier) throw std::invalid_argument("No keyboard layout for the selected input language");
                auto change = RequestLayout(window.hwnd, carrier);
                if (!change.GetNamedBoolean(L"accepted") && LayoutLanguage(GetKeyboardLayout(thread)) != p.langid)
                    return change;
                window = broker.ResolveInputWindow(targetId);
                if (window.hwnd != GetForegroundWindow()) throw std::invalid_argument("Foreground window changed");
            }
            HRESULT hr = profiles.manager->ActivateProfile(p.dwProfileType, p.langid, p.clsid, p.guidProfile,
                p.dwProfileType == TF_PROFILETYPE_KEYBOARDLAYOUT ? p.hkl : nullptr,
                TF_IPPMF_FORSESSION | TF_IPPMF_DONTCARECURRENTINPUTLANGUAGE);
            if (hr != S_OK && carrier && previous && window.hwnd == GetForegroundWindow() && GetKeyboardLayout(thread) == carrier)
                RequestLayout(window.hwnd, previous);
            winrt::check_hresult(hr);
            JsonObject result;
            Flag(result, L"accepted", hr == S_OK);
            Text(result, L"scope", L"current-desktop");
            broker.wake->Notify(256);
            return result;
        }
    throw std::invalid_argument("Input profile is not enabled or no longer available");
}
JsonObject InputLayouts(HWND foreground, bool includeProfiles)
{
    bool followForeground = foreground == nullptr;
    if (followForeground) foreground = GetForegroundWindow();
    DWORD thread = foreground ? GetWindowThreadProcessId(foreground, nullptr) : 0;
    HWND receiver = foreground;
    GUITHREADINFO focus{sizeof(focus)};
    if (thread && GetGUIThreadInfo(thread, &focus) && focus.hwndFocus &&
        GetAncestor(focus.hwndFocus, GA_ROOT) == foreground)
    {
        if (DWORD focusThread = GetWindowThreadProcessId(focus.hwndFocus, nullptr))
        {
            thread = focusThread;
            receiver = focus.hwndFocus;
        }
    }
    // GetKeyboardLayout(0) would report the backend's layout during a focus gap.
    HKL current = thread ? GetKeyboardLayout(thread) : nullptr;
    auto layouts = LoadedLayouts();
    bool listed = current && std::find(layouts.begin(), layouts.end(), current) != layouts.end();
    if (current && !listed) layouts.push_back(current);
    JsonArray rows;
    for (auto layout : layouts)
    {
        if (!layout) continue;
        rows.Append(LayoutRow(LayoutId(layout), LayoutLanguage(layout), layout == current, layout != current || listed));
    }
    JsonObject result;
    Text(result, L"foregroundWindow", std::to_wstring(reinterpret_cast<uintptr_t>(foreground)));
    Flag(result, L"activeLayoutListed", listed);
    Text(result, L"sampleSource", !current ? L"unavailable" :
         receiver != foreground ? L"focused-control" : L"foreground-window");
    // Read-only IMM compatibility messages; failure leaves mode unknown.
    if (current && PRIMARYLANGID(LOWORD(reinterpret_cast<uintptr_t>(current))) == LANG_CHINESE)
    {
        if (auto ime = ImmGetDefaultIMEWnd(receiver))
        {
            DWORD_PTR open = 0, conversion = 0;
            SetLastError(0);
            constexpr UINT probe = SMTO_ABORTIFHUNG | SMTO_ERRORONEXIT;
            if (SendMessageTimeoutW(ime, WM_IME_CONTROL, WPARAM(0x0005), 0, probe, 45, &open) &&
                (!open || SendMessageTimeoutW(ime, WM_IME_CONTROL, WPARAM(0x0001), 0, probe, 45, &conversion)))
            {
                Flag(result, L"imeAvailable", true);
                Flag(result, L"imeOpen", open != 0);
                Flag(result, L"imeNative", (conversion & IME_CMODE_NATIVE) != 0);
            }
            else Number(result, L"imeError", GetLastError());
        }
    }
    bool stable = current && (!followForeground || GetForegroundWindow() == foreground);
    Flag(result, L"available", stable);
    if (!stable) Number(result, L"inputError", current ? ERROR_RETRY : ERROR_NOT_READY);
    Text(result, L"scope", L"foreground-window-keyboard-layout");
    if (includeProfiles)
    {
        // Enumerate TSF only when the selector opens, never on the foreground/input event path.
        try { rows = SelectorLayouts(rows, layouts, current, listed); }
        catch (winrt::hresult_error const &e) { Number(result, L"profileError", e.code().value); }
        catch (std::runtime_error const &) { Number(result, L"profileError", ERROR_INVALID_DATA); }
    }
    result.Insert(L"layouts", rows);
    return result;
}
JsonObject InputSelect(JsonObject const &args, Broker &broker)
{
    auto layoutId = RequiredText(args, L"layoutId", 32);
    // Validation does not need the two read-only IME queries in InputLayouts.
    HKL selected = nullptr;
    for (HKL layout : LoadedLayouts()) if (LayoutId(layout) == layoutId) selected = layout;
    if (!selected)
        throw std::invalid_argument("Keyboard layout is not available");
    auto window = FocusInputTarget(broker, RequiredText(args, L"windowId"));
    auto result = RequestLayout(window.hwnd, selected);
    broker.wake->Notify(256);
    return result;
}
} // namespace magic::system
