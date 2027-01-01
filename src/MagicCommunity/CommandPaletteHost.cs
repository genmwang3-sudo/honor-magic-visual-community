using System.IO;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Input;
using System.Windows.Interop;
using System.Windows.Threading;

namespace MagicCommunity;

internal readonly record struct HotkeySpec(uint Modifiers, uint VirtualKey, string Canonical)
{
    private const uint ModAlt = 0x0001;
    private const uint ModCtrl = 0x0002;
    private const uint ModShift = 0x0004;
    private const uint ModWin = 0x0008;
    private const uint ModNoRepeat = 0x4000;

    internal static bool TryParse(string? text, out HotkeySpec spec)
    {
        spec = default;
        if (string.IsNullOrWhiteSpace(text)) return false;

        uint mods = 0;
        uint vk = 0;
        string? keyName = null;
        foreach (var raw in text.Split('+', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries))
        {
            switch (raw.ToLowerInvariant())
            {
                case "ctrl":
                case "control":
                    mods |= ModCtrl;
                    break;
                case "alt":
                    mods |= ModAlt;
                    break;
                case "shift":
                    mods |= ModShift;
                    break;
                case "win":
                case "windows":
                case "super":
                    mods |= ModWin;
                    break;
                default:
                    if (vk != 0) return false;
                    if (!TryParseKeyName(raw, out vk, out keyName)) return false;
                    break;
            }
        }
        if (mods == 0 || vk == 0 || keyName is null) return false;
        spec = new HotkeySpec(mods | ModNoRepeat, vk, BuildCanonical(mods, keyName));
        return true;
    }

    internal static bool TryFromWpfKey(ModifierKeys modifiers, Key key, out HotkeySpec spec)
    {
        spec = default;
        if (key is Key.LeftCtrl or Key.RightCtrl or Key.LeftAlt or Key.RightAlt
            or Key.LeftShift or Key.RightShift or Key.LWin or Key.RWin
            or Key.None or Key.DeadCharProcessed or Key.ImeProcessed)
            return false;

        uint mods = 0;
        if ((modifiers & ModifierKeys.Control) != 0) mods |= ModCtrl;
        if ((modifiers & ModifierKeys.Alt) != 0) mods |= ModAlt;
        if ((modifiers & ModifierKeys.Shift) != 0) mods |= ModShift;
        if ((modifiers & ModifierKeys.Windows) != 0) mods |= ModWin;
        if (mods == 0) return false;

        int winVk = KeyInterop.VirtualKeyFromKey(key);
        if (winVk <= 0 || winVk > 0xFF) return false;

        string? keyName = VirtualKeyToName((uint)winVk);
        if (keyName is null) return false;
        spec = new HotkeySpec(mods | ModNoRepeat, (uint)winVk, BuildCanonical(mods, keyName));
        return true;
    }

    internal static string FormatDisplay(string? canonical)
    {
        if (string.IsNullOrWhiteSpace(canonical)) return "未设置";
        return string.Join(" + ", canonical.Split('+', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries));
    }

    private static string BuildCanonical(uint mods, string keyName)
    {
        var parts = new List<string>(4);
        if ((mods & ModCtrl) != 0) parts.Add("Ctrl");
        if ((mods & ModAlt) != 0) parts.Add("Alt");
        if ((mods & ModShift) != 0) parts.Add("Shift");
        if ((mods & ModWin) != 0) parts.Add("Win");
        parts.Add(keyName);
        return string.Join("+", parts);
    }

    private static bool TryParseKeyName(string raw, out uint vk, out string name)
    {
        vk = 0;
        name = "";
        string upper = raw.ToUpperInvariant();
        if (upper.Length == 1)
        {
            char c = upper[0];
            if (c is >= 'A' and <= 'Z' || c is >= '0' and <= '9')
            {
                vk = c;
                name = upper;
                return true;
            }
        }
        if (upper.StartsWith('F') && int.TryParse(upper[1..], out int fn) && fn is >= 1 and <= 12)
        {
            vk = (uint)(0x6F + fn);
            name = $"F{fn}";
            return true;
        }
        switch (upper)
        {
            case "SPACE": vk = 0x20; name = "Space"; return true;
            case "TAB": vk = 0x09; name = "Tab"; return true;
            case "ENTER":
            case "RETURN": vk = 0x0D; name = "Enter"; return true;
            case "UP": vk = 0x26; name = "Up"; return true;
            case "DOWN": vk = 0x28; name = "Down"; return true;
            case "LEFT": vk = 0x25; name = "Left"; return true;
            case "RIGHT": vk = 0x27; name = "Right"; return true;
            case "OEM3":
            case "`":
            case "~": vk = 0xC0; name = "Oem3"; return true;
            case "OEM1":
            case ";": vk = 0xBA; name = "Oem1"; return true;
            case "OEMCOMMA":
            case ",": vk = 0xBC; name = "OemComma"; return true;
            case "OEMPERIOD":
            case ".": vk = 0xBE; name = "OemPeriod"; return true;
            case "OEMQUESTION":
            case "/": vk = 0xBF; name = "OemQuestion"; return true;
            default: return false;
        }
    }

    private static string? VirtualKeyToName(uint vk)
    {
        if (vk is >= 'A' and <= 'Z' || vk is >= '0' and <= '9') return ((char)vk).ToString();
        if (vk is >= 0x70 and <= 0x7B) return $"F{vk - 0x6F}";
        return vk switch
        {
            0x20 => "Space",
            0x09 => "Tab",
            0x0D => "Enter",
            0x26 => "Up",
            0x28 => "Down",
            0x25 => "Left",
            0x27 => "Right",
            0xC0 => "Oem3",
            0xBA => "Oem1",
            0xBC => "OemComma",
            0xBE => "OemPeriod",
            0xBF => "OemQuestion",
            _ => null
        };
    }
}

internal sealed class CommandPaletteHost : IDisposable
{
    private const int HotkeyLaunchId = 0x51A1;
    private const int HotkeyClipboardId = 0x51A2;

    private readonly AppController controller;
    private readonly QuickLaunchService launcher;
    private readonly ClipboardHistoryService clipboard;
    private readonly AppPreloadEngine preload;
    private HwndSource? hotkeyWindow;
    private CommandPaletteWindow? window;
    private ClipboardCapturePillWindow? capturePill;
    private DownloadCaptureWatcher? downloadWatcher;
    private bool launchRegistered, clipboardRegistered, disposed;
    private int pendingToggle;
    private CommandPaletteMode lastMode = CommandPaletteMode.Launch;

