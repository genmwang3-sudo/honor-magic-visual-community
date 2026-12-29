using System.Windows.Threading;

namespace MagicCommunity;

internal sealed partial class NativeSystemUiSession
{
    private NativeWindowsStartStyleCoordinator? startStyle;
    private NativeWindowsStartStyleAppearance? startStyleAppearance;
    private bool startStyleBound;
    private Func<CancellationToken, Task<INativeWindowsStartStyleTransport>>? startStyleConnect;
    private Func<NativeStartStyleTarget?>? startStyleTarget;

    private async Task InitializeStartStyle() => await ui.InvokeAsync(() =>
    {
        startStyleBound = true;
        ConfigureStartStyle(sampleVisibility: true);
    });

    private void ConfigureStartStyle(bool sampleVisibility = false)
    {
        if (!startStyleBound || startController is not { } controller || Volatile.Read(ref closing) != 0) return;
        if (!NativeWindowsStart.ExperimentEnabled || !UsesWindowsStart)
        {
            startStyleAppearance?.Dispose(); startStyleAppearance = null;
            startStyle?.Configure(false, NativeStartStyleProfile.For(SurfaceTranslucency.Medium, false));
            return;
        }
        if (startStyle is null)
        {
            NativeWindowsStartStyleCoordinator? owner = null;
            owner = new(startStyleConnect ?? (ct => NativeWindowsStartStyleClient.Start(deployment, ct)),
                startStyleTarget ?? NativeWindowsStartStyleIdentity.FindTarget, value =>
                {
                    LogStart("native_start_style", value);
                    if (ui.HasShutdownStarted || Volatile.Read(ref closing) != 0) return;
                    ui.BeginInvoke(() =>
                    {
                        if (ReferenceEquals(startStyle, owner) && Volatile.Read(ref closing) == 0)
                            controller.SetStartStyleStatus(value);
                    }, DispatcherPriority.Background);
                });
            startStyle = owner;
        }
        startStyleAppearance ??= new(controller.Root, ui, () => ConfigureStartStyle());
        startStyle.Configure(true, startStyleAppearance.Current());
        // The adapter constructor samples visibility but deliberately emits no
        // change event. Cover an already-open Start at init and mode commit.
        if (sampleVisibility && windowsStart?.IsVisible == true) startStyle.Visible();
    }

    private Task StopStartStyle()
    {
        startStyleBound = false;
        Interlocked.Exchange(ref startStyleAppearance, null)?.Dispose();
        var previous = Interlocked.Exchange(ref startStyle, null);
        return previous is null ? Task.CompletedTask : previous.DisposeAsync().AsTask();
    }
}
