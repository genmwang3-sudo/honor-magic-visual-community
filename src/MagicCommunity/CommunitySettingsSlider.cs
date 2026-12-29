using System.Diagnostics;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Markup;
using System.Windows.Media;
using System.Windows.Media.Animation;

namespace MagicCommunity;

internal sealed class SettingsSlider : Slider
{
    private const double RailHeight = 20;
    private const double ThumbRadius = 8.25;
    private const double RestTolerance = .0007;
    private static readonly Brush Shadow = Freeze(new SolidColorBrush(Color.FromArgb(42, 0, 0, 0)));
    private static readonly DependencyProperty AccentFillProperty = DependencyProperty.Register(
        "AccentFill", typeof(Brush), typeof(SettingsSlider),
        new FrameworkPropertyMetadata(Brushes.Transparent, (owner, _) => ((SettingsSlider)owner).PaintTrack()));
    private static readonly Brush FilledTick = Freeze(new SolidColorBrush(Color.FromArgb(164, 255, 255, 255)));
    private static readonly Brush EmptyTick = Freeze(new SolidColorBrush(Color.FromArgb(138, 120, 128, 140)));
    private static readonly ControlTemplate Appearance = (ControlTemplate)XamlReader.Parse("""
        <ControlTemplate xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"
                         xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml" TargetType="{x:Type Slider}">
          <Grid Background="Transparent">
            <Track x:Name="PART_Track" Minimum="{TemplateBinding Minimum}" Maximum="{TemplateBinding Maximum}"
                   Value="{TemplateBinding Value}" Orientation="Horizontal" Opacity="0" IsHitTestVisible="False">
              <Track.Thumb><Thumb Width="20" Height="20" Focusable="False" /></Track.Thumb>
            </Track>
          </Grid>
        </ControlTemplate>
        """);

    private readonly bool discrete;
    private readonly Func<bool> motionAllowed;
    private readonly DrawingGroup trackDrawing = new();
    private double position, target, velocity, thumbScale = 1;
    private long lastFrame, pulseStart, springStart;
    private double springPosition, springVelocity;
    private bool rendering, pressed, changedDuringPress, adjustingPointer;
    internal bool Pressed => pressed;
    internal event EventHandler? EditCompleted;

    static SettingsSlider()
    {
        ValueProperty.OverrideMetadata(typeof(SettingsSlider), new FrameworkPropertyMetadata(0d, null, (owner, value) =>
        {
            var slider = (SettingsSlider)owner;
            double requested = (double)value;
            if (slider.discrete) requested = Math.Round(requested, MidpointRounding.AwayFromZero);
            return Math.Clamp(requested, slider.Minimum, slider.Maximum);
        }));
    }

    internal SettingsSlider(Brush rail, bool dark, bool discrete, Func<bool> motionAllowed)
    {
        this.discrete = discrete;
        this.motionAllowed = motionAllowed;
        Background = rail;
        SetResourceReference(AccentFillProperty, NativeWpfTheme.AccentKey(dark));
        Template = Appearance;
        Height = 28;
        FocusVisualStyle = null;
        IsSnapToTickEnabled = discrete;
        IsMoveToPointEnabled = true;
        TickFrequency = SmallChange = 1;
        LargeChange = discrete ? 1 : 8;
        IsKeyboardFocusWithinChanged += (_, _) => PaintTrack();
        IsEnabledChanged += (_, _) =>
        {
            Opacity = IsEnabled ? 1 : .48;
            if (!IsEnabled) { EndPress(); Settle(); }
        };
        IsVisibleChanged += (_, _) => { if (!IsVisible) { EndPress(); Settle(); } };
        Unloaded += (_, _) => { EndPress(); Settle(); };
    }

    private static T Freeze<T>(T item) where T : Freezable
    {
        item.Freeze();
        return item;
    }

    internal static double Damped(double rate, double seconds) => 1 - Math.Exp(-rate * seconds);

    internal static double Magnetic(double raw, double step)
    {
        if (step <= 0) return raw;
        double nearest = Math.Round(raw / step, MidpointRounding.AwayFromZero) * step;
        double half = step / 2, delta = (raw - nearest) / half;
        return Math.Clamp(nearest + Math.CopySign(Math.Pow(Math.Abs(delta), 1.42) * half, delta), 0, 1);
    }