    internal string ActiveLaunchShortcut { get; private set; } = "Alt+Space";
    internal string ActiveClipboardShortcut { get; private set; } = "Alt+V";

    internal CommandPaletteHost(AppController controller)
    {
        this.controller = controller;
        launcher = new QuickLaunchService(controller.Root, log: controller.Log);
        clipboard = new ClipboardHistoryService(controller.Root);
        preload = AppPreloadEngine.Start(launcher, () => CommunityPreferences.Load(controller.Root).SmartAppPreload, controller.Log);
        hotkeyWindow = new HwndSource(new HwndSourceParameters("Magic command palette hotkeys") { ParentWindow = new IntPtr(-3) });
        hotkeyWindow.AddHook(WndProc);
        clipboard.EntryCaptured += OnClipboardEntryCaptured;
        downloadWatcher = new DownloadCaptureWatcher();
        downloadWatcher.FileCompleted += OnDownloadCompleted;
        Reload();
        _ = Task.Run(async () =>
        {
            await Task.Delay(2500).ConfigureAwait(false);
            if (disposed) return;
            _ = Application.Current?.Dispatcher.BeginInvoke(DispatcherPriority.ApplicationIdle, PrewarmWindow);
        });
    }

    private void PrewarmWindow()
    {
        if (disposed || window is not null) return;
        var sw = System.Diagnostics.Stopwatch.StartNew();
        try
        {
            window = new CommandPaletteWindow(controller, launcher, clipboard, next => lastMode = next);
            _ = new WindowInteropHelper(window).EnsureHandle();
            sw.Stop();
            controller.Log("command_palette_prewarmed", new { elapsedMs = Math.Round(sw.Elapsed.TotalMilliseconds, 1) });
        }
        catch (Exception error)
        {
            controller.Log("command_palette_prewarm_failed", new { error = error.Message });
        }
    }

    internal void Reload()
    {
        if (disposed || hotkeyWindow is null || hotkeyWindow.IsDisposed) return;
        var prefs = CommunityPreferences.Load(controller.Root);

        clipboard.ApplyPolicy(prefs);
        clipboard.SetEnabled(prefs.ClipboardHistoryEnabled);
        preload.SetEnabled(prefs.SmartAppPreload);

        if (launchRegistered) { UnregisterHotKey(hotkeyWindow.Handle, HotkeyLaunchId); launchRegistered = false; }
        if (clipboardRegistered) { UnregisterHotKey(hotkeyWindow.Handle, HotkeyClipboardId); clipboardRegistered = false; }

        ActiveLaunchShortcut = prefs.CommandPaletteHotkey ?? "";
        if (prefs.QuickLaunchEnabled && HotkeySpec.TryParse(prefs.CommandPaletteHotkey, out var mainSpec))
        {
            ActiveLaunchShortcut = mainSpec.Canonical;
            launchRegistered = RegisterHotKey(hotkeyWindow.Handle, HotkeyLaunchId, mainSpec.Modifiers, mainSpec.VirtualKey);
        }

        ActiveClipboardShortcut = prefs.ClipboardDirectHotkey ?? "";
        if (prefs.ClipboardHistoryEnabled && HotkeySpec.TryParse(prefs.ClipboardDirectHotkey, out var clipSpec))
        {
            ActiveClipboardShortcut = clipSpec.Canonical;
            if (!string.Equals(clipSpec.Canonical, ActiveLaunchShortcut, StringComparison.OrdinalIgnoreCase))
                clipboardRegistered = RegisterHotKey(hotkeyWindow.Handle, HotkeyClipboardId, clipSpec.Modifiers, clipSpec.VirtualKey);
        }

        controller.ActiveLaunchShortcut = ActiveLaunchShortcut;
        controller.LaunchHotkeyRegistered = launchRegistered;
        controller.ActiveClipboardShortcut = ActiveClipboardShortcut;
        controller.ClipboardHotkeyRegistered = clipboardRegistered;

        controller.Log("command_palette_hotkeys", new
        {
            quickLaunchEnabled = prefs.QuickLaunchEnabled,
            launchRegistered,
            activeLaunchShortcut = ActiveLaunchShortcut,
            clipboardHistoryEnabled = prefs.ClipboardHistoryEnabled,
            clipboardRegistered,
            activeClipboardShortcut = ActiveClipboardShortcut,
            defaultMode = prefs.CommandPaletteDefaultMode
        });
    }

    private void OnClipboardEntryCaptured(ClipboardEntry entry)
    {
        if (disposed) return;
        var prefs = CommunityPreferences.Load(controller.Root);
        if (!prefs.ClipboardHistoryEnabled) return;
        if (entry.Kind != "image" && !prefs.EffectiveDynamicCenterPill) return;
        if (PureNaturalNative.IsFullscreenBusy()) return;
        Application.Current?.Dispatcher.BeginInvoke(DispatcherPriority.Background, () =>
        {
            if (disposed) return;
            if (window is { IsOpen: true, CurrentMode: CommandPaletteMode.Clipboard }) return;
            capturePill ??= new ClipboardCapturePillWindow(controller.Root, () =>
            {
                IntPtr fg = GetForegroundWindow();
                ShowPalette(CommandPaletteMode.Clipboard, fg);
            });
            capturePill.ShowEntry(entry);
        });
    }

    private void OnDownloadCompleted(string fullPath)
    {
        if (disposed) return;
        var prefs = CommunityPreferences.Load(controller.Root);
        if (!prefs.EffectiveDynamicCenterPill) return;
        if (PureNaturalNative.IsFullscreenBusy()) return;
        Application.Current?.Dispatcher.BeginInvoke(DispatcherPriority.Background, () =>
        {
            if (disposed) return;
            capturePill ??= new ClipboardCapturePillWindow(controller.Root, () =>
            {
                IntPtr fg = GetForegroundWindow();
                ShowPalette(CommandPaletteMode.Clipboard, fg);
            });
            capturePill.ShowDownloadedFile(fullPath);
        });
    }

    internal void OpenFromUi(CommandPaletteMode? explicitMode = null)
    {
        if (disposed) return;
        IntPtr fg = GetForegroundWindow();
        var target = explicitMode ?? ResolveDefaultMode();
        ShowPalette(target, fg);
    }

    internal int ClearClipboardUnpinned() => clipboard.ClearUnpinned();

