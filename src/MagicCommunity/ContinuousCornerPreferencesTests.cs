using System.IO;
using System.Text.Json;

namespace MagicCommunity;

internal static class ContinuousCornerPreferencesTests
{
    internal static void Run(string root, Action<bool, string> expect)
    {
        Directory.CreateDirectory(Path.Combine(root, "data"));
        string path = Path.Combine(root, CommunityPreferences.RelativePath);
        expect(CommunityPreferences.Load(root).CornerSmoothing == .6, "Missing corner preference changed its default");
        foreach (var (raw, normalized) in new[] { (-2d, 0d), (0d, 0d), (.25, .25), (.6, .6), (1d, 1d), (5d, 1d) })
        {
            File.WriteAllText(path, JsonSerializer.Serialize(new { CornerSmoothing = raw, DesktopCornerRadius = 24 }));
            var read = CommunityPreferences.Load(root);
            expect(read.CornerSmoothing == normalized && read.DesktopCornerRadius == 24,
                "Corner normalization changed the independent desktop radius");
        }
        expect(NativeContinuousCorners.Normalize(double.NaN) == .6 && NativeContinuousCorners.Normalize(double.PositiveInfinity) == .6,
            "Non-finite smoothing did not recover its default");
        File.WriteAllText(path, "{\"Translucency\":2,\"DesktopCornerRadius\":24}");
        expect(CommunityPreferences.Load(root).CornerSmoothing == .6, "Old preference file did not keep the new default");
        var controller = new AppController(root);
        var before = JsonSerializer.Serialize(controller.State, StateStore.Json);
        var preferences = CommunityPreferences.Load(root);
        var changed = new List<string>();
        void Changed(string changedRoot) => changed.Add(changedRoot);
        CommunityPreferences.CornerSmoothingChanged += Changed;
        try
        {
            foreach (double value in new[] { .1, .1, 0, 1, .6 })
            {
                double prior = CommunityPreferences.Load(root).CornerSmoothing;
                int events = changed.Count;
                preferences.CornerSmoothing = value;
                preferences.SaveAppearance(controller);
                expect(CommunityPreferences.Load(root).CornerSmoothing == value, "Saved smoothing was not persistent after reopening");
                expect(changed.Count == events + (prior == value ? 0 : 1), "Smoothing event was lost or repeated for an unchanged value");
                expect(changed.All(path => StringComparer.OrdinalIgnoreCase.Equals(path, controller.Root)), "Appearance event crossed roots");
            }
            preferences.CornerSmoothing = double.NaN;
            preferences.SaveAppearance(controller);
            expect(CommunityPreferences.Load(root).CornerSmoothing == .6, "Saving a non-finite value did not normalize it before serialization");
            expect(JsonSerializer.Serialize(controller.State, StateStore.Json) == before, "Appearance persistence changed an owned desktop layout");
            var wire = JsonSerializer.SerializeToElement(preferences, new JsonSerializerOptions(JsonSerializerDefaults.Web));
            expect(wire.GetProperty("cornerSmoothing").GetDouble() == .6, "Native snapshot property name or value differs");
        }
        finally { CommunityPreferences.CornerSmoothingChanged -= Changed; }
    }
}
