using System.IO;

namespace MagicCommunity;

// The renderer and executor both negotiate one effect from the original source
// offer. Explicit modifiers never silently fall back to a different operation.
internal static class DesktopDropEffects
{
    internal const uint Copy=1,Move=2;
    internal static uint Select(bool control,bool shift,int allowed,uint preferred)
    {
        if(allowed is <1 or >3||preferred is not (Copy or Move))
            throw new InvalidDataException("来源未提供有效的复制或移动权限。");
        if(control&&shift)throw new LayoutEditException("此目标不支持创建快捷方式，请松开 Ctrl 或 Shift。");
        uint wanted=shift?Move:control?Copy:preferred;
        if((allowed&wanted)!=0)return wanted;
        if(control||shift)throw new LayoutEditException("来源不允许此次复制或移动，原位置已保留。");
        return (allowed&Copy)!=0?Copy:Move;
    }
}