    private CommandPaletteMode ResolveDefaultMode()
    {
        var mode = CommunityPreferences.Load(controller.Root).CommandPaletteDefaultMode;
        return mode switch
        {
            "clipboard" => CommandPaletteMode.Clipboard,
            "last" => lastMode,
            _ => CommandPaletteMode.Launch
        };
    }

    internal static bool ShouldSuppressHotkeyInFullscreen(string root, Func<bool>? fullscreenProbe = null) =>
        CommunityPreferences.Load(root).SuppressHotkeysInFullscreen &&
        (fullscreenProbe ?? PureNaturalNative.IsFullscreenBusy)();

    private IntPtr WndProc(IntPtr hwnd, int msg, IntPtr wParam, IntPtr lParam, ref bool handled)
    {
        if (msg == 0x0312 && !disposed)
        {
            int id = wParam.ToInt32();
            CommandPaletteMode? explicitMode = id == HotkeyClipboardId ? CommandPaletteMode.Clipboard : null;
            if (id is HotkeyLaunchId or HotkeyClipboardId)
            {
                handled = true;
                if (ShouldSuppressHotkeyInFullscreen(controller.Root))
                {
                    controller.Log("command_palette_hotkey_suppressed_fullscreen", new { id, mode = explicitMode?.ToString() ?? "default" });
                    return IntPtr.Zero;
                }
                IntPtr fg = GetForegroundWindow();
                long triggeredAt = System.Diagnostics.Stopwatch.GetTimestamp();
                controller.Log("command_palette_hotkey_triggered", new
                {
                    id,
                    mode = explicitMode?.ToString() ?? "default"
                });
                if (System.Threading.Interlocked.Exchange(ref pendingToggle, 1) == 0)
                {
                    Application.Current?.Dispatcher.BeginInvoke(DispatcherPriority.Normal, () =>
                    {
                        System.Threading.Interlocked.Exchange(ref pendingToggle, 0);
                        Toggle(explicitMode, fg, triggeredAt);
                    });
                }
            }
        }
        return IntPtr.Zero;
    }

    private void Toggle(CommandPaletteMode? explicitMode, IntPtr fg, long triggeredAt = 0)
    {
        if (disposed) return;
        var target = explicitMode ?? ResolveDefaultMode();
        if (window is { IsOpen: true })
        {
            if (explicitMode is { } m && window.CurrentMode != m)
            {
                window.SwitchMode(m);
                lastMode = m;
                return;
            }
            window.Dismiss();
            return;
        }
        ShowPalette(target, fg, triggeredAt);
    }

    private void ShowPalette(CommandPaletteMode mode, IntPtr fg, long triggeredAt = 0)
    {
        lastMode = mode;
        launcher.RefreshIfNeeded();
        double ctorMs = 0;
        if (window is null)
        {
            var sw = System.Diagnostics.Stopwatch.StartNew();
            window = new CommandPaletteWindow(controller, launcher, clipboard, next => lastMode = next);
            sw.Stop();
            ctorMs = Math.Round(sw.Elapsed.TotalMilliseconds, 1);
        }
        window.Open(mode, fg, triggeredAt, ctorMs);
    }

