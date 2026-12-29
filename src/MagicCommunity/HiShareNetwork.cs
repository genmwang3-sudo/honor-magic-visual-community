using System.Buffers.Binary;
using System.Globalization;
using System.Net;
using System.Net.NetworkInformation;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Text.RegularExpressions;

namespace MagicCommunity;

internal sealed record HiShareLan(string Id, string Name, IPAddress Address, int Prefix, int Index)
{
    private uint Host => BinaryPrimitives.ReadUInt32BigEndian(Address.GetAddressBytes());
    private uint Mask => uint.MaxValue << (32 - Prefix);
    private static bool Private(uint n) => (n >> 24) == 10 || (n >> 20) == 0xac1 || (n >> 16) == 0xc0a8;
    internal bool PrivateSubnet => Prefix is >= 1 and <= 30 && Private(Host & Mask) && Private(Host | ~Mask) &&
        (Host >> 24) == ((Host | ~Mask) >> 24);
    internal bool Contains(IPAddress other)
    {
        if (other.AddressFamily != AddressFamily.InterNetwork || !PrivateSubnet) return false;
        uint peer = BinaryPrimitives.ReadUInt32BigEndian(other.GetAddressBytes());
        return (peer & Mask) == (Host & Mask) && peer != Host && peer != (Host & Mask) && peer != (Host | ~Mask);
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct Route
    {
        internal uint Destination, Mask, Policy, NextHop, Index, Type, Protocol, Age, As, Metric1, Metric2, Metric3, Metric4, Metric5;
    }
    [DllImport("iphlpapi.dll")]
    private static extern uint GetBestRoute(uint destination, uint source, out Route route);
    internal bool Direct(IPAddress target)
    {
        if (!Contains(target)) return false;
        uint dest = BinaryPrimitives.ReadUInt32LittleEndian(target.GetAddressBytes());
        uint own = BinaryPrimitives.ReadUInt32LittleEndian(Address.GetAddressBytes());
        return GetBestRoute(dest, 0, out var route) == 0 && route.Index == (uint)Index && route.Type == 3 &&
            (route.NextHop == 0 || route.NextHop == own);
    }
}

// Keep structural equality for the full confirmation, including interfaces without a broadcast subnet.
internal sealed record HiShareListener(HiShareLan Link, HiShareListener? Next);

internal sealed record HiShareNetworkScope(HiShareLan First, HiShareLan? Second = null, HiShareListener? Listeners = null)
{
    internal static HiShareNetworkScope Read()
    {
        var rows = new List<(HiShareLan Lan, bool Hardware)>();
        var listeners = new List<HiShareLan>();
        foreach (var adapter in NetworkInterface.GetAllNetworkInterfaces())
        {
            var properties = adapter.GetIPProperties();
            var addresses = properties.UnicastAddresses.Where(u => u.Address.AddressFamily == AddressFamily.InterNetwork &&
                !IPAddress.IsLoopback(u.Address) && !u.Address.Equals(IPAddress.Any)).ToArray();
            if (addresses.Length == 0) continue;
            int index = properties.GetIPv4Properties()?.Index ?? 0;
            bool hardware = adapter.OperationalStatus == OperationalStatus.Up && IsHardware(adapter, index);
            foreach (var u in addresses)
            {
                // A wildcard listener can also receive on connected prefixes omitted from discovery broadcasts.
                // A disconnected adapter's local-only link address cannot receive or advertise.
                if (adapter.OperationalStatus != OperationalStatus.Up &&
                    (u.PrefixLength is 0 or 32 || u.Address.ToString().StartsWith("169.254.", StringComparison.Ordinal))) continue;
                var lan = new HiShareLan(adapter.Id, adapter.Name, u.Address, u.PrefixLength, index);
                // IF_TYPE_PROP_VIRTUAL (53) and tunnels with a single host route cannot
                // broadcast to a subnet. The CLI still binds to all addresses.
                if (adapter.OperationalStatus == OperationalStatus.Up && u.PrefixLength == 32 &&
                    ((int)adapter.NetworkInterfaceType == 53 || adapter.NetworkInterfaceType == NetworkInterfaceType.Tunnel))
                    listeners.Add(lan);
                else
                    rows.Add((lan, hardware));
            }
        }
        return Select(rows, listeners);
    }

