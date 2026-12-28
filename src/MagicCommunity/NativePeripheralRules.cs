using System.Globalization;

namespace MagicCommunity;

// USB 端口一次只读采样（由 NativePeripheralProbe 填充）。
// HasV2=false 时 Flags/子链路字段无意义，退化为只看 Speed 字节。
// SublinkMbps 是已乘通道数、已核对 RX/TX 一致的整条链路速率（SublinkLanes 为已确认的通道数）。
internal readonly record struct UsbPortSample(
    byte Speed, bool HasV2, uint Flags,
    bool HasSublink, bool SublinkValid, double SublinkMbps, int SublinkLanes);

// 电池一次只读采样（由 NativePeripheralProbe 聚合多块电池 + GetSystemPowerStatus）。
// RateValid=false 表示 BATTERY_UNKNOWN_RATE（0x80000000）或没有正在充电的电池提供读数；
// RateRelative=true 表示 BATTERY_CAPACITY_RELATIVE，此时 Rate 是任意单位/小时，不能换算 W。
internal readonly record struct BatterySample(
    bool AcOnline, bool BatteryPresent, bool Charging, bool Discharging,
    bool RateValid, bool RateRelative, int RateMilliwatts, int Percent);

internal enum UsbProbeState
{
    Reading,      // 有可显示的链路读数
    Unread,       // 运行在 SuperSpeedPlus，但子链路字段缺失/不可用
    Unavailable,  // 端口/速度字段异常，无法确认
    Retry,        // 设备尚未枚举稳定，短暂重试（仅探测层使用）
    NotUsb        // 不是 USB 挂载的盘（内置盘等），不提示
}

internal readonly record struct UsbLinkReading(UsbProbeState State, string Value, string Unit, string Text)
{
    internal static UsbLinkReading Reading(string value, string unit) => new(UsbProbeState.Reading, value, unit, "");
    internal static UsbLinkReading Message(UsbProbeState state, string text) => new(state, "", "", text);
    internal static readonly UsbLinkReading Retry = new(UsbProbeState.Retry, "", "", "");
    internal static readonly UsbLinkReading NotUsb = new(UsbProbeState.NotUsb, "", "", "");
}

internal static class NativePeripheralRules
{
    internal const string UnreadText = "USB 高速链路（具体速率未读取）";
    internal const string UnavailableText = "当前 USB 链路速率不可用";
    // USB_NODE_CONNECTION_INFORMATION_EX_V2 Flags：
    //   bit0 = 正运行在 SuperSpeed 或更高；bit2 = 正运行在 SuperSpeedPlus 或更高；
    //   bit3 = 具备 SuperSpeedPlus 能力（只说明能力，不能当成当前速率）。
    internal const uint FlagOperatingSuperSpeed = 0x1;
    internal const uint FlagOperatingSuperSpeedPlus = 0x4;
    internal const uint FlagCapableSuperSpeedPlus = 0x8;

    // 把「端口已连接且描述符已就绪」的采样翻译成读数或回退文案。
    // 绝不使用硬盘盒标称、BOS 标称或 bcdUSB 补数；只看 Windows 返回的当前链路。
    internal static UsbLinkReading Interpret(UsbPortSample sample)
    {
        if (sample.HasV2)
        {
            if ((sample.Flags & FlagOperatingSuperSpeedPlus) != 0)
            {
                if (sample.HasSublink && sample.SublinkValid && (sample.SublinkMbps is 10000 or 20000) && (sample.SublinkLanes is 1 or 2))
                    return UsbLinkReading.Reading(sample.SublinkMbps==10000?"10":"20","Gb/s");
                return UsbLinkReading.Message(UsbProbeState.Unread, UnreadText);
            }
            if ((sample.Flags & FlagOperatingSuperSpeed) != 0)
                return UsbLinkReading.Reading("5", "Gb/s");
        }
        return sample.Speed switch
        {
            0 => UsbLinkReading.Reading("1.5", "Mb/s"),
            1 => UsbLinkReading.Reading("12", "Mb/s"),
            2 => UsbLinkReading.Reading("480", "Mb/s"),
            3 => UsbLinkReading.Message(UsbProbeState.Unread, UnreadText),
            _ => UsbLinkReading.Message(UsbProbeState.Unavailable, UnavailableText)
        };
    }

    internal static string Power(BatterySample sample) => Power(sample, out _);

    internal static string Power(BatterySample sample, out string watts)
    {
        watts = "";
        if(!sample.AcOnline||!sample.BatteryPresent)return "使用外部电源供电";
        if(sample.Charging&&!sample.Discharging){
            if(sample.RateValid&&!sample.RateRelative&&sample.RateMilliwatts is >=100 and <=1000000){
                watts = (sample.RateMilliwatts/1000.0).ToString("0.#",CultureInfo.InvariantCulture);
                return "电池充电功率 "+watts+" W";
            }
            return "电池正在充电";
        }
        return sample.Percent==100&&!sample.Discharging?"电池已充满":"使用外部电源供电";
    }
}