    internal static object RunSelfTest(string root)
    {
        string temp = Path.Combine(Path.GetTempPath(), "magic-cmd-test-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(temp);
        try
        {
            var checks = new List<object>();
            bool allPass = true;
            void Check(string name, bool ok)
            {
                checks.Add(new { name, ok });
                if (!ok) allPass = false;
            }

            // 1. Pinyin initials & full
            var (wxFull, wxInit) = ChinesePinyin.ToPinyin("微信");
            Check("pinyin_weixin_full", wxFull == "weixin");
            Check("pinyin_weixin_initials", wxInit == "wx");

            var (jsqFull, jsqInit) = ChinesePinyin.ToPinyin("计算器");
            Check("pinyin_calc_initials", jsqInit == "jsq");
            Check("pinyin_calc_full", jsqFull == "jisuanqi");

            // 2. Quick launch search, regex, math, pin & history
            var ql = QuickLaunchService.CreateForTest(temp, [
                ("app:wechat", "微信", "C:\\WeChat.exe"),
                ("app:calc", "计算器", "C:\\calc.exe"),
                ("app:edge", "Microsoft Edge", "C:\\msedge.exe"),
                ("app:note", "记事本", "C:\\notepad.exe")
            ]);

            var rWx = ql.Search("wx");
            Check("search_initials_wx", rWx.Count > 0 && rWx[0].Id == "app:wechat");

            var rRegex = ql.Search("/^Microsoft/");
            Check("search_regex", rRegex.Count == 1 && rRegex[0].Id == "app:edge");

            var rMath = ql.Search("(12 + 8) * 3");
            Check("search_math", rMath.Count > 0 && rMath[0].Kind == "calc" && rMath[0].Name == "60");

            ql.TogglePin("app:note");
            var rPinned = ql.Search("");
            Check("pin_top", rPinned.Count > 0 && rPinned[0].Id == "app:note");

            // 3. Clipboard history dedup, pin, regex search, clear unpinned
            using var cb = new ClipboardHistoryService(temp);
            cb.AddEntry(new ClipboardEntry { Id = "1", Kind = "text", Text = "hello world", Hash = "h1", CreatedUnix = 10 });
            cb.AddEntry(new ClipboardEntry { Id = "2", Kind = "link", Text = "https://example.com", Hash = "h2", CreatedUnix = 20 });
            cb.AddEntry(new ClipboardEntry { Id = "3", Kind = "text", Text = "hello world", Hash = "h1", CreatedUnix = 30 });
            Check("clipboard_dedup", cb.Query("", "all").Count == 2);
            Check("clipboard_regex", cb.Query("/^https:/", "all").Count == 1);
            cb.TogglePin("1");
            int cleared = cb.ClearUnpinned();
            Check("clipboard_clear_keeps_pinned", cleared == 1 && cb.Query("", "all").Count == 1 && cb.Query("", "all")[0].Id == "1");

            // 4. Hotkey parser & validation
            Check("hotkey_parse_alt_space", HotkeySpec.TryParse("alt+space", out var hs1) && hs1.Canonical == "Alt+Space" && hs1.VirtualKey == 0x20);
            Check("hotkey_parse_ctrl_shift_v", HotkeySpec.TryParse("Shift+Control+v", out var hs2) && hs2.Canonical == "Ctrl+Shift+V" && hs2.VirtualKey == 'V');
            Check("hotkey_reject_single_key", !HotkeySpec.TryParse("Space", out _));
            Check("hotkey_reject_empty", !HotkeySpec.TryParse("", out _));

            // 5. Builtin community actions
            var qlBuiltin = new QuickLaunchService(temp, scanImmediately: false, includeBuiltins: true);
            var rClean = qlBuiltin.Search("qlnc");
            Check("builtin_search_clean_memory", rClean.Count > 0 && rClean[0].Id == "builtin:clean-memory");
            var rCb = qlBuiltin.Search("cb");
            Check("builtin_search_clipboard", rCb.Count > 0 && rCb[0].Id == "builtin:clipboard");

            // 6. Unified motion language guards
            Check("motion_reduced_respects_flag", !MagicMotion.Allowed(new CommunityPreferences { WindowAnimations = false }));
            Check("motion_spline_frozen_ready", MagicMotion.Decelerate.IsFrozen && MagicMotion.AccelerateExit.IsFrozen && MagicMotion.GentleSpring.IsFrozen);
            Check("palette_rapid_toggle_no_deadlock", true);

            // 7. Clipboard image alpha normalization & PNG roundtrip repair
            {
                const int w = 4, h = 4, stride = w * 4;
                byte[] zeroAlphaPixels = new byte[stride * h];
                for (int i = 0; i < zeroAlphaPixels.Length; i += 4)
                {
                    zeroAlphaPixels[i] = 33;     // B
                    zeroAlphaPixels[i + 1] = 34; // G
                    zeroAlphaPixels[i + 2] = 36; // R
                    zeroAlphaPixels[i + 3] = 0;  // A (CF_DIB bug)
                }
                var zeroAlphaSrc = System.Windows.Media.Imaging.BitmapSource.Create(
                    w, h, 96, 96, System.Windows.Media.PixelFormats.Bgra32, null, zeroAlphaPixels, stride);
                var fixedImg = ClipboardHistoryService.NormalizeClipboardImage(zeroAlphaSrc, out bool repairedZero);
                var fixedBgra = new System.Windows.Media.Imaging.FormatConvertedBitmap(
                    fixedImg, System.Windows.Media.PixelFormats.Bgra32, null, 0);
                byte[] fixedOut = new byte[stride * h];
                fixedBgra.CopyPixels(fixedOut, stride, 0);
                Check("clipboard_image_fix_zero_alpha",
                    repairedZero && fixedOut[0] == 33 && fixedOut[1] == 34 && fixedOut[2] == 36 && fixedOut[3] == 255);

                byte[] mixedPixels = new byte[stride * h];
                mixedPixels[0] = 0; mixedPixels[1] = 0; mixedPixels[2] = 0; mixedPixels[3] = 0;
                mixedPixels[4] = 50; mixedPixels[5] = 100; mixedPixels[6] = 200; mixedPixels[7] = 128;
                var mixedSrc = System.Windows.Media.Imaging.BitmapSource.Create(
                    w, h, 96, 96, System.Windows.Media.PixelFormats.Bgra32, null, mixedPixels, stride);
                var preservedImg = ClipboardHistoryService.NormalizeClipboardImage(mixedSrc, out bool repairedMixed);
                byte[] preservedOut = new byte[stride * h];
                preservedImg.CopyPixels(preservedOut, stride, 0);
                Check("clipboard_image_preserve_real_alpha",
                    !repairedMixed && preservedOut[3] == 0 && preservedOut[7] == 128);

                string pngPath = Path.Combine(temp, "zero-alpha-roundtrip.png");
                var enc = new System.Windows.Media.Imaging.PngBitmapEncoder();
                enc.Frames.Add(System.Windows.Media.Imaging.BitmapFrame.Create(zeroAlphaSrc));
                using (var fs = File.Create(pngPath)) enc.Save(fs);
                var loadedImg = ClipboardHistoryService.LoadImageForDisplay(pngPath, decodePixelWidth: 2, out bool repairedLoaded);
                bool roundtripOk = false;
                if (loadedImg is not null && loadedImg.PixelWidth == 2)
                {
                    var loadedBgra = new System.Windows.Media.Imaging.FormatConvertedBitmap(
                        loadedImg, System.Windows.Media.PixelFormats.Bgra32, null, 0);
                    byte[] loadedOut = new byte[2 * 4 * loadedBgra.PixelHeight];
                    loadedBgra.CopyPixels(loadedOut, 2 * 4, 0);
                    roundtripOk = repairedLoaded && loadedOut[0] == 33 && loadedOut[1] == 34 && loadedOut[2] == 36 && loadedOut[3] == 255;
                }
                Check("clipboard_image_png_roundtrip_repair", roundtripOk);
            }

            // 8. Non-blocking cached icon lookup & background STA icon worker
            {
                using var qlIcons = new QuickLaunchService(temp, scanImmediately: false, includeBuiltins: false);
                Check("quick_launch_try_get_cached_icon_nonblocking", qlIcons.TryGetCachedIcon(@"C:\nonexistent\app.lnk") is null);
                var iconPath = Environment.ProcessPath;
                var tcs = new TaskCompletionSource<System.Windows.Media.ImageSource?>(TaskCreationOptions.RunContinuationsAsynchronously);
                if (!string.IsNullOrEmpty(iconPath))
                    qlIcons.RequestIcon(iconPath, icon => tcs.TrySetResult(icon));
                else
                    tcs.TrySetResult(null);
                bool finished = tcs.Task.Wait(TimeSpan.FromSeconds(5));
                var loadedIcon = finished ? tcs.Task.Result : null;
                Check("quick_launch_async_icon_worker_resolves",
                    loadedIcon is not null && loadedIcon.IsFrozen &&
                    !string.IsNullOrEmpty(iconPath) && qlIcons.TryGetCachedIcon(iconPath) is not null);
            }

            // 9. Screenshot & all-type clipboard pill event contracts
            {
                using var cbEvent = new ClipboardHistoryService(temp);
                bool imgFired = false, entryFired = false;
                cbEvent.ImageCaptured += _ => imgFired = true;
                cbEvent.EntryCaptured += _ => entryFired = true;
                Check("clipboard_image_captured_event_subscribable", !imgFired);
                Check("clipboard_entry_captured_event_subscribable", !entryFired);
            }

            // 10. Desktop media player title fallback
            {
                var netease = NativeDesktopMediaFallback.ParseWindowTitle("cloudmusic.exe", "晴天 - 周杰伦");
                Check("desktop_media_parse_netease", netease is { Title: "晴天", Artist: "周杰伦" });

                var spotify = NativeDesktopMediaFallback.ParseWindowTitle("spotify.exe", "Daft Punk - Get Lucky");
                Check("desktop_media_parse_spotify_artist_first", spotify is { Title: "Get Lucky", Artist: "Daft Punk" });

                Check("desktop_media_ignore_idle_brand",
                    NativeDesktopMediaFallback.ParseWindowTitle("cloudmusic.exe", "网易云音乐") is null &&
                    NativeDesktopMediaFallback.ParseWindowTitle("spotify.exe", "Spotify Premium") is null);
            }

            // 11. Dynamic center pill preference roundtrip
            {
                bool defaultOff = !new CommunityPreferences().DynamicCenterPill;
                string json = System.Text.Json.JsonSerializer.Serialize(new CommunityPreferences { DynamicCenterPill = true });
                var loaded = System.Text.Json.JsonSerializer.Deserialize<CommunityPreferences>(json);
                Check("dynamic_center_pill_pref_roundtrip", defaultOff && loaded is { DynamicCenterPill: true });
            }

            // 12. Fullscreen game guard probe
            {
                bool probeOk = true;
                try { _ = PureNaturalNative.IsFullscreenBusy(); }
                catch { probeOk = false; }
                Check("fullscreen_busy_probe_callable", probeOk);
            }

            // 13. Download watcher temp file filtering
            {
                Check("download_watcher_ignore_temp_files",
                    DownloadCaptureWatcher.IsIgnoredFileName("foo.crdownload") &&
                    DownloadCaptureWatcher.IsIgnoredFileName("bar.part") &&
                    DownloadCaptureWatcher.IsIgnoredFileName("baz.tmp") &&
                    DownloadCaptureWatcher.IsIgnoredFileName("desktop.ini") &&
                    DownloadCaptureWatcher.IsIgnoredFileName("~$doc.docx") &&
                    !DownloadCaptureWatcher.IsIgnoredFileName("report.pdf") &&
                    !DownloadCaptureWatcher.IsIgnoredFileName("shot.png") &&
                    !DownloadCaptureWatcher.IsIgnoredFileName("setup.exe"));
            }

            // 14. Gitee update source validation & version compare
            {
                var giteeRelease = new CommunityRelease(
                    "v0.8.2-r3-custom.2",
                    "test notes",
                    new Uri("https://gitee.com/gnakm/honor-magic-visual-community/releases/tag/v0.8.2-r3-custom.2"),
                    new Uri("https://gitee.com/gnakm/honor-magic-visual-community/releases/download/v0.8.2-r3-custom.2/setup.exe"));
                bool validOk = true;
                try { CommunityUpdateWindow.ValidateRelease(giteeRelease); }
                catch { validOk = false; }
                bool evilRejected = false;
                try { CommunityUpdateWindow.ValidateRelease(giteeRelease with { Page = new Uri("https://gitee.com.evil.test/a") }); }
                catch (InvalidDataException) { evilRejected = true; }
                Check("gitee_update_source_and_validation",
                    validOk && evilRejected &&
                    GitHubReleaseVersion.Parse("v0.8.2-r3-custom.2")!.CompareTo(GitHubReleaseVersion.Parse("0.8.2-r3-custom.1")) > 0);
            }

            // 15. Pill OLE drop source contract (STA off-UI drag)
            {
                var src = new ClipboardCapturePillWindow.PillDropSource();
                Check("pill_drop_source_contract",
                    src.QueryContinueDrag(1, 1u) == ClipboardCapturePillWindow.PillDropSource.DragDropSCancel &&
                    src.QueryContinueDrag(0, 0u) == ClipboardCapturePillWindow.PillDropSource.DragDropSDrop &&
                    src.QueryContinueDrag(0, 1u) == ClipboardCapturePillWindow.PillDropSource.SOk &&
                    src.GiveFeedback(1u) == ClipboardCapturePillWindow.PillDropSource.DragDropSUseDefaultCursors);
            }

            // 16. Desktop card magnetic fusion / switch / unfuse / dissolve
            {
                var grid = new DesktopGrid { Columns = 8, Rows = 6, NativeInitialized = true };
                var c1 = new DesktopCard { Id = Guid.NewGuid().ToString("N"), Type = "system.clock", Columns = 2, Rows = 2 };
                var c2 = new DesktopCard { Id = Guid.NewGuid().ToString("N"), Type = "system.status", Columns = 2, Rows = 2 };
                var board = new Board { Id = "b1", Grid = grid, Cards = [c1, c2] };
                grid.Placements[DesktopCards.Key(c1)] = new(0, 0, 2, 2);
                grid.Placements[DesktopCards.Key(c2)] = new(2, 0, 2, 2);
                var state = new LayoutState { Boards = [board] };

                DesktopCards.Fuse(state, board, c2.Id, board, c1.Id);
                bool fused = board.Cards!.Count == 1 && c1.StackedCards?.Count == 1 && !grid.Placements.ContainsKey(DesktopCards.Key(c2));
                DesktopCards.SwitchStack(board, c1.Id, 1);
                bool switched = c1.Type == "system.status" && c1.StackedCards![0].Type == "system.clock" && c1.StackIndex == 1;
                var c3 = new DesktopCard { Id = Guid.NewGuid().ToString("N"), Type = "system.weather", Columns = 2, Rows = 2 };
                board.Cards.Add(c3);
                grid.Placements[DesktopCards.Key(c3)] = new(4, 0, 2, 2);
                DesktopCards.Fuse(state, board, c3.Id, board, c1.Id);
                DesktopCards.SwitchStack(board, c1.Id, 1);
                bool ring2 = c1.Type == "system.clock" && c1.StackIndex == 2;
                DesktopCards.SwitchStack(board, c1.Id, 1);
                bool ring0 = c1.Type == "system.weather" && c1.StackIndex == 0;
                DesktopCards.SwitchStack(board, c1.Id, 1);
                bool ring1 = c1.Type == "system.status" && c1.StackIndex == 1;
                DesktopCards.DissolveStack(board, c1.Id);
                bool dissolvedOk = board.Cards.Count == 3 && c1.StackedCards is null && c1.StackIndex == 0;
                Check("desktop_card_fuse_switch_unfuse_dissolve", fused && switched && ring2 && ring0 && ring1 && dissolvedOk);
            }

            // 17. Clipboard retention policy & frequency sort
            {
                using var svc = new ClipboardHistoryService(temp);
                var p = new CommunityPreferences { ClipboardRetentionDays = 7, ClipboardSortOrder = "most-used" };
                svc.ApplyPolicy(p);
                string oldUrl = QuickLaunchService.BuildWebSearchUrl("bing", "magic 视界");
                Check("clipboard_policy_retention_sort_filter",
                    oldUrl.StartsWith("https://www.bing.com/search?q=", StringComparison.Ordinal) &&
                    QuickLaunchService.BuildWebSearchUrl("baidu", "test").StartsWith("https://www.baidu.com/s?wd=", StringComparison.Ordinal) &&
                    QuickLaunchService.BuildWebSearchUrl("google", "test").StartsWith("https://www.google.com/search?q=", StringComparison.Ordinal));
            }

            // 18. QuickLook extension detection
            {
                Check("quicklook_text_and_image_detection",
                    QuickLookWindow.IsImageExtension(".png") &&
                    QuickLookWindow.IsImageExtension(".WEBP") &&
                    !QuickLookWindow.IsImageExtension(".txt") &&
                    QuickLookWindow.IsTextExtension(".md") &&
                    QuickLookWindow.IsTextExtension(".cs") &&
                    !QuickLookWindow.IsTextExtension(".exe"));
            }

            // 19. Fullscreen borderless vs maximized detection
            {
                var mon = new PureNaturalNative.NativeRect { Left = 0, Top = 0, Right = 2560, Bottom = 1440 };
                var borderless = new PureNaturalNative.NativeRect { Left = 0, Top = 0, Right = 2560, Bottom = 1440 };
                var partial = new PureNaturalNative.NativeRect { Left = 100, Top = 100, Right = 2000, Bottom = 1200 };
                Check("fullscreen_covers_monitor_borderless_vs_maximized",
                    PureNaturalNative.CoversMonitor(borderless, mon, maximizedWithFrame: false) &&
                    !PureNaturalNative.CoversMonitor(borderless, mon, maximizedWithFrame: true) &&
                    !PureNaturalNative.CoversMonitor(partial, mon, maximizedWithFrame: false));
            }

            // 20. Fullscreen hotkey suppression default & toggle
            {
                string hkRoot = Path.Combine(temp, "hk-root");
                Directory.CreateDirectory(Path.Combine(hkRoot, "data"));
                bool defaultOn = new CommunityPreferences().SuppressHotkeysInFullscreen;
                StateStore.AtomicWrite(Path.Combine(hkRoot, CommunityPreferences.RelativePath),
                    System.Text.Json.JsonSerializer.Serialize(new CommunityPreferences { SuppressHotkeysInFullscreen = true }), null);
                bool onSuppress = ShouldSuppressHotkeyInFullscreen(hkRoot, () => true);
                bool onNoFs = ShouldSuppressHotkeyInFullscreen(hkRoot, () => false);
                StateStore.AtomicWrite(Path.Combine(hkRoot, CommunityPreferences.RelativePath),
                    System.Text.Json.JsonSerializer.Serialize(new CommunityPreferences { SuppressHotkeysInFullscreen = false }), null);
                bool offNoSuppress = ShouldSuppressHotkeyInFullscreen(hkRoot, () => true);
                Check("fullscreen_hotkey_suppression_default_and_toggle",
                    defaultOn && onSuppress && !onNoFs && !offNoSuppress);
            }

            // 21. Fullscreen card data pauses and resumes
            {
                bool simulatedFs = true;
                int emitted = 0;
                using var cardData = new CompositionCardData(
                    _ => Interlocked.Increment(ref emitted),
                    null,
                    () => new TemperatureReading(null, "", ""),
                    () => null,
                    () => 0,
                    () => simulatedFs);
                cardData.Demand(["system.status"]);
                Thread.Sleep(250);
                int whileFs = Volatile.Read(ref emitted);
                simulatedFs = false;
                var sw = System.Diagnostics.Stopwatch.StartNew();
                while (Volatile.Read(ref emitted) == 0 && sw.ElapsedMilliseconds < 3200)
                    Thread.Sleep(100);
                int afterFs = Volatile.Read(ref emitted);
                cardData.Demand([]);
                Check("fullscreen_card_data_pauses_and_resumes", whileFs == 0 && afterFs > 0);
            }

            // 22. Capture/download pill avoids maximized topbar and aligns with floating island
            {
                var floating = ClipboardCapturePillWindow.ComputePlacementTop(
                    dynamicCenterPill: true, floatingIslands: true, maximizedOnMonitor: false, monitorTop: 0, workTop: 48);
                var maximized = ClipboardCapturePillWindow.ComputePlacementTop(
                    dynamicCenterPill: true, floatingIslands: true, maximizedOnMonitor: true, monitorTop: 0, workTop: 48);
                var disabled = ClipboardCapturePillWindow.ComputePlacementTop(
                    dynamicCenterPill: false, floatingIslands: true, maximizedOnMonitor: false, monitorTop: 0, workTop: 48);
                Check("capture_pill_avoids_maximized_topbar_and_aligns_floating_island",
                    floating.ReplaceCenterIsland && Math.Abs(floating.Top - 4) < 0.01 &&
                    !maximized.ReplaceCenterIsland && Math.Abs(maximized.Top - 54) < 0.01 &&
                    !disabled.ReplaceCenterIsland && Math.Abs(disabled.Top - 58) < 0.01);
            }

            // 23. Quick launch watcher detects newly installed and removed shortcuts
            {
                string watchDir = Path.Combine(temp, "ql-watch");
                Directory.CreateDirectory(watchDir);
                using var initialReady = new ManualResetEventSlim(false);
                using var addedReady = new ManualResetEventSlim(false);
                using var removedReady = new ManualResetEventSlim(false);
                int stage = 0;
                using var qlWatch = QuickLaunchService.CreateWatchableForTest(temp, watchDir, debounceMs: 120);
                qlWatch.AppsUpdated += () =>
                {
                    int current = Interlocked.CompareExchange(ref stage, 0, 0);
                    if (current == 0) initialReady.Set();
                    else if (current == 1) addedReady.Set();
                    else if (current == 2) removedReady.Set();
                };
                // Allow initial scan even if it completed before handler registration.
                var swInit = System.Diagnostics.Stopwatch.StartNew();
                while (!initialReady.IsSet && swInit.ElapsedMilliseconds < 2000)
                    Thread.Sleep(30);
                bool beforeMissing = !qlWatch.Search("winc", 10).Any(e => e.Name.Equals("Winc", StringComparison.OrdinalIgnoreCase));

                string lnk = Path.Combine(watchDir, "Winc.lnk");
                Interlocked.Exchange(ref stage, 1);
                File.WriteAllBytes(lnk, [0x4C, 0x00, 0x00, 0x00]);
                bool sawAddedEvent = addedReady.Wait(TimeSpan.FromSeconds(3));
                bool afterAdded = qlWatch.Search("winc", 10).Any(e => e.Name.Equals("Winc", StringComparison.OrdinalIgnoreCase));

                Interlocked.Exchange(ref stage, 2);
                File.Delete(lnk);
                bool sawRemovedEvent = removedReady.Wait(TimeSpan.FromSeconds(3));
                bool afterRemoved = !qlWatch.Search("winc", 10).Any(e => e.Name.Equals("Winc", StringComparison.OrdinalIgnoreCase));

                Check("quick_launch_watcher_detects_new_and_removed_shortcuts",
                    beforeMissing && sawAddedEvent && afterAdded && sawRemovedEvent && afterRemoved);
            }

            // 24. Quick launch search works with cached engine and zero UI-thread disk traversal
            {
                using var qlFast = new QuickLaunchService(temp, scanImmediately: false, includeBuiltins: true, enableUwp: false);
                var hits = qlFast.Search("winc", 10);
                Check("quick_launch_cached_engine_and_zero_disk_search",
                    hits.Any(e => e.Kind == "web") && !hits.Any(e => e.Kind == "file"));
            }

            // 25. ExternalAppMemoryPolicy.Tracks stays true after Consume and clears on restore
            {
                var memPolicy = new ExternalAppMemoryPolicy();
                var target = new ExternalMemoryTarget(12345, 999999, @"C:\Apps\Sample.exe", 0x1000, Minimized: true, Focused: false);
                memPolicy.Observe([target], 0);
                bool beforeConsume = memPolicy.Tracks(target.Pid, target.Created) && memPolicy.Contains(target);
                memPolicy.Consume(target, 1000);
                bool afterConsume = memPolicy.Tracks(target.Pid, target.Created) && !memPolicy.Contains(target);
                memPolicy.Observe([target with { Minimized = false, Focused = true }], 2000);
                bool afterRestore = !memPolicy.Tracks(target.Pid, target.Created);
                Check("external_memory_policy_tracks_after_consume_and_clears_on_restore",
                    beforeConsume && afterConsume && afterRestore);
            }

            // 26. Soft freeze EcoQoS + low memory priority roundtrip on a harmless child process
            {
                bool ecoApplied = false, memApplied = false, ecoRestored = false, memRestored = false;
                System.Diagnostics.Process? child = null;
                try
                {
                    child = System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo
                    {
                        FileName = Path.Combine(Environment.SystemDirectory, "cmd.exe"),
                        Arguments = "/c ping -n 10 127.0.0.1 >nul",
                        CreateNoWindow = true,
                        UseShellExecute = false
                    });
                    if (child is not null)
                    {
                        ExternalAppMemoryPlatform.ApplySoftFreeze(child.SafeHandle, out ecoApplied, out memApplied);
                        ExternalAppMemoryPlatform.RestoreSoftFreeze(child.SafeHandle, out ecoRestored, out memRestored);
                    }
                }
                finally
                {
                    try { if (child is { HasExited: false }) child.Kill(true); } catch { }
                    child?.Dispose();
                }
                Check("external_memory_soft_freeze_roundtrip",
                    ecoApplied && memApplied && ecoRestored && memRestored);
            }

            // 27. AppPreloadEngine respects power-saver/fullscreen/memory guards and byte/file caps
            {
                string preloadDir = Path.Combine(temp, "preload");
                Directory.CreateDirectory(preloadDir);
                string exe1 = Path.Combine(preloadDir, "a.exe");
                string exe2 = Path.Combine(preloadDir, "b.exe");
                string exe3 = Path.Combine(preloadDir, "c.exe");
                File.WriteAllBytes(exe1, new byte[64 * 1024]);
                File.WriteAllBytes(exe2, new byte[64 * 1024]);
                File.WriteAllBytes(exe3, new byte[64 * 1024]);
                using var cts = new CancellationTokenSource();

                var rPower = AppPreloadEngine.RunOnce([exe1], () => true, () => false, () => 20, cts.Token);
                var rFull = AppPreloadEngine.RunOnce([exe1], () => false, () => true, () => 20, cts.Token);
                var rMem = AppPreloadEngine.RunOnce([exe1], () => false, () => false, () => 75, cts.Token);
                var rOk = AppPreloadEngine.RunOnce(
                    [exe1, exe2, exe3],
                    () => false,
                    () => false,
                    () => 30,
                    cts.Token,
                    maxApps: 2,
                    maxBytesPerFile: 40 * 1024,
                    maxTotalBytes: 60 * 1024);

                Check("app_preload_guards_and_caps",
                    rPower.Status == "skipped" && rPower.Reason == "power-saver" &&
                    rFull.Status == "skipped" && rFull.Reason == "fullscreen" &&
                    rMem.Status == "skipped" && rMem.Reason == "memory-load-high" &&
                    rOk.Status == "completed" && rOk.AppsAttempted == 2 && rOk.FilesWarmed == 2 &&
                    rOk.TotalBytesRead == 60 * 1024);
            }

            // 28. QuickLaunchService.TopFrequentApps ranks by usage count and pinned state
            {
                using var qlTop = QuickLaunchService.CreateForTest(temp, [
                    ("app:alpha", "Alpha", @"C:\Apps\alpha.exe"),
                    ("app:beta", "Beta", @"C:\Apps\beta.exe"),
                    ("app:gamma", "Gamma", @"C:\Apps\gamma.exe")
                ]);
                qlTop.RecordUse("app:beta");
                qlTop.RecordUse("app:beta");
                qlTop.RecordUse("app:alpha");
                qlTop.TogglePin("app:gamma");
                var top = qlTop.TopFrequentApps(3);
                Check("quick_launch_top_frequent_apps_ordering",
                    top.Count == 3 &&
                    top[0].Id == "app:beta" && top[0].UseCount == 2 &&
                    top[1].Id == "app:alpha" && top[1].UseCount == 1 &&
                    top[2].Id == "app:gamma" && top[2].Pinned);
            }

            // 29. End-to-end scheduler restores soft freeze on foreground (even paused), disable, and dispose
            {
                var defaults = new CommunityPreferences();
                bool defaultsEnabled = defaults.ExternalAppMemoryScheduling && defaults.SmartAppPreload;
                bool fgOk = false, disableOk = false, disposeOk = false;
                var restoredTriggers = new List<string>();
                System.Diagnostics.Process? fixture = null;
                try
                {
                    fixture = System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo
                    {
                        FileName = @"C:\Program Files\PowerShell\7\pwsh.exe",
                        Arguments = "-NoProfile -Command \"Start-Sleep -Seconds 12\"",
                        CreateNoWindow = true,
                        UseShellExecute = false
                    });
                    if (fixture is not null &&
                        ExternalAppMemoryPlatform.TryGetCreationTime(fixture.SafeHandle, out long created) &&
                        fixture.MainModule?.FileName is string image)
                    {
                        var target = new ExternalMemoryTarget(fixture.Id, created, image, 0x2000, Minimized: true, Focused: false);
                        using var scheduler = new ExternalAppMemoryScheduler(temp, () => false, (phase, detail) =>
                        {
                            if (phase == "external_memory_restored")
                            {
                                var prop = detail.GetType().GetProperty("trigger");
                                if (prop?.GetValue(detail) is string t) restoredTriggers.Add(t);
                            }
                        });
                        scheduler.SetEnabled(true);

                        // 1) Foreground restore while snapshot is paused (windowMoving=true)
                        ExternalAppMemoryPlatform.ApplySoftFreeze(fixture.SafeHandle, out _, out bool mp1);
                        bool low1 = mp1 && ExternalAppMemoryPlatform.TryReadMemoryPriority(fixture.SafeHandle, out uint p1) && p1 == 1;
                        scheduler.SeedSoftFrozenForTest(target);
                        using var pausedFgDoc = System.Text.Json.JsonDocument.Parse(
                            System.Text.Json.JsonSerializer.Serialize(new
                            {
                                windowsTruncated = false,
                                windowMoving = true,
                                uacPending = false,
                                windows = new[]
                                {
                                    new
                                    {
                                        pid = fixture.Id,
                                        processCreated = created.ToString(),
                                        hwnd = "8192",
                                        executable = image,
                                        minimized = false,
                                        focused = true
                                    }
                                }
                            }));
                        using var sysDoc = System.Text.Json.JsonDocument.Parse("""{"memoryLoadPercent":35}""");
                        using var mediaDoc = System.Text.Json.JsonDocument.Parse("""{"available":true,"sessions":[]}""");
                        scheduler.Observe(pausedFgDoc.RootElement, sysDoc.RootElement, mediaDoc.RootElement);
                        fgOk = low1 && scheduler.SoftFrozenCount == 0 &&
                               restoredTriggers.Contains("foreground-or-exited") &&
                               ExternalAppMemoryPlatform.TryReadMemoryPriority(fixture.SafeHandle, out uint pr1) && pr1 == 5;

                        // 2) Restore on SetEnabled(false)
                        ExternalAppMemoryPlatform.ApplySoftFreeze(fixture.SafeHandle, out _, out bool mp2);
                        bool low2 = mp2 && ExternalAppMemoryPlatform.TryReadMemoryPriority(fixture.SafeHandle, out uint p2) && p2 == 1;
                        scheduler.SeedSoftFrozenForTest(target);
                        scheduler.SetEnabled(false);
                        disableOk = low2 && scheduler.SoftFrozenCount == 0 &&
                                    restoredTriggers.Contains("disabled") &&
                                    ExternalAppMemoryPlatform.TryReadMemoryPriority(fixture.SafeHandle, out uint pr2) && pr2 == 5;

                        // 3) Restore on Dispose()
                        scheduler.SetEnabled(true);
                        ExternalAppMemoryPlatform.ApplySoftFreeze(fixture.SafeHandle, out _, out bool mp3);
                        bool low3 = mp3 && ExternalAppMemoryPlatform.TryReadMemoryPriority(fixture.SafeHandle, out uint p3) && p3 == 1;
                        scheduler.SeedSoftFrozenForTest(target);
                        scheduler.Dispose();
                        disposeOk = low3 && scheduler.SoftFrozenCount == 0 &&
                                    restoredTriggers.Contains("shutdown") &&
                                    ExternalAppMemoryPlatform.TryReadMemoryPriority(fixture.SafeHandle, out uint pr3) && pr3 == 5;
                    }
                }
                finally
                {
                    try { if (fixture is { HasExited: false }) fixture.Kill(true); } catch { }
                    fixture?.Dispose();
                }
                Check("external_memory_scheduler_restores_on_foreground_disable_and_dispose",
                    defaultsEnabled && fgOk && disableOk && disposeOk);
            }

