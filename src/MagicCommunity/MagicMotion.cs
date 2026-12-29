using System.Runtime.CompilerServices;
using System.Windows;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Animation;

namespace MagicCommunity;

// Unified WPF motion language matching native-motion.h (NativeInteractionMotion).
// Only GPU-composited Transform and Opacity properties animate; FillBehavior.Stop
// with pre-assigned base values guarantees zero stuck clocks and seamless interruption.
internal static class MagicMotion
{
    internal const int PressMs = 65;
    internal const int ReleaseMs = 130;
    internal const int MicroMs = 140;
    internal const int StandardMs = 175;
    internal const int EnterMs = 185;
    internal const int ExitMs = 110;
    internal const int ModalEnterMs = 210;
    internal const int ModalExitMs = 115;
    internal const int ErrorShakeMs = 220;

    internal static readonly KeySpline Decelerate = Freeze(new KeySpline(0.22, 0.61, 0.36, 1.0));
    internal static readonly KeySpline AccelerateExit = Freeze(new KeySpline(0.4, 0.0, 0.85, 0.6));
    internal static readonly KeySpline GentleSpring = Freeze(new KeySpline(0.22, 1.12, 0.36, 1.0));

    private static readonly ConditionalWeakTable<FrameworkElement, GenerationBox> Generations = new();
    private sealed class GenerationBox { internal int Value; }

    private static T Freeze<T>(T value) where T : Freezable
    {
        value.Freeze();
        return value;
    }

    internal static bool Allowed(CommunityPreferences prefs) =>
        prefs.WindowAnimations &&
        !CommunityPreferences.Power().Saver &&
        !SystemParameters.HighContrast &&
        SystemParameters.ClientAreaAnimation;

    internal static bool Allowed(string? root)
    {
        try
        {
            var prefs = string.IsNullOrWhiteSpace(root) ? new CommunityPreferences() : CommunityPreferences.Load(root);
            return Allowed(prefs);
        }
        catch
        {
            return false;
        }
    }

    internal static DoubleAnimationUsingKeyFrames Spline(double from, double to, int milliseconds, KeySpline curve)
    {
        var animation = new DoubleAnimationUsingKeyFrames
        {
            Duration = TimeSpan.FromMilliseconds(Math.Max(1, milliseconds)),
            FillBehavior = FillBehavior.Stop
        };
        animation.KeyFrames.Add(new LinearDoubleKeyFrame(from, KeyTime.FromPercent(0)));
        animation.KeyFrames.Add(new SplineDoubleKeyFrame(to, KeyTime.FromPercent(1), curve));
        return animation;
    }

    internal static (ScaleTransform Scale, TranslateTransform Translate) EnsureTransforms(FrameworkElement element, Point? origin = null)
    {
        if (origin.HasValue) element.RenderTransformOrigin = origin.Value;
        if (element.RenderTransform is TransformGroup group &&
            group.Children.Count >= 2 &&
            group.Children[0] is ScaleTransform existingScale && !existingScale.IsFrozen &&
            group.Children[1] is TranslateTransform existingTranslate && !existingTranslate.IsFrozen)
        {
            return (existingScale, existingTranslate);
        }
        var scale = new ScaleTransform(1, 1);
        var translate = new TranslateTransform(0, 0);
        var created = new TransformGroup();
        created.Children.Add(scale);
        created.Children.Add(translate);
        element.RenderTransform = created;
        return (scale, translate);
    }

    internal static void AnimateValue(
        IAnimatable animatable,
        DependencyObject target,
        DependencyProperty property,
        double to,
        int milliseconds,
        KeySpline curve,
        bool animate,
        Action? completed = null)
    {
        double from = target.GetValue(property) is double current && double.IsFinite(current) ? current : to;
        animatable.BeginAnimation(property, null);
        target.SetValue(property, to);
        if (!animate || Math.Abs(from - to) < 0.0005)
        {
            completed?.Invoke();
            return;
        }
        var motion = Spline(from, to, milliseconds, curve);
        if (completed is not null)
            motion.Completed += (_, _) => completed();
        animatable.BeginAnimation(property, motion);
    }

