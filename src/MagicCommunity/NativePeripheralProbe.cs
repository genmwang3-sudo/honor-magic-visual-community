using System.Runtime.InteropServices;
using System.Text;
using Microsoft.Win32.SafeHandles;

namespace MagicCommunity;

// 只读诊断探测：普通用户权限、无驱动、无全盘扫描、无测速。
//  - 外置盘：GUID_DEVINTERFACE_DISK 的符号链接 → 沿 PnP 父链找到第一个非复合 USB 设备节点
//    → 其父节点（hub）与 DEVPKEY/SPDRP_ADDRESS 端口号 → 对 hub 发 IOCTL 读当前链路。
//  - 供电：GUID_DEVICE_BATTERY 逐个电池句柄发 IOCTL_BATTERY_QUERY_* 读 PowerState/Rate，
//    再用 GetSystemPowerStatus 读 AC 在线与电量百分比。
//
// 参考的公开接口约定（未复制其源码）：
//  - Microsoft Windows Driver Samples usbview enum.c（MS-PL）：hub IOCTL 调用顺序与结构布局
//  - HowdyMoto/UsbAtlas UsbScanner.cs（MIT）：子链路速率解码公式与合法性范围
//  - Microsoft batclass.h / IOCTL_BATTERY_*（Windows SDK）：电池状态与相对单位语义
internal static class NativePeripheralProbe
{
    internal static readonly Guid DiskInterface = new("53f56307-b6bf-11d0-94f2-00a0c91efb8b");
    private static readonly Guid UsbHubInterface = new("f18a0e88-c30c-11d0-8815-00a0c906bed8");
    private static readonly Guid BatteryInterface = new("72631e54-78a4-11d0-bcf7-00aa00b7b32a");

    private const uint CmLocateDevNodeNormal = 0x0;
    private const uint SpdrpAddress = 0x1C;

    // 外置盘探测：一次调用完成解析与读数。失败需要重试时返回 Reading.State=Retry；
    // 确认不是 USB 挂载的盘时返回 NotUsb（调用方不提示）。
    internal static DiskProbeResult ProbeDisk(string link)
    {
        if (!TryResolveUsbPort(link, out string physical, out string hubPath, out int port, out bool notUsb))
            return new DiskProbeResult(notUsb ? UsbLinkReading.NotUsb : UsbLinkReading.Retry, physical);
        if (physical.Length == 0 || hubPath.Length == 0 || port <= 0)
            return new DiskProbeResult(UsbLinkReading.Retry, physical);
        var reading = ReadPortLink(hubPath, port);
        return new DiskProbeResult(reading, physical);
    }

    // CR_NO_SUCH_DEVNODE. Access errors and unknown status do not prove removal.
    internal static bool Detached(string physical)=>CmLocateDevNodeW(out _,physical,CmLocateDevNodeNormal)==0x0D;

    // Enumeration is used only for startup/resume comparison. No volume contents are read.
    internal static Dictionary<string,string>? Baseline()
    {
        var links=Interfaces(DiskInterface,null);
        if(links is null)return null;
        var result=new Dictionary<string,string>(StringComparer.OrdinalIgnoreCase);
        foreach(string link in links){
            TryResolveUsbPort(link,out var key,out _,out _,out _,true);
            result[link]=key;
        }
        return result;
    }