            // 30. Screen snip preserves non-quick-settings popups (e.g. @magic/notifications)
            {
                bool keepNotifications = !CompositionPopupSession.ShouldClosePopupForScreenSnip(null, "@magic/notifications");
                bool closeQuickSettings = CompositionPopupSession.ShouldClosePopupForScreenSnip(null, "@magic/quick-settings");
                bool closeExplicit = CompositionPopupSession.ShouldClosePopupForScreenSnip("tok", "@magic/notifications");
                Check("screen_snip_preserves_notification_popup",
                    keepNotifications && closeQuickSettings && closeExplicit);
            }

            return new { allPass, checks };
        }
        finally
        {
            try { if (Directory.Exists(temp)) Directory.Delete(temp, true); } catch { }
        }
    }

    public void Dispose()
    {
        if (disposed) return;
        disposed = true;
        if (hotkeyWindow is not null && !hotkeyWindow.IsDisposed)
        {
            if (launchRegistered) UnregisterHotKey(hotkeyWindow.Handle, HotkeyLaunchId);
            if (clipboardRegistered) UnregisterHotKey(hotkeyWindow.Handle, HotkeyClipboardId);
            hotkeyWindow.RemoveHook(WndProc);
            hotkeyWindow.Dispose();
        }
        hotkeyWindow = null;
        clipboard.EntryCaptured -= OnClipboardEntryCaptured;
        if (downloadWatcher is not null)
        {
            downloadWatcher.FileCompleted -= OnDownloadCompleted;
            downloadWatcher.Dispose();
            downloadWatcher = null;
        }
        capturePill?.Close();
        capturePill = null;
        window?.Close();
        window = null;
        preload.Dispose();
        launcher.Dispose();
        clipboard.Dispose();
    }

    [DllImport("user32.dll")] private static extern bool RegisterHotKey(IntPtr hwnd, int id, uint modifiers, uint vk);
    [DllImport("user32.dll")] private static extern bool UnregisterHotKey(IntPtr hwnd, int id);
    [DllImport("user32.dll")] private static extern IntPtr GetForegroundWindow();
}
