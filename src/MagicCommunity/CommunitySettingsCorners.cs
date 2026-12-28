using System.Windows;

namespace MagicCommunity;

public sealed partial class CommunitySettingsWindow
{
    private FrameworkElement CornerSmoothingControl()
    {
        var control=SavedSlider("settings-corner-smoothing", "圆角平滑程度", 0, 100, preferences.CornerSmoothing * 100, 76,
            value => value == 0 ? "标准圆弧" : $"{value:0}%",
            value => preferences.CornerSmoothing = value / 100);
        if(!NativeContinuousCorners.PathsSupported){control.IsEnabled=false;control.ToolTip="Windows 11 可用；保留已保存的平滑程度，当前系统使用标准圆弧。";}
        return control;
    }

    private FrameworkElement DesktopCornerRadiusControl() =>
        SavedSlider("settings-desktop-corner-radius", "桌面圆角大小", 0, 64, preferences.DesktopCornerRadius, 76,
            value => value == 0 ? "跟随全局" : $"{value:0} DIP",
            value => preferences.DesktopCornerRadius = value);
}
