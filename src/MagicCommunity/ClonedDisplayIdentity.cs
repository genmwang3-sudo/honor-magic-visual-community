using System;
using System.Linq;
using System.Runtime.InteropServices;

namespace MagicCommunity;

internal static class ClonedDisplayIdentity
{
    // DISPLAYCONFIG_PATH_INFO and DISPLAYCONFIG_MODE_INFO have fixed SDK layouts.
    [StructLayout(LayoutKind.Sequential)]
    private struct Adapter { public uint Low; public int High; }
    [StructLayout(LayoutKind.Explicit, Size = 72)]
    private struct Path
    {
        [FieldOffset(0)] public Adapter SourceAdapter;
        [FieldOffset(8)] public uint SourceId;
        [FieldOffset(20)] public Adapter TargetAdapter;
        [FieldOffset(28)] public uint TargetId;
        [FieldOffset(36)] public uint Technology;
    }
    [StructLayout(LayoutKind.Explicit, Size = 64)]
    private struct Mode { [FieldOffset(0)] public uint Type; }
    [StructLayout(LayoutKind.Sequential)]
    private struct Header { public uint Type, Size; public Adapter Adapter; public uint Id; }
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct SourceName
    {
        public Header Header;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string Name;
    }
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct TargetName
    {
        public Header Header;
        public uint Flags, Technology;
        public ushort Manufacturer, Product;
        public uint Connector;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 64)] public string FriendlyName;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string DevicePath;
    }
    [DllImport("user32.dll")] private static extern int GetDisplayConfigBufferSizes(uint flags, out uint paths, out uint modes);
    [DllImport("user32.dll")] private static extern int QueryDisplayConfig(uint flags, ref uint count, [Out] Path[] paths, ref uint modeCount, [Out] Mode[] modes, IntPtr topology);
    [DllImport("user32.dll", EntryPoint = "DisplayConfigGetDeviceInfo")] private static extern int GetSource(ref SourceName source);
    [DllImport("user32.dll", EntryPoint = "DisplayConfigGetDeviceInfo")] private static extern int GetTarget(ref TargetName target);

    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode)]
    private static extern int CM_Locate_DevNodeW(out uint node, string instance, uint flags);
    [DllImport("cfgmgr32.dll")]
    private static extern int CM_Get_Parent(out uint parent, uint node, uint flags);
    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode)]
    private static extern int CM_Get_DevNode_Registry_PropertyW(uint node, uint property, out uint type, [Out] char[] buffer, ref uint bytes, uint flags);

    // The guest EDID can look exactly like a physical Dell. Verify its adapter,
    // including when the remote session has already ended (phantom devnode).
    internal static bool IsRemoteOutput(string id)
    {
        if (!id.StartsWith(@"\\?\DISPLAY#", StringComparison.OrdinalIgnoreCase) || id.Split('#') is not [_, var model, var instance, _]) return false;
        if (CM_Locate_DevNodeW(out var node, $@"DISPLAY\{model}\{instance}", 1) != 0 ||
            CM_Get_Parent(out var adapter, node, 0) != 0) return false;
        var name = new char[128];
        uint bytes = (uint)name.Length * 2;
        return CM_Get_DevNode_Registry_PropertyW(adapter, 1, out var type, name, ref bytes, 0) == 0 && type == 1 &&
            bytes is >= 2 and <= 256 && new string(name, 0, (int)bytes / 2).TrimEnd('\0').Equals("GameViewer Virtual Display Adapter", StringComparison.OrdinalIgnoreCase);
    }

    // Only used for a verified remote adapter. Inactive panels aren't in
    // QDC_ONLY_ACTIVE_PATHS. Multiple routes to the same target count once.
    internal static string? UniqueInternalPanel()
    {
        const uint all = 1;
        for (int attempt = 0; attempt < 3; attempt++)
        {
            if (GetDisplayConfigBufferSizes(all, out uint count, out uint modes) != 0 ||
                count is 0 or > 4096 || modes > 8192) return null;
            var paths = new Path[count];
            int result = QueryDisplayConfig(all, ref count, paths, ref modes, new Mode[modes], IntPtr.Zero);
            if (result == 122) continue;
            if (result != 0) return null;
            var panels = paths.Take((int)count).Where(p => p.Technology is 0x80000000 or 6 or 11 or 13)
                .DistinctBy(p => (p.TargetAdapter.Low, p.TargetAdapter.High, p.TargetId)).Take(2).ToArray();
            if (panels.Length != 1) return null;
            var p = panels[0];
            var target = new TargetName { Header = new() { Type = 2, Size = (uint)Marshal.SizeOf<TargetName>(), Adapter = p.TargetAdapter, Id = p.TargetId } };
            if (GetTarget(ref target) == 0 && target.DevicePath.StartsWith(@"\\?\DISPLAY#", StringComparison.OrdinalIgnoreCase))
                return target.DevicePath;
            break;
        }
        return null;
    }

    private static readonly object Gate = new();
    private static (string? Output, string? Panel, long Until) recent;
    internal static string? RemotePanel(string id)
    {
        lock (Gate)
        {
            long now = Environment.TickCount64;
            if (id == recent.Output && now < recent.Until) return recent.Panel;
            var panel = IsRemoteOutput(id) ? UniqueInternalPanel() : null;
            recent = (id, panel, now + 30000);
            return panel;
        }
    }

    internal static string? InternalPanel(string gdiName)
    {
        const uint active = 2;
        for (int attempt = 0; attempt < 3; attempt++)
        {
            if (GetDisplayConfigBufferSizes(active, out uint count, out uint modes) != 0 ||
                count is < 2 or > 128 || modes > 512) return null;
            var paths = new Path[count];
            int result = QueryDisplayConfig(active, ref count, paths, ref modes, new Mode[modes], IntPtr.Zero);
            if (result == 122) continue; // topology changed while sizing
            if (result != 0) return null;
            foreach (var group in paths.Take((int)count).GroupBy(p => (p.SourceAdapter.Low, p.SourceAdapter.High, p.SourceId)))
            {
                if (group.Count() < 2) continue;
                var panels = group.Where(p => p.Technology is 0x80000000 or 6 or 11 or 13).ToArray();
                if (panels.Length != 1) continue;
                var p = panels[0];
                var source = new SourceName { Header = new() { Type = 1, Size = (uint)Marshal.SizeOf<SourceName>(), Adapter = p.SourceAdapter, Id = p.SourceId } };
                if (GetSource(ref source) != 0 || !string.Equals(source.Name, gdiName, StringComparison.OrdinalIgnoreCase)) continue;
                var target = new TargetName { Header = new() { Type = 2, Size = (uint)Marshal.SizeOf<TargetName>(), Adapter = p.TargetAdapter, Id = p.TargetId } };
                if (GetTarget(ref target) == 0 && !string.IsNullOrWhiteSpace(target.DevicePath)) return target.DevicePath;
            }
            break;
        }
        return null;
    }
}