    private static bool TryResolveUsbPort(string link, out string physical, out string hubPath, out int port, out bool notUsb,bool identityOnly=false)
    {
        physical = ""; hubPath = ""; port = 0; notUsb = false;
        string instance = InstanceFromInterface(link);
        if (instance.Length == 0 || CmLocateDevNodeW(out uint node, instance, CmLocateDevNodeNormal) != 0) return false;
        uint current = node;
        for (int depth = 0; depth < 24; depth++)
        {
            string id = DeviceId(current);
            if (id.Length == 0) return false;
            if (IsUsbDeviceNode(id))
            {
                physical = id;
                if(identityOnly)return true;
                if (CmGetParent(out uint hubNode, current, 0) != 0) return false;
                string hubId = DeviceId(hubNode);
                if (hubId.Length == 0) return false;
                hubPath = FirstInterface(UsbHubInterface, hubId);
                // 端口号（SPDRP_ADDRESS）挂在 USB 设备节点上，不是父 hub 节点上。
                port = ReadAddress(id);
                return hubPath.Length > 0 && port > 0;
            }
            // 磁盘节点或 USB 复合设备接口：继续向上找真正的 USB 设备节点。
            bool storageChain = id.StartsWith(@"USB\", StringComparison.OrdinalIgnoreCase) ||
                                id.StartsWith(@"USBSTOR\", StringComparison.OrdinalIgnoreCase) ||
                                id.StartsWith(@"SCSI\", StringComparison.OrdinalIgnoreCase) ||
                                id.StartsWith(@"STORAGE\", StringComparison.OrdinalIgnoreCase);
            // 走到 PCI/ACPI/ROOT 等非 USB 节点即确认不是 USB 挂载的盘（内置盘等），不提示。
            if (!storageChain) { notUsb = depth > 0; return false; }
            if (CmGetParent(out uint parent, current, 0) != 0) return false;
            current = parent;
        }
        notUsb = true;
        return false;
    }

    private static bool IsUsbDeviceNode(string instance) =>
        instance.StartsWith(@"USB\VID_", StringComparison.OrdinalIgnoreCase) &&
        !instance.Contains("&MI_", StringComparison.OrdinalIgnoreCase) &&
        instance.Count(c => c == '\\') >= 2;

    internal static string InstanceFromInterface(string link)
    {
        string value = link;
        foreach (string prefix in new[] { @"\\?\", @"\??\", @"\GLOBAL??\" })
            if (value.StartsWith(prefix, StringComparison.OrdinalIgnoreCase)) { value = value[prefix.Length..]; break; }
        string[] parts = value.Split('#');
        var builder = new StringBuilder();
        foreach (string part in parts)
        {
            if (part.Length == 0) continue;
            if (part.StartsWith('{')) break;
            if (builder.Length > 0) builder.Append('\\');
            builder.Append(part);
        }
        return builder.Length > 0 ? builder.ToString() : (link.StartsWith("{") ? "" : link);
    }

    // ---------- USB hub 端口读取 ----------

    private static UsbLinkReading ReadPortLink(string hubPath, int port)
    {
        using SafeFileHandle hub = OpenDevice(hubPath, 0, 3);
        if (hub.IsInvalid) return UsbLinkReading.Retry;

        // IOCTL_USB_GET_NODE_CONNECTION_INFORMATION_EX (0x220448)
        byte[] connection = new byte[4096];
        PutInt(connection, 0, port);
        if (!DeviceIoControl(hub, Ioctl(274), connection, connection.Length, connection, connection.Length, out int returned, IntPtr.Zero) ||
            returned < 35)
            return UsbLinkReading.Retry;
        if(BitConverter.ToInt32(connection,0)!=port)return UsbLinkReading.Retry;
        int status = BitConverter.ToInt32(connection, 31);
        if (status == 0) return UsbLinkReading.Retry;                 // 空端口：设备可能刚接入
        if (status is 9 or 10) return UsbLinkReading.Retry;           // Enumerating / Resetting
        if (status != 1) return UsbLinkReading.Message(UsbProbeState.Unavailable, NativePeripheralRules.UnavailableText);
        bool descriptorReady = connection[4] == 18 && connection[5] == 1;
        if (!descriptorReady) return UsbLinkReading.Retry;

        byte speed = connection[23];
        bool hasV2 = false; uint flags = 0;
        // IOCTL_USB_GET_NODE_CONNECTION_INFORMATION_EX_V2 (0x22045C)
        byte[] v2 = new byte[16];
        PutInt(v2, 0, port); PutInt(v2, 4, 16); PutInt(v2, 8, 7);
        if (DeviceIoControl(hub, Ioctl(279), v2, v2.Length, v2, v2.Length, out int v2Returned, IntPtr.Zero) && v2Returned >= 16 &&
            BitConverter.ToInt32(v2,0)==port && BitConverter.ToInt32(v2,4)>=16)
        {
            hasV2 = true;
            flags = BitConverter.ToUInt32(v2, 12);
        }

        bool hasSublink = false, sublinkValid = false;
        double mbps = 0; int lanes = 0;
        // 子链路查询只在 V2 明确报告「正运行在 SuperSpeedPlus 或更高」时发起；
        // 这 4 位掩码的位定义与 usbview/usb.h 一致，不能拿 bit3（具备能力）当运行速率。
        if (hasV2 && (flags & NativePeripheralRules.FlagOperatingSuperSpeedPlus) != 0)
        {
            // IOCTL_USB_GET_NODE_CONNECTION_INFORMATION_EX_V2 的 SuperSpeedPlus 扩展 (0x220484)
            byte[] plus = new byte[24];
            PutInt(plus, 0, port); PutInt(plus, 4, 24);
            if (DeviceIoControl(hub, Ioctl(289), plus, plus.Length, plus, plus.Length, out int plusReturned, IntPtr.Zero) && plusReturned >= 24 &&
                BitConverter.ToInt32(plus,0)==port && BitConverter.ToInt32(plus,4)>=24)
            {
                hasSublink = true;
                var (rxMbps, rxLanes) = DecodeSublink(plus, 8);
                var (txMbps, txLanes) = DecodeSublink(plus, 16);
                double link = Math.Min(rxMbps, txMbps);
                int linkLanes = Math.Min(rxLanes, txLanes);
                if (rxMbps==txMbps && rxLanes==txLanes && (link is 10000 or 20000) && (linkLanes is 1 or 2))
                {
                    sublinkValid = true; mbps = link; lanes = linkLanes;
                }
            }
        }
        var sample = new UsbPortSample(speed, hasV2, flags, hasSublink, sublinkValid, mbps, lanes);
        return NativePeripheralRules.Interpret(sample);
    }

    // SublinkSpeedAttr: 位 16-31 为尾数，位 4-5 为指数，通道数为存储值 +1。
    internal static (double Mbps, int Lanes) DecodeSublink(byte[] buffer, int offset)
    {
        uint speed = BitConverter.ToUInt32(buffer, offset);
        uint encodedLanes=BitConverter.ToUInt32(buffer, offset + 4);
        if(encodedLanes>3)return (0,0);
        int lanes = (int)encodedLanes + 1;
        int exponent = (int)((speed >> 4) & 3);
        double perLaneMbps = (speed >> 16) * Math.Pow(1000, exponent) / 1e6;
        return (perLaneMbps * lanes, lanes);
    }

    // ---------- 电池读取 ----------

    internal static bool? Online()=>GetSystemPowerStatus(out var status)&&status.ACLineStatus<=1?status.ACLineStatus==1:null;

    internal static BatterySample ReadBattery()
    {
        if(!GetSystemPowerStatus(out SystemPowerStatus power)||power.ACLineStatus!=1)return default;

        int percent = power.BatteryLifePercent <= 100 ? power.BatteryLifePercent : -1;
        bool flagPresent = (power.BatteryFlag & 0x80) == 0 && power.BatteryFlag != 0xFF;

        bool complete=true;
        bool anyBattery = false, charging = false, discharging = false;
        bool anyChargingWithRate = false, allChargingKnown = true, relative = false;
        long rateSum = 0;
        foreach (string path in Interfaces(BatteryInterface, null)??[])
        {
            using SafeFileHandle handle = OpenBattery(path);
            if (handle.IsInvalid) {complete=false; continue;}
            // IOCTL_BATTERY_QUERY_TAG 0x294040 / QUERY_INFORMATION 0x294044 / QUERY_STATUS 0x29404C
            byte[] input = new byte[24], output = new byte[64];
            if (!DeviceIoControl(handle, 0x294040, input, 4, output, 4, out int tagReturned, IntPtr.Zero) || tagReturned < 4) {complete=false;continue;}
            uint tag = BitConverter.ToUInt32(output, 0);

            // BatteryInformation（level 0）拿 Capabilities：BATTERY_CAPACITY_RELATIVE = 0x40000000。
            Array.Clear(input); PutInt(input, 0, unchecked((int)tag)); PutInt(input, 4, 0); PutInt(input, 8, 0);
            bool infoOk = DeviceIoControl(handle, 0x294044, input, 12, output, 36, out int infoReturned, IntPtr.Zero) && infoReturned >= 36;
            uint capabilities = infoOk ? BitConverter.ToUInt32(output, 0) : 0;
            if(!infoOk||tag==0){complete=false;continue;}
            if((capabilities&0x80000000u)==0)continue; // exclude peripheral batteries
            bool infoRelative = (capabilities & 0x40000000) != 0;

            // BATTERY_WAIT_STATUS{ BatteryTag, Timeout, PowerState, LowCapacity, HighCapacity } → BATTERY_STATUS
            Array.Clear(input); PutInt(input, 0, unchecked((int)tag));
            if (!DeviceIoControl(handle, 0x29404C, input, 20, output, 16, out int statusReturned, IntPtr.Zero) || statusReturned < 16) {complete=false;continue;}
            uint powerState = BitConverter.ToUInt32(output, 0);
            int rate = BitConverter.ToInt32(output, 12);
            if((powerState&1)==0)complete=false;
            bool cellCharging = (powerState & 0x4) != 0;    // BATTERY_CHARGING
            bool cellDischarging = (powerState & 0x2) != 0; // BATTERY_DISCHARGING
            anyBattery = true;
            charging |= cellCharging;
            discharging |= cellDischarging;
            if (!cellCharging) continue;
            relative |= infoRelative;
            // 0x80000000 = BATTERY_UNKNOWN_RATE；正数才表示充电。
            bool known = (uint)rate != 0x80000000u && rate > 0 && !infoRelative;
            if (known) { rateSum += rate; anyChargingWithRate = true; }
            else allChargingKnown = false;
        }

        if(!anyBattery&&flagPresent&&(power.BatteryFlag&8)!=0)charging=true;
        bool present = anyBattery || flagPresent;
        bool rateValid = complete && !discharging && rateSum<=int.MaxValue && charging && allChargingKnown && anyChargingWithRate;
        int milliwatts = (int)Math.Clamp(rateSum, 0, int.MaxValue);
        return new BatterySample(true, present, charging, discharging, rateValid, relative && charging, milliwatts, percent);
    }

    // ---------- PnP / 接口辅助 ----------

    private static string DeviceId(uint devNode)
    {
        char[] buffer = new char[1024];
        return CmGetDeviceIdW(devNode, buffer, (uint)buffer.Length, 0) == 0 ? new string(buffer).TrimEnd('\0') : "";
    }

    private static int ReadAddress(string instanceId)
    {
        IntPtr set = SetupDiCreateDeviceInfoList(IntPtr.Zero, IntPtr.Zero);
        if (set == new IntPtr(-1)) return 0;
        try
        {
            var data = new SpDevinfoData { cbSize = (uint)Marshal.SizeOf<SpDevinfoData>() };
            if (!SetupDiOpenDeviceInfoW(set, instanceId, IntPtr.Zero, 0, ref data)) return 0;
            byte[] buffer = new byte[4];
            if (!SetupDiGetDeviceRegistryPropertyW(set, ref data, SpdrpAddress, out uint type, buffer, 4, out uint required))
                return 0;
            return type == 4 && required == 4 ? (int)BitConverter.ToUInt32(buffer, 0) : 0;
        }
        finally { SetupDiDestroyDeviceInfoList(set); }
    }

    private static string FirstInterface(Guid classGuid, string? deviceId)
    {
        string[] list = Interfaces(classGuid, deviceId)??[];
        return list.Length > 0 ? list[0] : "";
    }

    private static string[]? Interfaces(Guid classGuid, string? deviceId)
    {
        if (CmGetDeviceInterfaceListSizeW(out uint length, ref classGuid, deviceId, 0) != 0 || length is 0 or >1048576) return null;
        char[] buffer = new char[length];
        if (CmGetDeviceInterfaceListW(ref classGuid, deviceId, buffer, length, 0) != 0) return null;
        return new string(buffer).Split('\0', StringSplitOptions.RemoveEmptyEntries);
    }

    private static SafeFileHandle OpenDevice(string path, uint access, uint share)
    {
        string name = path.StartsWith(@"\\?\", StringComparison.Ordinal) || path.StartsWith(@"\\.\", StringComparison.Ordinal)
            ? path : @"\\.\" + path;
        return CreateFileW(name, access, share, IntPtr.Zero, 3, 0, IntPtr.Zero);
    }

    private static SafeFileHandle OpenBattery(string path) =>
        CreateFileW(path, 0x80000000u, 3, IntPtr.Zero, 3, 0, IntPtr.Zero);

    private static uint Ioctl(int function) => (uint)((0x22 << 16) | (function << 2));
    private static void PutInt(byte[] buffer, int offset, int value) => BitConverter.GetBytes(value).CopyTo(buffer, offset);

    // ---------- P/Invoke ----------

    internal readonly record struct DiskProbeResult(UsbLinkReading Reading, string PhysicalKey);

    [StructLayout(LayoutKind.Sequential)]
    private struct SystemPowerStatus
    {
        public byte ACLineStatus;
        public byte BatteryFlag;
        public byte BatteryLifePercent;
        public byte SystemStatusFlag;
        public uint BatteryLifeTime;
        public uint BatteryFullLifeTime;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct SpDevinfoData
    {
        public uint cbSize;
        public Guid ClassGuid;
        public uint DevInst;
        public IntPtr Reserved;
    }

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern SafeFileHandle CreateFileW(string name, uint access, uint share, IntPtr security, uint creation, uint flags, IntPtr template);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool DeviceIoControl(SafeFileHandle device, uint code, byte[] input, int inputSize, byte[] output, int outputSize, out int returned, IntPtr overlapped);

    [DllImport("kernel32.dll")]
    private static extern bool GetSystemPowerStatus(out SystemPowerStatus status);

    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode, EntryPoint = "CM_Locate_DevNodeW")]
    private static extern uint CmLocateDevNodeW(out uint devNode, string deviceId, uint flags);

    [DllImport("cfgmgr32.dll", EntryPoint = "CM_Get_Parent")]
    private static extern uint CmGetParent(out uint parent, uint devNode, uint flags);

    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode, EntryPoint = "CM_Get_Device_IDW")]
    private static extern uint CmGetDeviceIdW(uint devNode, [Out] char[] buffer, uint length, uint flags);

    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode, EntryPoint = "CM_Get_Device_Interface_List_SizeW")]
    private static extern uint CmGetDeviceInterfaceListSizeW(out uint length, ref Guid classGuid, string? deviceId, uint flags);

    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode, EntryPoint = "CM_Get_Device_Interface_ListW")]
    private static extern uint CmGetDeviceInterfaceListW(ref Guid classGuid, string? deviceId, [Out] char[] buffer, uint length, uint flags);

    [DllImport("setupapi.dll", SetLastError = true)]
    private static extern IntPtr SetupDiCreateDeviceInfoList(IntPtr classGuid, IntPtr hwndParent);

    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true, EntryPoint = "SetupDiOpenDeviceInfoW")]
    private static extern bool SetupDiOpenDeviceInfoW(IntPtr set, string instanceId, IntPtr hwndParent, uint flags, ref SpDevinfoData data);

    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true, EntryPoint = "SetupDiGetDeviceRegistryPropertyW")]
    private static extern bool SetupDiGetDeviceRegistryPropertyW(IntPtr set, ref SpDevinfoData data, uint property, out uint type, byte[] buffer, uint size, out uint required);

    [DllImport("setupapi.dll", SetLastError = true)]
    private static extern bool SetupDiDestroyDeviceInfoList(IntPtr set);
}