    private double Fraction(double value) =>
        Maximum > Minimum ? Math.Clamp((value - Minimum) / (Maximum - Minimum), 0, 1) : 0;
    private bool Animate => IsLoaded && IsVisible && IsEnabled && motionAllowed();

    protected override void OnValueChanged(double oldValue, double newValue)
    {
        if (pressed) changedDuringPress = true;
        if (!adjustingPointer)
        {
            SetTarget(Fraction(newValue));
            if (discrete && !pressed && Animate) Pulse();
        }
        base.OnValueChanged(oldValue, newValue);
    }

    protected override void OnPreviewMouseLeftButtonDown(MouseButtonEventArgs e)
    {
        if (!IsEnabled || ActualWidth <= RailHeight) return;
        Focus();
        pressed = CaptureMouse();
        springStart = 0;
        changedDuringPress = false;
        pulseStart = 0;
        ReadPointer(e.GetPosition(this).X);
        if (!pressed) EditCompleted?.Invoke(this, EventArgs.Empty);
        e.Handled = true;
    }

    protected override void OnPreviewMouseMove(MouseEventArgs e)
    {
        if (!pressed) return;
        ReadPointer(e.GetPosition(this).X);
        e.Handled = true;
    }

    protected override void OnPreviewMouseLeftButtonUp(MouseButtonEventArgs e)
    {
        if (!pressed) return;
        ReadPointer(e.GetPosition(this).X);
        EndPress();
        e.Handled = true;
    }

    protected override void OnLostMouseCapture(MouseEventArgs e)
    {
        base.OnLostMouseCapture(e);
        EndPress();
    }

    protected override void OnPreviewMouseWheel(MouseWheelEventArgs e)
    {
        if (!IsKeyboardFocusWithin || !IsEnabled) return;
        SetCurrentValue(ValueProperty, Math.Clamp(Value + Math.Sign(e.Delta) * SmallChange, Minimum, Maximum));
        e.Handled = true;
    }

    private void ReadPointer(double x)
    {
        if (ActualWidth <= RailHeight) return;
        double raw = Math.Clamp((x - RailHeight / 2) / (ActualWidth - RailHeight), 0, 1);
        double requested = Minimum + raw * (Maximum - Minimum);
        if (discrete) requested = Math.Round(requested, MidpointRounding.AwayFromZero);
        adjustingPointer = true;
        try { SetCurrentValue(ValueProperty, Math.Clamp(requested, Minimum, Maximum)); }
        finally { adjustingPointer = false; }
        SetTarget(discrete && pressed ? Magnetic(raw, 1 / Math.Max(1, Maximum - Minimum)) : Fraction(Value));
    }

    private void EndPress()
    {
        if (!pressed) return;
        pressed = false;
        if (IsMouseCaptured) ReleaseMouseCapture();
        SetTarget(Fraction(Value));
        if (discrete && changedDuringPress && Animate) Pulse();
        EditCompleted?.Invoke(this, EventArgs.Empty);
    }

    private void SetTarget(double fraction)
    {
        bool changed = target != fraction;
        target = fraction;
        if (!Animate) { Settle(); return; }
        if (discrete && !pressed && (changed || springStart == 0))
        {
            springPosition = position;
            springVelocity = velocity;
            springStart = Stopwatch.GetTimestamp();
        }
        StartFrames();
    }

    private void Pulse()
    {
        pulseStart = Stopwatch.GetTimestamp();
        StartFrames();
    }

    private void StartFrames()
    {
        if (rendering) return;
        rendering = true;
        lastFrame = Stopwatch.GetTimestamp();
        CompositionTarget.Rendering += Advance;
    }

