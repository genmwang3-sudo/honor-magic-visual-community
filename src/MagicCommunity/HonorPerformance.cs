using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using Microsoft.Win32.SafeHandles;

namespace MagicCommunity;

// Local OEM interface. An ordinary status read never prompts for authorization.
// The host posts a packed result to the request's message-only window.
internal sealed class HonorPerformance
{
    internal const string Source = "荣耀电脑管家";
    internal const uint Query = 1474, Set = 1475, Cpu = 1477, Gpu = 1478;
    internal readonly record struct Reply(int Status, ulong Payload);
    internal sealed record Mode(int Id, string Name, bool Available, string Reason);
    internal enum Recovery { Retry, Authorize, Manager, Unavailable }
    internal sealed record State(int Current, Mode[] Modes, string Issue = "", Recovery Action = Recovery.Retry)
    {
        internal string? MissingComponent { get; init; }
        internal static State Unavailable(string message) => new(-1, [], message);
        internal string Name => Modes.FirstOrDefault(m => m.Id == Current)?.Name ?? "未知模式";
    }

    // Mask bits use mode ids. Reason nibbles use the position in this table.
    private static readonly (int Id, string Name)[] Catalogue =
        [(0, "智能"), (1, "高能"), (3, "Hunter"), (4, "静音 Hunter"), (5, "隐藏")];
    internal static HonorPerformance Local { get; } = new(() => HonorPcManager.ServicesVisible, Exchange);
    private readonly Func<bool> signedIn;
    private readonly Func<uint, int, Reply?> exchange;
    private int changing;

    internal HonorPerformance(Func<bool> signedIn, Func<uint, int, Reply?> exchange)
        => (this.signedIn, this.exchange) = (signedIn, exchange);

    private Reply? Request(uint message, int value = 0)
    {
        if (!signedIn()) return null;
        try
        {
            var reply = exchange(message, value);
            return signedIn() ? reply : null;
        }
        catch (Exception e) when (e is not OutOfMemoryException) { return null; }
    }

    internal double? Temperature(uint sensor)
    {
        if (sensor is not (Cpu or Gpu)) return null;
        if (Request(sensor) is not { Status: 0 } reply ||
            (reply.Payload & 255) != (sensor == Cpu ? 1UL : 2UL) || reply.Payload >> 24 != 0) return null;
        int celsius = (int)(reply.Payload >> 8);
        return celsius is > 0 and <= 150 ? celsius : null;
    }

    internal static State MissingModeSource(string file, bool managerPresent) =>
        new(-1, [], "缺少荣耀性能组件", managerPresent ? Recovery.Manager : Recovery.Unavailable)
            { MissingComponent = file };

    internal State Read()
    {
        var result = Request(Query);
        // A valid response always wins. Only check local installation on a
        // failed read. A repaired installation is detected on next open.
        bool local = ReferenceEquals(this, Local) && result is not { Status: 0 } && signedIn();
        if (local && HonorSensorHost.MissingModeFile(File.Exists) is { } missing)
            return MissingModeSource(missing, HonorPcManager.Find() != null);
        if (result == null)
        {
            bool notStarted = local && FindHost() == 0;
            return new(-1, [], "未收到管家响应", notStarted ? Recovery.Authorize : Recovery.Retry);
        }
        if (result.Value.Status != 0)
        {
            // A failed query may still include a default-looking snapshot. Never
            // infer the current mode or hardware support from that reply.
            bool denied = result.Value.Status is -3 or unchecked((int)0x80041003) or unchecked((int)0x80070005);
            return new(-1, [], "性能模式读取失败", denied ? Recovery.Authorize : Recovery.Retry);
        }
        ulong data = result.Value.Payload;
        int current = (int)(data & 15), count = (int)((data >> 20) & 15);
        if (((data >> 24) & 15) != 1 || count < 1 || count > 8 || data >> 53 != 0)
            return State.Unavailable("管家返回了未知的模式信息");
        int supported = (int)((data >> 4) & 255), available = (int)((data >> 12) & 255);
        List<Mode> choices = [];
        for (int i = 0; i < Catalogue.Length; i++)
        {
            var (id, name) = Catalogue[i];
            if ((supported & (1 << id)) == 0) continue;
            int reason = (int)((data >> (32 + 4 * i)) & 15);
            bool enabled = (available & (1 << id)) != 0 && reason == 0;
            choices.Add(new(id, name, enabled, enabled ? "" : reason switch
            {
                1 => "机型不支持", 2 => "BIOS 不支持", 3 => "请连接电源", 4 => "电量过低",
                5 => "适配器不支持", 6 => "暂不支持", 7 => "模式无效", 8 => "读取失败", _ => "暂不可用"
            }));
        }
        return choices.Count <= count && choices.Exists(m => m.Id == current)
            ? new(current, choices.ToArray()) : State.Unavailable("管家未提供可核对的模式");
    }

