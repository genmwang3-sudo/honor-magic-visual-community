using System.Buffers.Binary;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Net;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Security.Cryptography.X509Certificates;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace MagicCommunity;

internal enum HiShareWire { UDP, TCP }
internal sealed record HiShareOwner(string Name, bool HonorManager = false);

internal sealed class HiSharePorts(string root, Func<HiShareWire, int>? probe = null,
    Func<HiShareWire, HiShareOwner?>? owner = null, TimeProvider? clock = null)
{
    internal const int Port = 5684;
    internal const string LogName = "hishare-port.jsonl";
    private readonly object gate = new();
    private readonly Dictionary<(HiShareWire, string), (string Detail, DateTimeOffset At)> recent = [];
    private readonly TimeProvider time = clock ?? TimeProvider.System;

    internal void Check(bool receiving)
    {
        string stage = receiving ? "receive" : "discover";
        var errors = new List<string>();
        foreach (var protocol in receiving ? new[] { HiShareWire.UDP, HiShareWire.TCP } : [HiShareWire.UDP])
        {
            int code = (probe ?? Bind)(protocol);
            if (code != 0) errors.Add(Describe(protocol, stage, code));
        }
        if (errors.Count > 0) throw new HiShareProblem(string.Join("\n", errors));
    }

    internal string Describe(HiShareWire protocol, string stage, int code)
    {
        if (stage is not ("discover" or "receive")) throw new ArgumentOutOfRangeException(nameof(stage));
        HiShareOwner? found = null;
        try { found = (owner ?? FindOwner)(protocol); }
        catch (Exception e) when (e is not OutOfMemoryException) { }
        string process = found?.Name is { } name && Regex.IsMatch(name, @"\A[\p{L}0-9_ .-]{1,80}\.exe\z", RegexOptions.IgnoreCase)
            ? name : "unknown";
        bool honor = process.Equals("HnTrustCircleService.exe", StringComparison.OrdinalIgnoreCase) && found?.HonorManager == true;
        string who = honor ? $"荣耀电脑管家（{process}）正在使用此端口。" :
            process != "unknown" ? $"当前占用进程为 {process}。" :
            code == 10013 ? "系统拒绝绑定，可能已有占用或端口受系统限制，未能确认进程。" :
            "未能确认占用进程，可能是电脑管家或其他分享工具。";
        bool logged = Record(protocol, stage, code, process, honor);
        string effect = protocol == HiShareWire.UDP ? (stage == "discover" ? "无法查找附近设备" : "手机无法发现电脑") : "电脑无法接收文件";
        return $"{protocol} {Port} 不可用，{effect}。{who}请在相应软件中结束分享后重试。原互联仍可用。" +
            (logged ? "" : " 本次诊断日志未能写入。");
    }

    private bool Record(HiShareWire protocol, string stage, int code, string process, bool honor)
    {
        lock (gate)
        {
            var now = time.GetUtcNow();
            string detail = $"{process}/{code}/{honor}";
            if (recent.TryGetValue((protocol, stage), out var prior) && prior.Detail == detail && now - prior.At < TimeSpan.FromMinutes(2)) return true;
            try
            {
                string dir = Path.Combine(root, "logs");
                Directory.CreateDirectory(dir);
                string path = Path.Combine(dir, LogName);
                if (File.Exists(path) && new FileInfo(path).Length >= 131072) File.Move(path, path + ".1", true);
                string line = JsonSerializer.Serialize(new { at = now, @event = "hishare.port_conflict", protocol = protocol.ToString(),
                    port = Port, stage, process, confirmedHonorManager = honor, errorCode = code });
                File.AppendAllText(path, line + Environment.NewLine);
                recent[(protocol, stage)] = (detail, now);
                return true;
            }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return false; }
        }
    }

    internal static bool TryBindError(string line, bool receiving, out HiShareWire wire, out int code)
    {
        wire = HiShareWire.UDP;
        code = 0;
        bool udp = line.StartsWith("[发现] 绑定 UDP 5684 失败", StringComparison.Ordinal) ||
            (!receiving && line.StartsWith("[错误]", StringComparison.Ordinal) && (line.Contains("绑定") || line.Contains("bind", StringComparison.OrdinalIgnoreCase)));
        bool tcp = receiving && line.StartsWith("[错误] TCP 监听失败", StringComparison.Ordinal);
        if (!udp && !tcp) return false;
        wire = tcp ? HiShareWire.TCP : HiShareWire.UDP;
        var m = Regex.Match(line, @"(?:os error |错误(?:代码)?[ ：:]*)([0-9]{1,6})", RegexOptions.IgnoreCase);
        if (m.Success) int.TryParse(m.Groups[1].Value, out code);
        return true;
    }

    private static int Bind(HiShareWire wire)
    {
        try
        {
            using var socket = new Socket(AddressFamily.InterNetwork, wire == HiShareWire.UDP ? SocketType.Dgram : SocketType.Stream,
                wire == HiShareWire.UDP ? ProtocolType.Udp : ProtocolType.Tcp) { ExclusiveAddressUse = true };
            socket.Bind(new IPEndPoint(IPAddress.Any, Port));
            return 0;
        }
        catch (SocketException e) { return e.NativeErrorCode; }
    }

    [DllImport("iphlpapi.dll")] private static extern uint GetExtendedUdpTable(nint data, ref int size, bool order, int family, int kind, uint reserved);
    [DllImport("iphlpapi.dll")] private static extern uint GetExtendedTcpTable(nint data, ref int size, bool order, int family, int kind, uint reserved);

    private static HiShareOwner? FindOwner(HiShareWire wire)
    {
        bool udp = wire == HiShareWire.UDP;
        uint Read(nint data, ref int size) => udp ? GetExtendedUdpTable(data, ref size, false, 2, 1, 0) :
            GetExtendedTcpTable(data, ref size, false, 2, 3, 0);
        int size = 0;
        if (Read(0, ref size) != 122 || size is < 4 or > 4_194_304) return null;
        nint memory = Marshal.AllocHGlobal(size);
        try
        {
            int allocated = size;
            if (Read(memory, ref size) != 0) return null;
            int rows = Marshal.ReadInt32(memory), stride = udp ? 12 : 24;
            if (rows < 0 || rows > (allocated - 4) / stride) return null;
            var ids = new HashSet<int>();
            for (int i = 0; i < rows; i++)
            {
                nint row = memory + 4 + i * stride;
                if (BinaryPrimitives.ReverseEndianness((ushort)Marshal.ReadInt32(row, udp ? 4 : 8)) == Port)
                    ids.Add(Marshal.ReadInt32(row, udp ? 8 : 20));
            }
            if (ids.Count != 1) return null;
            using var p = Process.GetProcessById(ids.Single());
            string name = p.ProcessName + ".exe";
            if (!name.Equals("HnTrustCircleService.exe", StringComparison.OrdinalIgnoreCase)) return new(name);
            try
            {
                string? image = p.MainModule?.FileName;
                if (image != null && FromHonorManager(image)) return new(name, true);
            }
            catch (Exception e) when (e is not OutOfMemoryException) { }
            return new(name);
        }
        finally { Marshal.FreeHGlobal(memory); }
    }

    private static bool FromHonorManager(string image)
    {
        if (!new[] { Environment.SpecialFolder.ProgramFiles, Environment.SpecialFolder.ProgramFilesX86 }
            .Select(Environment.GetFolderPath).Where(p => !string.IsNullOrEmpty(p))
            .Any(p => image.StartsWith(Path.Combine(p, "HONOR", "PCManager") + "\\", StringComparison.OrdinalIgnoreCase))) return false;
        if (!SignedAndTrustedOffline(image)) return false;
#pragma warning disable SYSLIB0057 // Extract the embedded signer after WinVerifyTrust validated the signed PE.
        using var certificate = X509Certificate.CreateFromSignedFile(image);
#pragma warning restore SYSLIB0057
        var info = FileVersionInfo.GetVersionInfo(image);
        return certificate.Subject.Contains("HONOR", StringComparison.OrdinalIgnoreCase) &&
            (info.CompanyName ?? "").Contains("HONOR", StringComparison.OrdinalIgnoreCase);
    }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct TrustFile
    {
        internal uint Size;
        [MarshalAs(UnmanagedType.LPWStr)] internal string Path;
        internal nint File, Subject;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct TrustData
    {
        internal uint Size;
        internal nint Callback, Client;
        internal uint Ui, Revocation, Choice;
        internal nint File;
        internal uint Action;
        internal nint State, Url;
        internal uint Flags, Context;
        internal nint Signature;
    }

    [DllImport("wintrust.dll", ExactSpelling = true)]
    private static extern int WinVerifyTrust(nint window, ref Guid action, ref TrustData data);

    private static bool SignedAndTrustedOffline(string path)
    {
        var input = new TrustFile { Size = (uint)Marshal.SizeOf<TrustFile>(), Path = path };
        nint file = Marshal.AllocHGlobal(Marshal.SizeOf<TrustFile>());
        Marshal.StructureToPtr(input, file, false);
        try
        {
            var action = new Guid("00AAC56B-CD44-11D0-8CC2-00C04FC295EE");
            // No UI and no network retrieval. If the local trust cache cannot verify the image, keep the owner unattributed.
            var data = new TrustData { Size = (uint)Marshal.SizeOf<TrustData>(), Ui = 2, Choice = 1, File = file, Flags = 0x1010 };
            return WinVerifyTrust(-1, ref action, ref data) == 0;
        }
        finally { Marshal.DestroyStructure<TrustFile>(file); Marshal.FreeHGlobal(file); }
    }
}