    internal static HiShareNetworkScope Select(IReadOnlyList<(HiShareLan Lan, bool Hardware)> rows,
        IReadOnlyList<HiShareLan>? listeners = null)
    {
        listeners ??= [];
        if (rows.Count == 0)
            throw new HiShareProblem("请先连接手机所在的 Wi-Fi、热点或有线私网，再重试。");
        var all = rows.Select(r => r.Lan).Concat(listeners).ToArray();
        if (rows.Count > 2 || rows.Any(r => !r.Hardware || !r.Lan.PrivateSubnet) ||
            listeners.Any(l => l.Prefix != 32) ||
            all.Any(l => l.Index <= 0 || l.Address.AddressFamily != AddressFamily.InterNetwork ||
                string.IsNullOrWhiteSpace(l.Id) || string.IsNullOrWhiteSpace(l.Name) ||
                Regex.IsMatch(l.Name, @"[\p{Cc}\p{Cf}\p{Zl}\p{Zp}]")) ||
            all.Select(l => l.Id).Distinct(StringComparer.OrdinalIgnoreCase).Count() != all.Length ||
            all.Select(l => l.Index).Distinct().Count() != all.Length ||
            all.Select(l => l.Address).Distinct().Count() != all.Length)
            throw new HiShareProblem("HiShare 会覆盖当前网络。检测到公网、虚拟网卡或无法确认的范围。请只连接一至两个可信的物理私网后重试，原互联仍可用。");
        var ordered = rows.OrderBy(r => r.Lan.Id, StringComparer.OrdinalIgnoreCase).ToArray();
        HiShareListener? head = null;
        foreach (var link in listeners.OrderByDescending(l => l.Id, StringComparer.OrdinalIgnoreCase))
            head = new(link, head);
        return new(ordered[0].Lan, ordered.Length == 2 ? ordered[1].Lan : null, head);
    }

    internal string Confirmation(bool receiving)
    {
        static string Label(HiShareLan lan) => $"{lan.Name}　{lan.Address}/{lan.Prefix}";
        string action = receiving ? "本次临时接收（5 分钟）" : "本次查找附近设备";
        string scope = Second is { } other
            ? $"{action}会同时覆盖以下两个网络：\n\n{Label(First)}\n{Label(other)}\n\n仅当两个网络均可信时继续。"
            : $"{action}会使用以下网络：\n\n{Label(First)}\n\n仅当此网络可信时继续。";
        if (Listeners != null)
        {
            scope += "\n\n以下虚拟接口也可能收到请求，不能用作发送目标。";
            for (var entry = Listeners; entry != null; entry = entry.Next)
                scope += "\n" + Label(entry.Link);
            scope += "\n\n请确认以上所有网络均可信，否则请取消。";
        }
        return scope + (receiving ? "\n手机请选择「互联电脑」。收到的普通文件需另存，关闭窗口会停止接收。" : "");
    }

    internal HiShareLan? NetworkFor(IPAddress peer)
    {
        if (peer.Equals(First.Address) || peer.Equals(Second?.Address)) return null;
        for (var entry = Listeners; entry != null; entry = entry.Next)
            if (entry.Link.Address.Equals(peer)) return null;
        bool first = First.Contains(peer), second = Second?.Contains(peer) == true;
        return first == second ? null : first ? First : Second;
    }
    internal bool Direct(IPAddress peer) => NetworkFor(peer)?.Direct(peer) == true;

