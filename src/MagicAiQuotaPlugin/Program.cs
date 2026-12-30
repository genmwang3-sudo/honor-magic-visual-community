using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using Magic.ToolbarExtension;

namespace MagicAiQuotaPlugin;

internal static class Program
{
    private const string DefaultHostPath = @"C:\Program Files\MagicCommunityDesktop\MagicCommunity.exe";

    [STAThread]
    private static async Task<int> Main(string[] args)
    {
        if (args.Contains("--validate", StringComparer.OrdinalIgnoreCase))
        {
            bool ok = AiQuotaReader.RunSelfTest(out string summary);
            Console.WriteLine(summary);
            Console.WriteLine(ok ? "VALIDATE_OK" : "VALIDATE_FAILED");
            return ok ? 0 : 1;
        }

        using var mutex = new Mutex(true, @"Local\MagicAiQuotaPlugin-v1", out bool created);
        if (!created) return 0;

        string? hostOverride = null;
        for (int i = 0; i < args.Length - 1; i++)
        {
            if (string.Equals(args[i], "--host-image", StringComparison.OrdinalIgnoreCase))
                hostOverride = args[i + 1];
        }
        string expectedHost = NormalizePath(ResolveExpectedHost(hostOverride));

        string registryRoot = Path.Combine(
            Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
            "MagicCommunity", "Extensions", "v1");

        string mode = "max";
        bool mounted = false;
        var alertTriggered = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        ToolbarOverlay? activeOverlay = null;
        DateTimeOffset overlayUntil = DateTimeOffset.MinValue;
        ToolbarProviderServer? server = null;
        object stateGate = new();
        QuotaPlan[] lastPlans = [];

        void PublishCurrent()
        {
            if (server is null) return;
            long now = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
            ToolbarOverlay? overlay;
            string curMode;
            QuotaPlan[] snap;
            lock (stateGate)
            {
                if (activeOverlay is not null && DateTimeOffset.UtcNow >= overlayUntil)
                    activeOverlay = null;
                overlay = activeOverlay;
                curMode = mode;
                snap = lastPlans;
            }
            try { server.Publish(AiQuotaReader.BuildToolbarContent(snap, curMode, now, overlay)); }
            catch { }
        }

        void RefreshOnce()
        {
            long now = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
            var plans = AiQuotaReader.ScanAll(now);
            lock (stateGate)
            {
                lastPlans = plans;
                foreach (var p in plans)
                {
                    var main = p.PickMain("max", now);
                    if (main is null) continue;
                    bool high = main.UsedPercent >= AiQuotaReader.AlertThreshold;
                    if (high && alertTriggered.Add(p.Id))
                    {
                        activeOverlay = new ToolbarOverlay(
                            "AI 额度",
                            $"{p.Name} 已用 {(int)Math.Round(main.UsedPercent)}%",
                            1,
                            Attention: true,
                            ClickAction: "cycle_mode",
                            TrailingAction: new ToolbarAction("dismiss", "知道了"));
                        overlayUntil = DateTimeOffset.UtcNow.AddSeconds(6);
                    }
                    else if (!high && main.UsedPercent < AiQuotaReader.AlertThreshold * 0.5)
                    {
                        alertTriggered.Remove(p.Id);
                    }
                }
            }
            PublishCurrent();
        }

        Task<bool> OnState(HostState state)
        {
            lock (stateGate) { mounted = state.Mounted; }
            if (state.Mounted) RefreshOnce();
            return Task.FromResult(true);
        }

        Task OnAction(string id)
        {
            if (id.StartsWith("open_tool_", StringComparison.OrdinalIgnoreCase))
            {
                string toolId = id["open_tool_".Length..];
                if (!TryOpenOrFocusTool(toolId))
                    OpenDropDir();
                return Task.CompletedTask;
            }
            switch (id)
            {
                case "cycle_mode":
                    lock (stateGate) { mode = AiQuotaReader.NextMode(mode); activeOverlay = null; }
                    PublishCurrent();
                    break;
                case "dismiss":
                    lock (stateGate) { activeOverlay = null; }
                    PublishCurrent();
                    break;
                case "open_dir":
                    OpenDropDir();
                    break;
            }
            return Task.CompletedTask;
        }

        static void OpenDropDir()
        {
            try
            {
                AiQuotaReader.EnsureDropDirWithSample();
                Process.Start(new ProcessStartInfo("explorer.exe", "\"" + AiQuotaReader.CustomDropDir + "\"") { UseShellExecute = true })?.Dispose();
            }
            catch { }
        }

        static bool TryOpenOrFocusTool(string toolId)
        {
            string local = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
            (string[] ProcNames, string[] LaunchPaths) spec = toolId.ToLowerInvariant() switch
            {
                "antigravity" => (["Antigravity"], [Path.Combine(local, "Programs", "Antigravity", "Antigravity.exe")]),
                "zcode" => (["ZCode"], [Path.Combine(local, "Programs", "ZCode", "ZCode.exe")]),
                "claude" => (["Claude"], [Path.Combine(local, "AnthropicClaude", "claude.exe")]),
                "codex" => (["Codex", "WindowsTerminal"], []),
                _ => ([], [])
            };
            foreach (string procName in spec.ProcNames)
            {
                try
                {
                    foreach (var p in Process.GetProcessesByName(procName))
                    {
                        using (p)
                        {
                            if (p.MainWindowHandle != IntPtr.Zero)
                            {
                                ShowWindow(p.MainWindowHandle, 9); // SW_RESTORE
                                SetForegroundWindow(p.MainWindowHandle);
                                return true;
                            }
                        }
                    }
                }
                catch { }
            }
            foreach (string exe in spec.LaunchPaths)
            {
                if (!File.Exists(exe)) continue;
                try
                {
                    Process.Start(new ProcessStartInfo(exe) { UseShellExecute = true })?.Dispose();
                    return true;
                }
                catch { }
            }
            return false;
        }

        bool AllowPeer(int peerPid)
        {
            try
            {
                using var self = Process.GetCurrentProcess();
                using var peer = Process.GetProcessById(peerPid);
                if (peer.SessionId != self.SessionId) return false;
                string? image = peer.MainModule?.FileName;
                if (string.IsNullOrEmpty(image)) return false;
                return string.Equals(NormalizePath(image), expectedHost, StringComparison.OrdinalIgnoreCase);
            }
            catch { return false; }
        }

        server = new ToolbarProviderServer(
            registryRoot,
            AiQuotaReader.ExtensionId,
            AiQuotaReader.DisplayName,
            "1.0.0",
            OnState,
            OnAction,
            AllowPeer);

        RefreshOnce();

        using var cts = new CancellationTokenSource();
        AppDomain.CurrentDomain.ProcessExit += (_, _) => { try { cts.Cancel(); } catch { } };
        try
        {
            while (!cts.Token.IsCancellationRequested)
            {
                await Task.Delay(TimeSpan.FromSeconds(15), cts.Token);
                bool isMounted;
                bool overlayExpiring;
                lock (stateGate)
                {
                    isMounted = mounted;
                    overlayExpiring = activeOverlay is not null && DateTimeOffset.UtcNow >= overlayUntil;
                }
                if (isMounted && !IsFullscreenBusy()) RefreshOnce();
                else if (overlayExpiring) PublishCurrent();
            }
        }
        catch (OperationCanceledException) { }
        finally
        {
            await server.DisposeAsync();
        }
        return 0;
    }