    private static int NextGeneration(FrameworkElement element)
    {
        var box = Generations.GetValue(element, _ => new GenerationBox());
        return ++box.Value;
    }

    private static int CurrentGeneration(FrameworkElement element) =>
        Generations.TryGetValue(element, out var box) ? box.Value : 0;

    internal static void EnterPanel(
        FrameworkElement root,
        bool animate,
        double offsetY = -8,
        double startScale = 0.97,
        int ms = EnterMs)
    {
        _ = NextGeneration(root);
        var (scale, translate) = EnsureTransforms(root, new Point(0.5, 0.5));
        root.BeginAnimation(UIElement.OpacityProperty, null);
        scale.BeginAnimation(ScaleTransform.ScaleXProperty, null);
        scale.BeginAnimation(ScaleTransform.ScaleYProperty, null);
        translate.BeginAnimation(TranslateTransform.YProperty, null);

        if (!animate)
        {
            root.Opacity = 1;
            scale.ScaleX = scale.ScaleY = 1;
            translate.Y = 0;
            return;
        }

        double fromOpacity = root.Opacity >= 0.99 ? 0 : Math.Clamp(root.Opacity, 0, 1);
        double fromScale = scale.ScaleX >= 0.999 ? startScale : scale.ScaleX;
        double fromY = Math.Abs(translate.Y) < 0.01 ? offsetY : translate.Y;

        root.Opacity = 1;
        scale.ScaleX = scale.ScaleY = 1;
        translate.Y = 0;

        root.BeginAnimation(UIElement.OpacityProperty, Spline(fromOpacity, 1, ms, Decelerate));
        scale.BeginAnimation(ScaleTransform.ScaleXProperty, Spline(fromScale, 1, ms, GentleSpring));
        scale.BeginAnimation(ScaleTransform.ScaleYProperty, Spline(fromScale, 1, ms, GentleSpring));
        translate.BeginAnimation(TranslateTransform.YProperty, Spline(fromY, 0, ms, Decelerate));
    }

    internal static void ExitPanel(
        FrameworkElement root,
        bool animate,
        Action onComplete,
        double offsetY = -4,
        double endScale = 0.975,
        int ms = ExitMs)
    {
        int gen = NextGeneration(root);
        var (scale, translate) = EnsureTransforms(root, new Point(0.5, 0.5));

        if (!animate)
        {
            root.BeginAnimation(UIElement.OpacityProperty, null);
            scale.BeginAnimation(ScaleTransform.ScaleXProperty, null);
            scale.BeginAnimation(ScaleTransform.ScaleYProperty, null);
            translate.BeginAnimation(TranslateTransform.YProperty, null);
            onComplete();
            return;
        }

        AnimateValue(root, root, UIElement.OpacityProperty, 0, ms, AccelerateExit, true, () =>
        {
            if (CurrentGeneration(root) != gen) return;
            onComplete();
        });
        AnimateValue(scale, scale, ScaleTransform.ScaleXProperty, endScale, ms, AccelerateExit, true);
        AnimateValue(scale, scale, ScaleTransform.ScaleYProperty, endScale, ms, AccelerateExit, true);
        AnimateValue(translate, translate, TranslateTransform.YProperty, offsetY, ms, AccelerateExit, true);
    }

    internal static void SwitchContent(FrameworkElement container, bool animate, double offsetY, int ms = StandardMs)
    {
        var (_, translate) = EnsureTransforms(container, new Point(0.5, 0.5));
        container.BeginAnimation(UIElement.OpacityProperty, null);
        translate.BeginAnimation(TranslateTransform.YProperty, null);
        container.Opacity = 1;
        translate.Y = 0;
        if (!animate) return;
        container.BeginAnimation(UIElement.OpacityProperty, Spline(0.28, 1, ms, Decelerate));
        translate.BeginAnimation(TranslateTransform.YProperty, Spline(offsetY, 0, ms, Decelerate));
    }

