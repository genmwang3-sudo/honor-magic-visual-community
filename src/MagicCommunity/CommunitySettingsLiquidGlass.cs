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
        var body = new StackPanel();
        var presetRow = new WrapPanel { Margin = new(0, 6, 0, 8), HorizontalAlignment = HorizontalAlignment.Right };
        (string Label, int Refraction, double EdgeWidth, double Blur, int Highlight)[] presets =
        [
            ("柔和", 30, 14, 16, 38),
            ("均衡", 45, 18, 12, 55),
            ("通透", 65, 22, 6, 72)
        ];
        foreach (var preset in presets)
        {
            var presetButton = GlassButton(preset.Label, minWidth: 56);
            presetButton.Height = 26;
            presetButton.Padding = new(12, 0, 12, 0);
            presetButton.Margin = new(6, 0, 0, 0);
            presetButton.FontSize = SettingsType.Caption;
            presetButton.Click += (_, _) =>
            {
                if (controller.Store.ReadOnly) return;
                int prevRefraction = glass.Refraction, prevHighlight = glass.Highlight;
                double prevEdge = glass.EdgeWidth, prevBlur = glass.Blur;
                try
                {
                    savingToggle = true;
                    glass.Refraction = preset.Refraction;
                    glass.EdgeWidth = preset.EdgeWidth;
                    glass.Blur = preset.Blur;
                    glass.Highlight = preset.Highlight;
                    preferences.SaveAppearance(controller);
                }
                catch (Exception error)
                {
                    glass.Refraction = prevRefraction; glass.EdgeWidth = prevEdge;
                    glass.Blur = prevBlur; glass.Highlight = prevHighlight;
                    MessageBox.Show(this, error.Message, "设置未保存");
                    return;
                }
                finally { savingToggle = false; }
                ApplyMaterial();
                RequestRender();
            };
            presetRow.Children.Add(presetButton);
            controls.Add(presetButton);
        }
        Row(body, "预设", control: presetRow);
        void Parameter(string label, string id, double min, double max, double current,
            Func<double, string> display, Action<double> update, bool discrete = false)
        {
            var control = SavedSlider("settings-liquid-glass-" + id, "液态玻璃" + label, min, max, current,
                50, display, update, enabled: true, discrete: discrete);
            Row(body, label, control: control);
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
        var reveal = new NativeSettingsMotion.Reveal(body, glass.Enabled);
        panel.Children.Add(reveal.Host);
        void Refresh()
        {
            foreach (var control in controls) control.IsEnabled = glass.Enabled && !controller.Store.ReadOnly;
            reveal.SetVisible(glass.Enabled, MotionAllowed);
            hint.Text = !LiquidGlassPreferences.Available ? "本版本暂时关闭，已保留调节参数" :
                !glass.Enabled ? "用于中／高通透，开启后立即生效" :
                preferences.Translucency == SurfaceTranslucency.Low ?
                "低通透保持不透明，请调至中／高通透" :
                "实时作用于顶栏、Dock、卡片与窗口，节电或高对比度时自动降级";
        }
        toggle.Click += (_, _) =>
        {
            if (!toggle.IsEnabled) { toggle.IsChecked = glass.Enabled; return; }
            bool previous = glass.Enabled;
            var previousTranslucency = preferences.Translucency;
            bool promoted = false;
            try
            {
                savingToggle = true;
                glass.Enabled = toggle.IsChecked == true;
                if (glass.Enabled && preferences.Translucency == SurfaceTranslucency.Low)
                {
                    preferences.Translucency = SurfaceTranslucency.High;
                    promoted = true;
                }
                preferences.SaveAppearance(controller);
            }
            catch (Exception error)
            {
                glass.Enabled = previous; toggle.IsChecked = previous;
                preferences.Translucency = previousTranslucency;
                MessageBox.Show(this, error.Message, "设置未保存");
            }
            finally { savingToggle = false; Refresh(); }
            if (promoted) { ApplyMaterial(); RequestRender(); }
        };
        refreshLiquidGlassControls = Refresh; Refresh();
        return panel;
    }
}