    private static string ResolveExpectedHost(string? hostOverride)
    {
        if (!string.IsNullOrWhiteSpace(hostOverride)) return hostOverride;
        try
        {
            string reg = Path.Combine(
                Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
                "MagicCommunity", "Deployment", "installation.json");
            if (File.Exists(reg))
            {
                using var doc = JsonDocument.Parse(File.ReadAllText(reg));
                if (doc.RootElement.TryGetProperty("codeDirectory", out var cd) && cd.ValueKind == JsonValueKind.String)
                {
                    string candidate = Path.Combine(cd.GetString()!, "MagicCommunity.exe");
                    if (File.Exists(candidate)) return candidate;
                }
            }
        }
        catch { }
        return DefaultHostPath;
    }

    private static string NormalizePath(string path)
    {
        try
        {
            string full = Path.GetFullPath(path);
            if (!File.Exists(full)) return full;
            using var handle = File.OpenHandle(full, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
            var sb = new StringBuilder(4096);
            uint len = GetFinalPathNameByHandle(handle, sb, (uint)sb.Capacity, 0);
            if (len == 0 || len >= sb.Capacity) return full;
            string final = sb.ToString();
            return final.StartsWith(@"\\?\", StringComparison.Ordinal) ? final[4..] : final;
        }
        catch { return path; }
    }

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern uint GetFinalPathNameByHandle(Microsoft.Win32.SafeHandles.SafeFileHandle file, StringBuilder path, uint size, uint flags);

    [DllImport("user32.dll")]
    private static extern bool ShowWindow(IntPtr hWnd, int nCmdShow);

    [DllImport("user32.dll")]
    private static extern bool SetForegroundWindow(IntPtr hWnd);

    [StructLayout(LayoutKind.Sequential)]
    private struct NativeRect { public int Left, Top, Right, Bottom; }

    [StructLayout(LayoutKind.Sequential)]
    private struct MonitorInfo { public int Size; public NativeRect Monitor; public NativeRect Work; public uint Flags; }

    [DllImport("shell32.dll")]
    private static extern int SHQueryUserNotificationState(out int state);

    [DllImport("user32.dll")]
    private static extern IntPtr GetForegroundWindow();

    [DllImport("user32.dll")]
    private static extern bool IsWindowVisible(IntPtr hWnd);

    [DllImport("user32.dll")]
    private static extern bool IsIconic(IntPtr hWnd);

    [DllImport("user32.dll")]
    private static extern bool IsZoomed(IntPtr hWnd);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern int GetClassNameW(IntPtr hWnd, StringBuilder lpClassName, int nMaxCount);

    [DllImport("user32.dll", EntryPoint = "GetWindowLongPtrW")]
    private static extern IntPtr GetWindowLongPtr(IntPtr hWnd, int nIndex);

    [DllImport("user32.dll")]
    private static extern IntPtr MonitorFromWindow(IntPtr hWnd, uint dwFlags);

    [DllImport("user32.dll")]
    private static extern bool GetMonitorInfoW(IntPtr hMonitor, ref MonitorInfo lpmi);

    [DllImport("user32.dll")]
    private static extern bool GetClientRect(IntPtr hWnd, out NativeRect lpRect);

    [DllImport("user32.dll")]
    private static extern int MapWindowPoints(IntPtr hWndFrom, IntPtr hWndTo, ref NativeRect lpPoints, uint cPoints);

    private static bool IsFullscreenBusy()
    {
        try
        {
            if (SHQueryUserNotificationState(out int state) == 0 && state is 3 or 4) return true;
            IntPtr fg = GetForegroundWindow();
            if (fg == IntPtr.Zero || !IsWindowVisible(fg) || IsIconic(fg)) return false;
            var sb = new StringBuilder(64);
            GetClassNameW(fg, sb, sb.Capacity);
            if (sb.ToString() is "Progman" or "WorkerW" or "Shell_TrayWnd" or "Shell_SecondaryTrayWnd") return false;
            long style = GetWindowLongPtr(fg, -16).ToInt64();
            if (IsZoomed(fg) && ((style & 0x00C00000L) == 0x00C00000L || (style & 0x00040000L) != 0)) return false;
            IntPtr mon = MonitorFromWindow(fg, 0);
            if (mon == IntPtr.Zero) return false;
            var mi = new MonitorInfo { Size = Marshal.SizeOf<MonitorInfo>() };
            if (!GetMonitorInfoW(mon, ref mi) || !GetClientRect(fg, out var client)) return false;
            MapWindowPoints(fg, IntPtr.Zero, ref client, 2);
            return client.Left <= mi.Monitor.Left + 2 &&
                   client.Top <= mi.Monitor.Top + 2 &&
                   client.Right >= mi.Monitor.Right - 2 &&
                   client.Bottom >= mi.Monitor.Bottom - 2;
        }
        catch { return false; }
    }
}