    // Re-read power/adapter restrictions immediately before changing, then verify
    // the actual state. The set reply may also encode a failed follow-up query.
    internal State Change(int target, Func<bool> stillRequested)
    {
        if (Interlocked.CompareExchange(ref changing, 1, 0) != 0)
            return State.Unavailable("正在切换模式");
        try
        {
            if (!Catalogue.Any(m => m.Id == target)) return State.Unavailable("未知模式");
            var before = Read();
            if (before.Current == target || before.Issue.Length != 0) return before;
            var option = before.Modes.FirstOrDefault(m => m.Id == target);
            if (option is not { Available: true })
                return before with { Issue = option?.Reason ?? "机型不支持" };
            if (!stillRequested()) return before;
            var reply = Request(Set, target);
            var after = Read();
            if (after.Current == target) return after;
            bool expected = reply is { } r && ((r.Payload >> 24) & 255) == (ulong)(2 | (target << 4));
            string issue = !expected ? "未收到有效回执，请刷新核对" : reply?.Status switch
            {
                -5 => "当前条件不支持该模式", -6 => "管家未能下发模式",
                -100 => "管家性能服务未就绪", _ => "切换未确认，请刷新核对"
            };
            return after with { Issue = issue };
        }
        finally { Volatile.Write(ref changing, 0); }
    }

    // Authorization is a fresh read only. The user chooses a mode separately.
    internal State AuthorizeRead(Func<bool> stillRequested, Func<Func<bool>, bool> authorize)
    {
        bool Current() => signedIn() && stillRequested();
        var fallback = new State(-1, [], "请从荣耀电脑管家查看模式", Recovery.Manager);
        if (!Current() || Interlocked.CompareExchange(ref changing, 1, 0) != 0) return fallback;
        try
        {
            var before = Read();
            if (before.Current >= 0 || before.Action != Recovery.Authorize || !Current()) return before;
            if (!authorize(Current) || !Current()) return fallback;
            var after = Read();
            return after.Current >= 0 ? after : fallback;
        }
        finally { Volatile.Write(ref changing, 0); }
    }

    internal static bool RequestAuthorization(Func<bool> current) => RequestAuthorization(current, startup:false);
    internal static bool RequestAuthorization(Func<bool> current, bool startup)
    {
        static int Pid(nint window) => window == 0 ? 0 :
            IsHost(window) && GetWindowThreadProcessId(window, out uint pid) != 0 ? (int)pid : -1;
        if (!current() || HonorSensorHost.MissingModeFile(File.Exists) != null) return false;
        return SensorHost.Authorize(current, () => Pid(FindHost()), pid =>
        {
            nint window = FindHost();
            return pid > 0 && Pid(window) == pid && PostMessageW(window, 0x10 /* WM_CLOSE */, 0, 0);
        }, startup);
    }

    // The manager can already be running when the community session starts.
    // Check its fixed path and publisher once per process lifetime, including
    // externally started hosts. No signature verification on the steady path.
    private sealed record VerifiedProcess(uint Id, long Created);
    private static readonly object IdentityGate = new();
    private static VerifiedProcess? verified;

