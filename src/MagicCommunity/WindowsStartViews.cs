using System.Globalization;
using System.Text;
using Microsoft.Win32;

namespace MagicCommunity;

internal sealed class WindowsStartViews
{
    internal const string Category = "category", Grid = "grid", List = "list";
    internal static string? FromWindows(object? value) => value switch
    {
        0 => Category,
        1 => Grid,
        2 => List,
        _ => null
    };

    internal static string? ReadPreference()
    {
        // The Windows 11 Start host persists this DWORD on builds with the
        // three-view menu. Earlier or unknown values keep the community fallback.
        try
        {
            using var start = Registry.CurrentUser.OpenSubKey(@"Software\Microsoft\Windows\CurrentVersion\Start");
            return FromWindows(start?.GetValue("AllAppsViewMode"));
        }
        catch (Exception error) when (error is System.IO.IOException or UnauthorizedAccessException or System.Security.SecurityException)
        { return null; }
    }

    internal static string? Known(string? view) => view is Category or Grid or List ? view : null;
    internal static string Label(string mode) => mode switch { Category => "类别", List => "列表", _ => "网格" };
    internal static string? Choice(int button) => button switch { 1 => Category, 2 => Grid, 3 => List, _ => null };
    internal static string Resolve(string? local, string? system) => Known(local) ?? Known(system) ?? Grid;

    internal const string CategoryPrefix = "app:category:";
    internal StartApplication[] Alphabetical { get; }
    internal StartApplication[] Categories { get; }
    internal (string Label, int Count)[] LetterGroups { get; }

    internal WindowsStartViews(WindowsStartCatalog catalog)
    {
        var folders = catalog.ProgramFolders.OrderBy(folder => folder.Name, StringComparer.CurrentCultureIgnoreCase).ToArray();
        var grouped = folders.SelectMany(folder => folder.Children ?? []).Select(app => app.Id).ToHashSet(StringComparer.Ordinal);
        var alphabetical = catalog.All.Where(app => !grouped.Contains(app.Id)).Concat(folders)
            .OrderBy(app => app.Name, StringComparer.CurrentCultureIgnoreCase).ThenBy(app => app.Id, StringComparer.Ordinal)
            .GroupBy(app => Initial(app.Name)).OrderBy(group => group.Key == "#" ? "~" : group.Key, StringComparer.Ordinal).ToArray();
        Alphabetical = alphabetical.SelectMany(group => group).ToArray();
        LetterGroups = alphabetical.Select(group => (group.Key, group.Count())).ToArray();
        Categories = BuildCategories(catalog.All, folders);
    }

    internal static string Initial(string name)
    {
        var text = name.TrimStart();
        if (text.Length == 0) return "#";
        string initial = StringInfo.GetNextTextElement(text);
        if (!Rune.TryGetRuneAt(initial, 0, out _)) return "#";
        initial = initial.Normalize(NormalizationForm.FormD);
        char letter = char.ToUpperInvariant(initial[0]);
        return letter is >= 'A' and <= 'Z' ? letter.ToString() : char.IsDigit(letter) ? "0–9" : "#";
    }

    private static StartApplication[] BuildCategories(StartApplication[] all, StartApplication[] folders)
    {
        var result = new List<StartApplication>();
        var seen = new HashSet<string>(StringComparer.Ordinal);
        void Add(string label, string identity, IEnumerable<StartApplication> apps)
        {
            var members = apps.Where(app => app.Available && seen.Add(app.Id)).ToArray();
            if (members.Length == 0) return;
            string id = CategoryPrefix + WindowsStartCatalog.Id(identity)[4..];
            result.Add(new(id, label, "", "", Children: members));
        }
        // Reuse actual Start Programs folders. Apps without a folder are
        // grouped by the launch identity Windows supplies in AppsFolder.
        foreach (var folder in folders) Add(folder.Name, folder.Id, folder.Children ?? []);
        Add("打包应用", "built-in:packaged", all.Where(app => app.Aumid.Contains('!')));
        Add("其他应用", "built-in:remaining", all);
        return result.ToArray();
    }
}