    private void Advance(object? sender, EventArgs args)
    {
        if (!IsLoaded || !IsVisible || !IsEnabled) { Settle(); return; }
        long now = Stopwatch.GetTimestamp();
        double seconds = Math.Max(Stopwatch.GetElapsedTime(lastFrame, now).TotalSeconds, .0001);
        lastFrame = now;

        if (discrete && !pressed)
        {
            double elapsed = Stopwatch.GetElapsedTime(springStart, now).TotalSeconds;
            // Evaluate the same 380 / 24 spring against wall time. A delayed
            // frame must not make the thumb remain between two saved stops.
            if (elapsed >= .34)
            {
                Settle();
                return;
            }
            double frequency = Math.Sqrt(380 - 12 * 12), displacement = springPosition - target;
            double b = (springVelocity + 12 * displacement) / frequency;
            double sine = Math.Sin(frequency * elapsed), cosine = Math.Cos(frequency * elapsed);
            double decay = Math.Exp(-12 * elapsed), offset = displacement * cosine + b * sine;
            position = target + decay * offset;
            velocity = decay * (frequency * (b * cosine - displacement * sine) - 12 * offset);
        }
        else
        {
            double next = position + (target - position) * Damped(discrete ? 26 : pressed ? 18 : 11, seconds);
            velocity = (next - position) / seconds;
            position = next;
        }

        double scale = pressed ? .92 : 1;
        if (pulseStart != 0)
        {
            double elapsed = Stopwatch.GetElapsedTime(pulseStart, now).TotalMilliseconds;
            if (elapsed >= 280) pulseStart = 0;
            else
            {
                double phase = elapsed / 280;
                double eased = phase < .45 ? phase / .45 : (phase - .45) / .55;
                eased = 1 - Math.Pow(1 - eased, 3);
                scale = phase < .45 ? .92 + .15 * eased : 1.07 - .07 * eased;
            }
        }
        thumbScale += (scale - thumbScale) * Damped(28, seconds);
        if (Math.Abs(position - target) <= RestTolerance && Math.Abs(velocity) <= .016 &&
            Math.Abs(thumbScale - scale) <= .002 && pulseStart == 0)
        {
            Settle();
            return;
        }
        PaintTrack();
    }

    private void Settle()
    {
        if (rendering) CompositionTarget.Rendering -= Advance;
        rendering = false;
        pulseStart = springStart = 0;
        velocity = 0;
        position = target;
        thumbScale = pressed && Animate ? .92 : 1;
        PaintTrack();
    }

    protected override void OnRender(DrawingContext drawing)
    {
        base.OnRender(drawing);
        PaintTrack();
        drawing.DrawDrawing(trackDrawing);
    }

    private void PaintTrack()
    {
        // Updating a retained drawing leaves the settings row's layout alone.
        using var drawing = trackDrawing.Open();
        if (ActualWidth < RailHeight || ActualHeight < RailHeight) return;
        double radius = RailHeight / 2, width = ActualWidth - RailHeight;
        double y = ActualHeight / 2, x = radius + width * Math.Clamp(position, 0, 1);
        var bounds = new Rect(0, y - radius, ActualWidth, RailHeight);
        var accent = (Brush)GetValue(AccentFillProperty);
        drawing.DrawRoundedRectangle(Background, null, bounds, radius, radius);
        drawing.DrawRoundedRectangle(accent, null, new Rect(0, bounds.Y, x + radius, RailHeight), radius, radius);
        if (discrete && Maximum > Minimum && Maximum - Minimum <= 8)
        {
            for (int i = 0; i <= (int)(Maximum - Minimum); i++)
            {
                double tick = radius + width * i / (Maximum - Minimum);
                if (Math.Abs(tick - x) > radius)
                    drawing.DrawEllipse(tick < x ? FilledTick : EmptyTick, null, new Point(tick, y), 1.5, 1.5);
            }
        }
        double thumb = ThumbRadius * thumbScale;
        drawing.DrawEllipse(Shadow, null, new Point(x, y + .75), thumb + .3, thumb + .3);
        drawing.DrawEllipse(SystemParameters.HighContrast ? SystemColors.HighlightTextBrush : Brushes.White,
            null, new Point(x, y), thumb, thumb);
        if (IsKeyboardFocusWithin)
        {
            bounds.Inflate(1, 1);
            drawing.DrawRoundedRectangle(null, new Pen(accent, 1), bounds, radius + 1, radius + 1);
        }
    }
}

