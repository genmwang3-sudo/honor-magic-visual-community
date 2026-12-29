using System.ComponentModel;
using System.Windows;
using System.Windows.Threading;
using Microsoft.Win32;

namespace MagicCommunity;

internal sealed class NativeWindowsStartStyleAppearance : IDisposable
{
    private readonly string root;
    private readonly Dispatcher ui;
    private readonly Action changed;
    private int queued, disposed;
    private bool themeEvents, powerEvents;
    internal NativeWindowsStartStyleAppearance(string root, Dispatcher ui, Action changed)
    {
        this.root = root; this.ui = ui; this.changed = changed;
        CommunityPreferences.TranslucencyChanged += PreferenceChanged;
        SystemParameters.StaticPropertyChanged += ParameterChanged;
        try { SystemEvents.UserPreferenceChanged += ThemeChanged; themeEvents = true; SystemEvents.PowerModeChanged += PowerChanged; powerEvents = true; }
        catch (InvalidOperationException) { }
    }
    internal NativeStartStyleProfile Current()
    {
        var selected = CommunityPreferences.Load(root).Translucency;
        bool solid = SystemParameters.HighContrast || SystemParameters.IsRemoteSession || CommunityPreferences.Power().Saver ||
            NativeWpfTheme.Personalization("EnableTransparency", 1) == 0;
        return NativeStartStyleProfile.For(solid ? SurfaceTranslucency.Low : selected, new NativeWpfTheme().Dark);
    }
    private void PreferenceChanged(string changedRoot) { if (StringComparer.OrdinalIgnoreCase.Equals(root, changedRoot)) Queue(); }
    private void ThemeChanged(object sender, UserPreferenceChangedEventArgs args) => Queue();
    private void PowerChanged(object sender, PowerModeChangedEventArgs args) => Queue();
    private void ParameterChanged(object? sender, PropertyChangedEventArgs args)
    { if (args.PropertyName is nameof(SystemParameters.HighContrast) or nameof(SystemParameters.IsRemoteSession)) Queue(); }
    private void Queue()
    {
        if (Volatile.Read(ref disposed) != 0 || ui.HasShutdownStarted || Interlocked.Exchange(ref queued, 1) != 0) return;
        try
        {
            ui.BeginInvoke(() => { Interlocked.Exchange(ref queued, 0); if (Volatile.Read(ref disposed) == 0) changed(); }, DispatcherPriority.Background);
        }
        catch (InvalidOperationException) { Interlocked.Exchange(ref queued, 0); }
    }
    public void Dispose()
    {
        if (Interlocked.Exchange(ref disposed, 1) != 0) return;
        CommunityPreferences.TranslucencyChanged -= PreferenceChanged;
        SystemParameters.StaticPropertyChanged -= ParameterChanged;
        if (themeEvents) SystemEvents.UserPreferenceChanged -= ThemeChanged;
        if (powerEvents) SystemEvents.PowerModeChanged -= PowerChanged;
    }
}