    // Mirrors PhysicalLink in system-native/network-connection.h. Read OS hardware/filter flags
    // instead of assuming every type-6 adapter (including a VPN) is a physical Ethernet link.
    private static bool IsHardware(NetworkInterface adapter, int index)
    {
        if (index <= 0 || adapter.NetworkInterfaceType is not (NetworkInterfaceType.Wireless80211 or NetworkInterfaceType.Ethernet)) return false;
        var row = new IfRow { Index = (uint)index };
        return GetIfEntry2(ref row) == 0 && Guid.TryParse(adapter.Id, out var guid) && row.Guid == guid &&
            row.OperStatus == 1 && (row.Flags & 3) == 1 &&
            (row.Type == 71 || (row.Type == 6 && row.PhysicalMedium is 0 or 14));
    }
    // MIB_IF_ROW2, Windows SDK netioapi.h. Inline arrays keep the P/Invoke structure blittable.
    [System.Runtime.CompilerServices.InlineArray(257)] private struct IfText { private ushort first; }
    [System.Runtime.CompilerServices.InlineArray(32)] private struct PhysicalAddress { private byte first; }
    [System.Runtime.CompilerServices.InlineArray(20)] private struct Statistics { private ulong first; }
    [StructLayout(LayoutKind.Sequential)]
    private struct IfRow
    {
        internal ulong Luid;
        internal uint Index;
        internal Guid Guid;
        internal IfText Alias, Description;
        internal uint AddressLength;
        internal PhysicalAddress Address, PermanentAddress;
        internal uint Mtu, Type, TunnelType, MediaType, PhysicalMedium, AccessType, DirectionType;
        internal byte Flags;
        internal uint OperStatus, AdminStatus, MediaState;
        internal Guid NetworkGuid;
        internal uint ConnectionType;
        internal Statistics Statistics;
    }
    [DllImport("iphlpapi.dll", ExactSpelling = true)]
    private static extern uint GetIfEntry2(ref IfRow row);
}

internal sealed record HiSharePeer(string Name, string Kind, string Endpoint, IPAddress Address, string Tag, bool Accepts)
{
    public override string ToString() => $"{Name} · {Kind} · {Endpoint}" + (Accepts ? "" : " · 对方未允许接收");
}

internal static partial class HiShareDiscovery
{
    [GeneratedRegex(@"^发现: ([^()\[\]@\p{C}]{1,80}) \(([^(),\p{C}]{1,40}), ([^(),\p{C}]{1,32})\) @ ([0-9.]{7,15}):([1-9][0-9]{0,4})  \[(id [0-9a-fA-F]{12}|无设备标识)\](  ← 对方未允许接收)?$", RegexOptions.CultureInvariant)]
    private static partial Regex Candidate();

    internal static HiSharePeer[] Parse(IReadOnlyList<string> lines, int exit, HiShareNetworkScope scope)
    {
        if (exit == 1 && lines.Any(l => l.StartsWith("没有发现设备。", StringComparison.Ordinal))) return [];
        var entries = new Dictionary<string, HiSharePeer>(StringComparer.Ordinal);
        int count = 0;
        foreach (string line in lines.Where(l => l.StartsWith("发现:", StringComparison.Ordinal)))
        {
            Match m = Candidate().Match(line);
            if (!m.Success || !IPAddress.TryParse(m.Groups[4].Value, out var ip) || ip.ToString() != m.Groups[4].Value ||
                scope.NetworkFor(ip) == null || !ushort.TryParse(m.Groups[5].Value, NumberStyles.None, CultureInfo.InvariantCulture, out var port) || port == 0)
                throw Invalid();
            string endpoint = $"{ip}:{port}";
            var peer = new HiSharePeer(m.Groups[1].Value, m.Groups[3].Value, endpoint, ip, m.Groups[6].Value, !m.Groups[7].Success);
            if (!entries.TryAdd(endpoint, peer)) throw Invalid();
            count++;
        }
        if (exit != 0 || count is < 1 or > 64 || lines.LastOrDefault(l => l.Length != 0) != $"共发现 {count} 台设备") throw Invalid();
        return entries.Values.ToArray();
    }

    private static HiShareProblem Invalid() => new("设备发现结果不完整或格式不匹配，请重新查找。");
}
