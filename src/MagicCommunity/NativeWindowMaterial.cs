using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Interop;
using System.Windows.Media;

namespace MagicCommunity;

// Same on-demand DWM Acrylic path and downgrade policy as settings/weather.
internal static class NativeWindowMaterial
{
    internal const double FloatingPanelRadius = 14;
    internal static void WatchPreference(Window window, string? root, Action refresh)
    {
        if(window is CommunityWindow community && root is not null)community.AppearanceRoot=root;
        if (root is null) return;
        void Changed(string changedRoot)
        {
            if (StringComparer.OrdinalIgnoreCase.Equals(root, changedRoot))
                _ = window.Dispatcher.InvokeAsync(() => { if (window.IsLoaded) refresh(); });
        }
        CommunityPreferences.TranslucencyChanged += Changed;
        window.Closed += (_, _) => CommunityPreferences.TranslucencyChanged -= Changed;
    }

    internal static SurfaceTranslucency Preference(string? root) =>
        root is null ? SurfaceTranslucency.Medium : CommunityPreferences.Load(root).Translucency;

    internal static Brush Background(Window window, NativeWpfTheme theme, SurfaceTranslucency level)
    {
        var handle = new WindowInteropHelper(window).Handle;
        bool applyGlass = level != SurfaceTranslucency.Low && !SystemParameters.HighContrast &&
            !SystemParameters.IsRemoteSession && !CommunityPreferences.Power().Saver &&
            NativeWpfTheme.Personalization("EnableTransparency", 1) != 0;
        bool glass = false;
        if (handle != IntPtr.Zero)
        {
            int dark = theme.Dark ? 1 : 0;
            DwmSetWindowAttribute(handle, 20, ref dark, 4);
            if (OperatingSystem.IsWindowsVersionAtLeast(10, 0, 22000))
            {
                int corner = 2, backdrop = applyGlass ? 3 : 1;
                DwmSetWindowAttribute(handle, 33, ref corner, 4);
                int applied = DwmSetWindowAttribute(handle, 38, ref backdrop, 4);
                var margin = new Margins { Left = applyGlass ? -1 : 0, Right = applyGlass ? -1 : 0, Top = applyGlass ? -1 : 0, Bottom = applyGlass ? -1 : 0 };
                int frame = DwmExtendFrameIntoClientArea(handle, ref margin);
                glass = applyGlass && applied == 0 && frame == 0;
                if (applyGlass && !glass)
                {
                    backdrop = 1;
                    DwmSetWindowAttribute(handle, 38, ref backdrop, 4);
                    margin = new();
                    DwmExtendFrameIntoClientArea(handle, ref margin);
                }
            }
            if (HwndSource.FromHwnd(handle)?.CompositionTarget is {} target) target.BackgroundColor = Colors.Transparent;
        }
        window.SetCurrentValue(Window.BackgroundProperty,Brushes.Transparent);
        // Desktop Acrylic owns the blur on these WPF windows. Adjust the
        // client tint while leaving Windows in charge of its backdrop.
        return NativeWpfLiquidHost.Select(window,theme,level,glass,theme.MaterialBackground(glass ? level : SurfaceTranslucency.Low));
    }
    // Opt ordinary Window dialogs in without changing their legacy caption,
    // content tree or clipping when the feature remains disabled.
    internal static void Attach(Window window,string? root)
    {
        if(window.IsLoaded)NativeWpfLiquidHost.Bind(window,preferenceRoot:root);
        else window.Loaded+=(_,_)=>NativeWpfLiquidHost.Bind(window,preferenceRoot:root);
    }
    internal static void ResetBackdrop(Window window)
    {
        var handle=new WindowInteropHelper(window).Handle;if(handle==IntPtr.Zero)return;
        if(!OperatingSystem.IsWindowsVersionAtLeast(10,0,22000))return;
        int none=1;DwmSetWindowAttribute(handle,38,ref none,4);
        var margin=new Margins();DwmExtendFrameIntoClientArea(handle,ref margin);
    }
    internal static void UseCustomTransition(nint handle)
    {
        int disable = 1;
        DwmSetWindowAttribute(handle, 3, ref disable, 4);
    }
    [StructLayout(LayoutKind.Sequential)] private struct Margins { public int Left, Right, Top, Bottom; }
    [DllImport("dwmapi.dll")] private static extern int DwmSetWindowAttribute(IntPtr h, int attribute, ref int value, int bytes);
    [DllImport("dwmapi.dll")] private static extern int DwmExtendFrameIntoClientArea(IntPtr h, ref Margins value);
}