    internal static void AttachPressScale(FrameworkElement element, Func<bool> animate, double pressedScale = 0.965)
    {
        var (scale, _) = EnsureTransforms(element, new Point(0.5, 0.5));
        void Release()
        {
            bool allow = animate();
            AnimateValue(scale, scale, ScaleTransform.ScaleXProperty, 1, ReleaseMs, GentleSpring, allow);
            AnimateValue(scale, scale, ScaleTransform.ScaleYProperty, 1, ReleaseMs, GentleSpring, allow);
        }
        element.PreviewMouseLeftButtonDown += (_, _) =>
        {
            if (!element.IsEnabled || !animate()) return;
            AnimateValue(scale, scale, ScaleTransform.ScaleXProperty, pressedScale, PressMs, Decelerate, true);
            AnimateValue(scale, scale, ScaleTransform.ScaleYProperty, pressedScale, PressMs, Decelerate, true);
        };
        element.PreviewMouseLeftButtonUp += (_, _) => Release();
        element.MouseLeave += (_, _) => Release();
        element.LostMouseCapture += (_, _) => Release();
    }

    internal static void PopConfirm(FrameworkElement element, bool animate, double startScale = 0.58)
    {
        var (scale, _) = EnsureTransforms(element, new Point(0.5, 0.5));
        scale.BeginAnimation(ScaleTransform.ScaleXProperty, null);
        scale.BeginAnimation(ScaleTransform.ScaleYProperty, null);
        scale.ScaleX = scale.ScaleY = 1;
        if (!animate) return;
        scale.BeginAnimation(ScaleTransform.ScaleXProperty, Spline(startScale, 1, 165, GentleSpring));
        scale.BeginAnimation(ScaleTransform.ScaleYProperty, Spline(startScale, 1, 165, GentleSpring));
    }

    internal static void PulseStatus(FrameworkElement element, bool animate)
    {
        var (_, translate) = EnsureTransforms(element, new Point(0.5, 0.5));
        element.BeginAnimation(UIElement.OpacityProperty, null);
        translate.BeginAnimation(TranslateTransform.YProperty, null);
        element.Opacity = 1;
        translate.Y = 0;
        if (!animate) return;
        element.BeginAnimation(UIElement.OpacityProperty, Spline(0.2, 1, 150, Decelerate));
        translate.BeginAnimation(TranslateTransform.YProperty, Spline(4, 0, 150, Decelerate));
    }

    internal static void ShakeError(FrameworkElement element, bool animate)
    {
        if (!animate) return;
        var (_, translate) = EnsureTransforms(element, new Point(0.5, 0.5));
        translate.BeginAnimation(TranslateTransform.XProperty, null);
        translate.X = 0;
        var shake = new DoubleAnimationUsingKeyFrames
        {
            Duration = TimeSpan.FromMilliseconds(ErrorShakeMs),
            FillBehavior = FillBehavior.Stop
        };
        shake.KeyFrames.Add(new LinearDoubleKeyFrame(0, KeyTime.FromPercent(0)));
        shake.KeyFrames.Add(new LinearDoubleKeyFrame(-4, KeyTime.FromPercent(0.18)));
        shake.KeyFrames.Add(new LinearDoubleKeyFrame(4, KeyTime.FromPercent(0.38)));
        shake.KeyFrames.Add(new LinearDoubleKeyFrame(-2.5, KeyTime.FromPercent(0.58)));
        shake.KeyFrames.Add(new LinearDoubleKeyFrame(1.5, KeyTime.FromPercent(0.78)));
        shake.KeyFrames.Add(new LinearDoubleKeyFrame(0, KeyTime.FromPercent(1)));
        translate.BeginAnimation(TranslateTransform.XProperty, shake);
    }

    internal static void SlideIndicator(FrameworkElement indicator, double targetX, double targetWidth, bool animate, int ms = MicroMs)
    {
        var (_, translate) = EnsureTransforms(indicator, new Point(0, 0.5));
        if (!animate || indicator.Width <= 0 || double.IsNaN(indicator.Width))
        {
            translate.BeginAnimation(TranslateTransform.XProperty, null);
            indicator.BeginAnimation(FrameworkElement.WidthProperty, null);
            translate.X = targetX;
            indicator.Width = targetWidth;
            return;
        }
        AnimateValue(translate, translate, TranslateTransform.XProperty, targetX, ms, Decelerate, true);
        AnimateValue(indicator, indicator, FrameworkElement.WidthProperty, targetWidth, ms, Decelerate, true);
    }
}
