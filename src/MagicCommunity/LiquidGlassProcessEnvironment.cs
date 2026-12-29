using System.Diagnostics;
using System.Globalization;

namespace MagicCommunity;

// Only the already-verified notification helper receives this process-local hint.
internal static class LiquidGlassProcessEnvironment
{
    internal const string Variable = "MAGIC_COMMUNITY_LIQUID";

    internal static void Configure(ProcessStartInfo start, CommunityPreferences preferences)
    {
        if (!preferences.LiquidGlass.Enabled ||
            preferences.Translucency is not (SurfaceTranslucency.Medium or SurfaceTranslucency.High))
        {
            start.Environment.Remove(Variable);
            return;
        }
        var value = preferences.LiquidGlass.Snapshot();
        int edge = (int)Math.Round(value.EdgeWidth * 10, MidpointRounding.AwayFromZero);
        int blur = (int)Math.Round(value.Blur * 10, MidpointRounding.AwayFromZero);
        start.Environment[Variable] = string.Create(CultureInfo.InvariantCulture,
            $"{value.Refraction},{edge},{blur},{value.Highlight},{(int)preferences.Translucency}");
    }
}
