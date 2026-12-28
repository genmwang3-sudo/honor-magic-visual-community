namespace MagicCommunity;

public sealed class WindowMotionPreferences
{
    internal const string SystemEffect = "system";
    internal const string ScaleEffect = "scale";
    internal const string ExpandEffect = "expand";
    internal const string GenieEffect = "genie";
    internal const int DefaultPlaybackPercent = 100;

    internal sealed record Effect(string Id, string Label);
    internal static IReadOnlyList<Effect> MinimizeEffects { get; } =
        [new(ScaleEffect, "均匀缩放"), new(GenieEffect, "漏斗收拢"), new(SystemEffect, "跟随 Windows")];
    internal static IReadOnlyList<Effect> RestoreEffects { get; } =
        [new(ExpandEffect, "窗口展开"), new(GenieEffect, "漏斗展开"), new(SystemEffect, "跟随 Windows")];
    internal static IReadOnlyList<int> PlaybackSpeeds { get; } = [25, 50, 100, 110, 120, 130, 140, 150];

    public string Minimize { get; set; } = ScaleEffect;
    public string Restore { get; set; } = ExpandEffect;
    public int PlaybackPercent { get; set; } = DefaultPlaybackPercent;

    internal void Normalize()
    {
        Minimize = SupportedEffect(Minimize, MinimizeEffects);
        Restore = SupportedEffect(Restore, RestoreEffects);
        if (!PlaybackSpeeds.Contains(PlaybackPercent)) PlaybackPercent = DefaultPlaybackPercent;
    }

    private static string SupportedEffect(string? id, IReadOnlyList<Effect> effects) =>
        effects.Any(effect => effect.Id == id) ? id! : SystemEffect;
}
