using System.Text.Json;
using static MagicCommunity.NativeSystemPanel;

namespace MagicCommunity;

internal sealed partial class NativeSystemUiSession
{
    private readonly NativeThemeChange themeChange = new();

    private void BeginThemeChange(string token, bool dark, JsonElement result)
    {
        NativeThemeChange.Intent? intent;
        lock (currentGate)
        {
            if (currentToken != token || currentKind != "@magic/quick-settings" ||
                currentPanel?.Data["nativeDisplayView"]?.GetValue<bool>() != true ||
                !currentPanel.Commands.ContainsKey("appearance-theme") ||
                Number(result, "value", -1) != (dark ? 1 : 0)) return;
            intent = themeChange.Begin(dark);
        }
        if (intent != null) _ = ChangeTheme(intent, stop.Token);
    }

    private async Task ChangeTheme(NativeThemeChange.Intent intent, CancellationToken cancellation)
    {
        try
        {
            // Serialize the first optimistic frame with other panel updates. Start
            // the OS request without waiting for the renderer acknowledgement.
            var preview = ShowTheme(null, cancellation);
            var result = await NativeThemeChange.Apply(intent, NativeAppearanceSettings.SetDark,
                NativeAppearanceSettings.ReadDark, NativeThemeChange.Deadline, cancellation);
            await preview;
            if (!themeChange.End(intent) || cancellation.IsCancellationRequested) return;
            await ShowTheme(result.Dark, cancellation);
            if (result.Problem != null && !cancellation.IsCancellationRequested)
            {
                log("theme_change_failed", new { requested = intent.Dark, actual = result.Dark, reason = result.Problem });
                await send(new { type = "card-notice", title = "主题切换未完成", text = result.Problem });
            }
        }
        catch (Exception error) when (error is not OutOfMemoryException)
        {
            if (!cancellation.IsCancellationRequested) log("theme_completion_failed", new { type = error.GetType().Name });
        }
        finally { themeChange.End(intent); }
    }

    private async Task ShowTheme(bool? resolved, CancellationToken cancellation)
    {
        try { await UpdateQuickSettings(null, cancellation, themeRefresh: true, resolvedTheme: resolved); }
        catch (Exception error) when (error is not OutOfMemoryException)
        {
            if (!cancellation.IsCancellationRequested) log("theme_publish_failed", new { type = error.GetType().Name });
        }
    }
}
