using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;

namespace MagicCommunity;

public sealed partial class CommunitySettingsWindow
{
    private Action? refreshLiquidGlassControls;
    private FrameworkElement LiquidGlassControl()
    {
        var glass = preferences.LiquidGlass;
        var panel = new StackPanel
        {
            HorizontalAlignment = HorizontalAlignment.Stretch,
            IsEnabled = LiquidGlassPreferences.Available,
            Opacity = LiquidGlassPreferences.Available ? 1 : .65
        };
        AutomationProperties.SetAutomationId(panel, "settings-translucency-liquid-glass");
        var row = new Grid { MinHeight = 46 };
        var labels = new StackPanel { VerticalAlignment = VerticalAlignment.Center, Margin = new(0, 9, 14, 9) };
        row.ColumnDefinitions.Add(new() { Width = new GridLength(1, GridUnitType.Star) });
        row.ColumnDefinitions.Add(new() { Width = GridLength.Auto });
        labels.Children.Add(Text("液态玻璃", SettingsType.Body));
        var toggle = Toggle(glass.Enabled, null);
        AutomationProperties.SetName(toggle, "液态玻璃");
        AutomationProperties.SetAutomationId(toggle, "settings-liquid-glass-enabled");
        var hint = Text("", SettingsType.Caption, muted);
        hint.Margin = new(0, 4, 0, 0);
        AutomationProperties.SetAutomationId(hint, "settings-liquid-glass-status");
        labels.Children.Add(hint); row.Children.Add(labels);
        Grid.SetColumn(toggle, 1); row.Children.Add(toggle); panel.Children.Add(row);
        var controls = new List<FrameworkElement>();
        void Parameter(string label, string id, double min, double max, double current,
            Func<double, string> display, Action<double> update, bool discrete = false)
        {
            var control = SavedSlider("settings-liquid-glass-" + id, "液态玻璃" + label, min, max, current,
                50, display, update, enabled: true, discrete: discrete);
            Row(panel, label, control: control);
            controls.Add(control);
        }
        Parameter("折射强度", "refraction", 0, 100, glass.Refraction, value => $"{value:0}%",
            value => glass.Refraction = (int)value, true);
        Parameter("边缘宽度", "edge-width", 1, 40, glass.EdgeWidth, value => $"{value:0.#} DIP",
            value => glass.EdgeWidth = Math.Round(value, 1));
        Parameter("模糊", "blur", 0, 40, glass.Blur, value => $"{value:0.#} DIP",
            value => glass.Blur = Math.Round(value, 1));
        Parameter("高光强度", "highlight", 0, 100, glass.Highlight, value => $"{value:0}%",
            value => glass.Highlight = (int)value, true);
        void Refresh()
        {
            foreach (var control in controls) control.IsEnabled = glass.Enabled && !controller.Store.ReadOnly;
            hint.Text = !LiquidGlassPreferences.Available ? "本版本暂时关闭，已保留调节参数" :
                !glass.Enabled ? "用于中／高通透，关闭后保留参数" :
                preferences.Translucency == SurfaceTranslucency.Low ?
                "低通透保持不透明，请调至中／高通透" :
                "节电、高对比度或远程会话时自动降级";
        }
        toggle.Click += (_, _) =>
        {
            if (!toggle.IsEnabled) { toggle.IsChecked = glass.Enabled; return; }
            bool previous = glass.Enabled;
            try
            {
                savingToggle = true;
                glass.Enabled = toggle.IsChecked == true;
                preferences.SaveAppearance(controller);
            }
            catch (Exception error)
            {
                glass.Enabled = previous; toggle.IsChecked = previous;
                MessageBox.Show(this, error.Message, "设置未保存");
            }
            finally { savingToggle = false; Refresh(); }
        };
        refreshLiquidGlassControls = Refresh; Refresh();
        return panel;
    }
}
