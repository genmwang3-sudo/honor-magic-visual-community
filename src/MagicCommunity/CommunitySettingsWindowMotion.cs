using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;

namespace MagicCommunity;

public sealed partial class CommunitySettingsWindow
{
    private void RenderMotion()
    {
        var windows = Group("窗口", "app-window");
        var motion = preferences.WindowMotion;
        Row(windows, "窗口动画", subtitle: "控制社区版窗口过渡和界面动效",
            control: Toggle(preferences.WindowAnimations, value => preferences.WindowAnimations = value, rebuild: true));
        Row(windows, "最小化", subtitle: "窗口收向 Dock 上对应的应用图标",
            control: MotionChoice("minimize", "最小化效果", WindowMotionPreferences.MinimizeEffects.Select(effect => (effect.Id, effect.Label)),
                () => motion.Minimize, value => motion.Minimize = value));
        Row(windows, "还原已最小化窗口", subtitle: "从 Dock 唤出时，窗口从对应的图标展开",
            control: MotionChoice("restore", "窗口还原效果", WindowMotionPreferences.RestoreEffects.Select(effect => (effect.Id, effect.Label)),
                () => motion.Restore, value => motion.Restore = value));
        Row(windows, "播放速度", subtitle: "1× 按所选动效的原始时长播放",
            control: PlaybackSpeedControl(motion));

        var desktop = Group("桌面", "monitor");
        Row(desktop, "大文件夹动效", control: Toggle(preferences.FolderAnimations, value => preferences.FolderAnimations = value));
        Row(Group("Dock", "panel-bottom"), "Dock 消散动画", subtitle: "自动隐藏时原地消散，跟随窗口动画及节电设置",
            control: Toggle(preferences.DockDissolve, value => preferences.DockDissolve = value));
    }

    private FrameworkElement TranslucencyControl()
    {
        var options = new[] { "低", "中", "高" };
        return SavedSlider("settings-translucency", "通透程度", 0, options.Length - 1,
            (int)preferences.Translucency, 30, step => options[(int)step],
            step =>
            {
                preferences.Translucency = (SurfaceTranslucency)(int)step;
                ApplyMaterial();
                refreshLiquidGlassControls?.Invoke();
            }, discrete: true);
    }

    private FrameworkElement ToolbarHideDelayControl()
    {
        var options = new[] { (ToolbarHideDelay.Fast, "快速收起"), (ToolbarHideDelay.Default, "默认"), (ToolbarHideDelay.Delayed, "延时收起") };
        return SavedSlider("settings-toolbar-hide-delay", "收起时长", 0, options.Length - 1,
            Array.FindIndex(options, option => option.Item1 == preferences.ToolbarAutoHideDelay), 76,
            step => options[(int)step].Item2, step => preferences.ToolbarAutoHideDelay = options[(int)step].Item1,
            discrete: true);
    }

    private FrameworkElement PlaybackSpeedControl(WindowMotionPreferences motion)
    {
        var speeds = WindowMotionPreferences.PlaybackSpeeds.ToArray();
        return SavedSlider("settings-motion-speed", "窗口过渡播放速度", 0, speeds.Length - 1,
            Array.IndexOf(speeds, motion.PlaybackPercent), 38,
            step => (speeds[(int)step] / 100d).ToString("0.##", System.Globalization.CultureInfo.InvariantCulture) + "×",
            step => motion.PlaybackPercent = speeds[(int)step], enabled: preferences.WindowAnimations, discrete: true);
    }

    private Button MotionChoice<T>(string id, string label, IEnumerable<(T Value, string Label)> choices, Func<T> current, Action<T> select)
        where T : notnull => SettingsChoice("settings-motion-" + id, label, choices, current, select, preferences.WindowAnimations);

    private Button SettingsChoice<T>(string id, string label, IEnumerable<(T Value, string Label)> choices, Func<T> current,
        Action<T> select, bool enabled = true) where T : notnull
    {
        var options = choices.ToArray();
        var compare = EqualityComparer<T>.Default;
        var button = PositionButton("");
        button.MinWidth = 130;
        button.IsEnabled = enabled && !controller.Store.ReadOnly;
        AutomationProperties.SetAutomationId(button, id);

        void Refresh()
        {
            string selection = options.First(choice => compare.Equals(choice.Value, current())).Label;
            var content = new DockPanel();
            var arrow = CommunityLucideIcon.Create("chevron-down", muted);
            arrow.Margin = new(8, 0, 0, 0);
            DockPanel.SetDock(arrow, Dock.Right);
            content.Children.Add(arrow);
            content.Children.Add(Text(selection, SettingsType.Body));
            button.HorizontalContentAlignment = HorizontalAlignment.Stretch;
            button.Content = content;
            AutomationProperties.SetName(button, label + " · " + selection);
        }
        button.Click += (_, _) =>
        {
            var menu = new ContextMenu
            {
                Background = popupSurface,
                Foreground = ink,
                FontFamily = FontFamily,
                FontSize = SettingsType.Body,
                PlacementTarget = button,
                Placement = PlacementMode.Bottom,
                MinWidth = button.ActualWidth
            };
            foreach (var (value, name) in options)
            {
                var item = new MenuItem
                {
                    Header = name, IsCheckable = true, IsChecked = compare.Equals(value, current()),
                    Foreground = ink, Background = popupSurface
                };
                item.Click += (_, _) =>
                {
                    T previous = current();
                    if (compare.Equals(previous, value)) return;
                    try
                    {
                        savingToggle = true;
                        select(value);
                        preferences.SaveAppearance(controller);
                    }
                    catch (Exception error)
                    {
                        select(previous);
                        MessageBox.Show(this, error.Message, "设置未保存");
                    }
                    finally { savingToggle = false; }
                    Refresh();
                };
                menu.Items.Add(item);
            }
            menu.IsOpen = true;
        };
        Refresh();
        return button;
    }
}