public sealed partial class CommunitySettingsWindow
{
    private FrameworkElement SavedSlider(string id, string name, double minimum, double maximum, double current,
        double labelWidth, Func<double, string> display, Action<double> update, bool enabled = true, bool discrete = false)
    {
        var panel = new StackPanel { Orientation = Orientation.Horizontal };
        var slider = new SettingsSlider(divider, dark, discrete, () => MotionAllowed)
        {
            Minimum = minimum,
            Maximum = maximum,
            Value = current,
            Width = 132,
            VerticalAlignment = VerticalAlignment.Center,
            IsEnabled = enabled && !controller.Store.ReadOnly
        };
        AutomationProperties.SetAutomationId(slider, id);
        TextBlock NewLabel() => new()
        {
            FontSize = SettingsType.Body, Foreground = ink, TextAlignment = TextAlignment.Right,
            VerticalAlignment = VerticalAlignment.Center, RenderTransformOrigin = new(1, .5),
            RenderTransform = new ScaleTransform()
        };
        var label = NewLabel();
        var exit = NewLabel();
        exit.Opacity = 0;
        var labels = new Grid { Width = labelWidth, Margin = new(10, 0, 0, 0), IsHitTestVisible = false, ClipToBounds = true };
        labels.Children.Add(exit);
        labels.Children.Add(label);

        double saved = slider.Value;
        bool reverting = false;
        void Refresh()
        {
            string text = display(discrete ? Math.Round(slider.Value, MidpointRounding.AwayFromZero) : slider.Value);
            if (text == label.Text) return;
            if (discrete && label.Text.Length != 0 && label.IsVisible && MotionAllowed)
            {
                exit.Text = label.Text;
                exit.BeginAnimation(OpacityProperty, new DoubleAnimation(.9, 0, TimeSpan.FromMilliseconds(200))
                    { FillBehavior = FillBehavior.Stop });
                label.BeginAnimation(OpacityProperty, new DoubleAnimation(.2, 1, TimeSpan.FromMilliseconds(180))
                    { FillBehavior = FillBehavior.Stop });
                var pop = new BackEase { Amplitude = .55, EasingMode = EasingMode.EaseOut };
                void Scale(TextBlock item, double from, double to, int ms, IEasingFunction? easing)
                {
                    var transform = (ScaleTransform)item.RenderTransform;
                    var motion = new DoubleAnimation(from, to, TimeSpan.FromMilliseconds(ms))
                        { EasingFunction = easing, FillBehavior = FillBehavior.Stop };
                    transform.BeginAnimation(ScaleTransform.ScaleXProperty, motion);
                    transform.BeginAnimation(ScaleTransform.ScaleYProperty, motion);
                }
                Scale(exit, 1, 1.18, 200, null);
                Scale(label, .68, 1, 340, pop);
            }
            else
            {
                exit.BeginAnimation(OpacityProperty, null);
                label.BeginAnimation(OpacityProperty, null);
                var transform = (ScaleTransform)label.RenderTransform;
                transform.BeginAnimation(ScaleTransform.ScaleXProperty, null);
                transform.BeginAnimation(ScaleTransform.ScaleYProperty, null);
            }
            label.Text = text;
            AutomationProperties.SetName(slider, name + " · " + text);
        }
        void Save()
        {
            if (reverting || slider.Value == saved || !slider.IsEnabled) return;
            double value = discrete ? Math.Round(slider.Value, MidpointRounding.AwayFromZero) : slider.Value;
            try
            {
                savingToggle = true;
                update(value);
                preferences.SaveAppearance(controller);
                saved = slider.Value;
            }
            catch (Exception error)
            {
                reverting = true;
                update(discrete ? Math.Round(saved, MidpointRounding.AwayFromZero) : saved);
                slider.Value = saved;
                reverting = false;
                MessageBox.Show(this, error.Message, "设置未保存");
            }
            finally { savingToggle = false; }
        }

        Refresh();
        slider.ValueChanged += (_, _) =>
        {
            Refresh();
            if (!slider.Pressed) Save();
        };
        slider.EditCompleted += (_, _) => Save();
        slider.LostKeyboardFocus += (_, _) => { if (!slider.Pressed) Save(); };
        panel.Children.Add(slider);
        panel.Children.Add(labels);
        return panel;
    }
}