    private static bool IsHost(nint window)
    {
        if (window == 0 || GetWindowThreadProcessId(window, out uint pid) == 0) return false;
        using var process = OpenProcess(0x1000 /* QUERY_LIMITED_INFORMATION */, false, pid);
        if (process.IsInvalid || !GetProcessTimes(process, out long created, out _, out _, out _) ||
            created == 0) return false;
        lock (IdentityGate)
        {
            if (verified is { } previous && previous.Id == pid && previous.Created == created) return true;
            int size = 1024;
            var path = new StringBuilder(size);
            if (!QueryFullProcessImageNameW(process, 0, path, ref size) ||
                !string.Equals(path.ToString(), HonorSensorHost.PathName, StringComparison.OrdinalIgnoreCase) ||
                !HonorSensorHost.VerifiedImage()) return false;
            verified = new(pid, created);
            return true;
        }
    }

    private static readonly HonorSensorHost SensorHost = new();
    private static nint FindHost() => FindWindowW("MagicFunctionHost_ClassName", "MagicFunctionHost_WindowName");

    // Background tasks only. Fresh HWNDs separate concurrent sensors and prevent
    // a late result for a timed-out request from completing the next one.
    private static Reply? Exchange(uint message, int argument)
    {
        if (!Environment.Is64BitProcess) return null;
        var host = FindHost();
        if (host == 0 && message is (Cpu or Gpu))
            host = SensorHost.Resolve(() => HonorPcManager.ServicesVisible, FindHost, SensorHost.Start);
        if (!IsHost(host)) return null;
        nint recipient = CreateWindowExW(0, "STATIC", "", 0, 0, 0, 0, 0, -3, 0, 0, 0);
        if (recipient == 0) return null;
        try
        {
            uint response = message is Cpu or Gpu ? 1479u : 1476u;
            if (!HonorPcManager.ServicesVisible || !PostMessageW(host, message, argument, recipient)) return null;
            long end = Environment.TickCount64 + (message == Set ? 8000 : 2500);
            while (true)
            {
                if (PeekMessageW(out var result, recipient, response, response, 1))
                {
                    if (result.Window == recipient && result.Message == response)
                        return new(unchecked((int)result.Code), unchecked((ulong)result.Payload));
                    if (result.Message == 0x12) PostQuitMessage((int)result.Code);
                    return null;
                }
                long left = end - Environment.TickCount64;
                if (left <= 0 || MsgWaitForMultipleObjectsEx(0, 0, (uint)left, 8 /* QS_POSTMESSAGE */, 0) != 0) return null;
            }
        }
        finally { DestroyWindow(recipient); }
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct MessageInfo
    {
        internal nint Window;
        internal uint Message;
        internal nuint Code;
        internal nint Payload;
        internal uint Time;
        internal int X, Y;
        internal uint Reserved;
    }

    [DllImport("kernel32.dll")] private static extern bool GetProcessTimes(SafeProcessHandle process,
        out long created, out long exited, out long kernel, out long user);
    [DllImport("kernel32.dll")] private static extern SafeProcessHandle OpenProcess(uint access, bool inherit, uint pid);
    [DllImport("kernel32.dll", CharSet=CharSet.Unicode, ExactSpelling=true)]
    private static extern bool QueryFullProcessImageNameW(SafeProcessHandle process, uint flags, StringBuilder name, ref int size);
    [DllImport("user32.dll", CharSet=CharSet.Unicode, ExactSpelling=true)]
    private static extern nint FindWindowW(string name, string title);
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(nint window, out uint pid);
    [DllImport("user32.dll", CharSet=CharSet.Unicode, ExactSpelling=true)]
    private static extern nint CreateWindowExW(uint ex, string cls, string title, uint style, int x, int y, int w, int h, nint parent, nint menu, nint instance, nint data);
    [DllImport("user32.dll")] private static extern bool PostMessageW(nint window, uint msg, nint value, nint data);
    [DllImport("user32.dll")] private static extern bool PeekMessageW(out MessageInfo result, nint hwnd, uint min, uint max, uint flags);
    [DllImport("user32.dll")] private static extern void PostQuitMessage(int exitCode);
    [DllImport("user32.dll")] private static extern uint MsgWaitForMultipleObjectsEx(uint count, nint handles, uint timeout, uint mask, uint flags);
    [DllImport("user32.dll")] private static extern bool DestroyWindow(nint window);
}
