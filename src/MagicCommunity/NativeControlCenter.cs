using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;

namespace MagicCommunity;

internal sealed class NativeControlCenter
{
    internal const string Edit = "center:edit";
    internal const string Layout = "center:layout";
    internal const string Display = "center.display";
    internal const string Focus = "center.focus";
    internal const string Stage = "center.stage";
    internal const string MobileHotspot = "center.mobile-hotspot";
    internal const string Screenshot = NativePlacement.Screenshot;
    private const int SettingsBytes = 131072;
    private static readonly string[] Initial =
        ["magic.network", "magic.bluetooth", MobileHotspot, Display, Focus, "magic.keyboard", "magic.battery", "magic.power-menu", Stage];
    private static readonly Module[] CenterOnly =
    [
        new(MobileHotspot, "移动热点", "radio"),
        new(Display, "显示与亮度", "sun"),
        new(Focus, "通知与勿扰", "moon"),
        new(Stage, "台前调度", "panels-top-left"),
        new(Screenshot, "截图", "scissors"),
        new("magic.desktop", "显示桌面", "module-menu:magic.desktop")
    ];

    internal sealed record Module(string Id, string Label, string Icon, bool Enabled = true, string Extension = "");
    internal sealed record View(Module[] Placed, Module[] Available, bool Editing);
    internal sealed record Change(string Operation, string Id, string Destination, bool After);

    private sealed record Preference(int SchemaVersion, string[] Placed, string[]? CatalogOrder);
    private readonly string file;
    private readonly Action<string, string, string?> save;
    private readonly object gate = new();
    private static readonly JsonSerializerOptions Json = new(JsonSerializerDefaults.Web);
    private Preference preference;

    internal NativeControlCenter(string dataDirectory, Action<string, string, string?> save)
    {
        file = Path.Combine(dataDirectory, "control-center.json");
        this.save = save;
        preference = Read();
    }

    internal static Module[] Catalog(JsonElement projection)
    {
        var rows = NativeSystemPanel.Array(projection, "toolbarModules");
        if (projection.ValueKind != JsonValueKind.Object || !projection.TryGetProperty("toolbarModules", out _))
            rows = JsonSerializer.SerializeToElement(NativeSystemPresentation.ToolbarModuleCatalog()).EnumerateArray().ToArray();

        return rows.Select(row =>
        {
            string id = NativeSystemPanel.Text(row, "id");
            string label = NativeSystemPanel.Text(row, "label");
            string icon = NativeSystemPanel.Text(row, "icon");
            string extension = NativeSystemPanel.Text(row, "extensionId");
            bool canOpen = extension.Length != 0
                ? NativeSystemPanel.Flag(row, "centerAction")
                : id is not ("magic.focused-app" or "magic.focused-title");
            return new Module(id, label, icon, canOpen, extension);
        })
        .Where(item => ValidId(item.Id) && item.Label.Length != 0 && item.Id != Screenshot && NativePlacement.Allows(item.Id, NativePlaces.Center))
        .OrderBy(item => item.Label, Comparer<string>.Create(CompareBarLabel))
        .Select(item => item.Id switch
        {
            "magic.keyboard" => item with { Label = "键盘布局" },
            "magic.battery" => item with { Label = "电量与性能" },
            _ when item.Extension.Length != 0 && item.Label.EndsWith(" · 外部扩展", StringComparison.Ordinal) =>
                item with { Label = item.Label[..^" · 外部扩展".Length] },
            _ => item
        })
        .Concat(CenterOnly.Where(item => NativePlacement.Allows(item.Id, NativePlaces.Center)))
        .DistinctBy(item => item.Id, StringComparer.Ordinal)
        .ToArray();
    }

    internal static View Defaults() => Select(new(1, Initial, null), Catalog(default), false);

    internal View Snapshot(JsonElement projection, bool editing)
    {
        var catalog = Catalog(projection);
        lock (gate) return Select(preference, catalog, editing);
    }

    internal bool Apply(JsonElement projection, Change change, bool editing)
    {
        if (!ValidId(change.Id)) return false;
        var catalog = Catalog(projection);
        lock (gate)
        {
            var view = Select(preference, catalog, editing);
            var placed = preference.Placed;
            var order = preference.CatalogOrder;
            if (change.Operation == "remove" && Contains(view.Placed, change.Id))
                placed = placed.Where(id => id != change.Id).ToArray();
            else if (change.Operation == "add" && editing && Contains(view.Available, change.Id))
                placed = [.. placed, change.Id];
            else if (change.Operation is "move-placed" or "move-catalog")
            {
                bool moveCatalog = change.Operation == "move-catalog";
                if (moveCatalog && !editing) return false;
                var visible = (moveCatalog ? view.Available : view.Placed).Select(module => module.Id).ToArray();
                if (!visible.Contains(change.Id, StringComparer.Ordinal) ||
                    !visible.Contains(change.Destination, StringComparer.Ordinal) || change.Id == change.Destination) return false;
                var moved = NativeTrayOrder.Move(visible, change.Id, change.Destination, change.After);
                if (moveCatalog)
                    order = ReplaceVisible(CatalogOrder(preference, catalog), moved);
                else
                    placed = ReplaceVisible(placed, moved);
            }
            else return false;

            if (placed.SequenceEqual(preference.Placed, StringComparer.Ordinal) &&
                (ReferenceEquals(order, preference.CatalogOrder) || order is not null && preference.CatalogOrder is not null &&
                    order.SequenceEqual(preference.CatalogOrder, StringComparer.Ordinal))) return false;
            var next = new Preference(1, placed, order);
            string json = JsonSerializer.Serialize(next, Json);
            if (Encoding.UTF8.GetByteCount(json) > SettingsBytes)
                throw new InvalidDataException("控制中心的历史布局超出存储容量。");
            Directory.CreateDirectory(Path.GetDirectoryName(file)!);
            if (File.Exists(file) && (File.GetAttributes(file) & FileAttributes.ReparsePoint) != 0)
                throw new IOException("无法保存到重定向的控制中心配置。");
            save(file, json, file + ".bak");
            preference = next;
            return true;
        }
    }

    private Preference Read()
    {
        try
        {
            if (!File.Exists(file) || (File.GetAttributes(file) & FileAttributes.ReparsePoint) != 0 || new FileInfo(file).Length is < 1 or > SettingsBytes) return new(1, Initial, null);
            using var input = new FileStream(file, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
            var settings = JsonSerializer.Deserialize<Preference>(input, Json);
            if (settings?.SchemaVersion != 1 || settings.Placed is null) return new(1, Initial, null);
            return new(1, Sanitize(settings.Placed), settings.CatalogOrder is null ? null : Sanitize(settings.CatalogOrder));
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or JsonException)
        {
            return new(1, Initial, null);
        }
    }

    private static View Select(Preference preference, Module[] catalog, bool editing)
    {
        var byId = catalog.ToDictionary(module => module.Id, StringComparer.Ordinal);
        var placed = preference.Placed.Where(byId.ContainsKey).Select(id => byId[id]).ToArray();
        var selected = placed.Select(item => item.Id).ToHashSet(StringComparer.Ordinal);
        var available = CatalogOrder(preference, catalog).Where(id => byId.ContainsKey(id) && !selected.Contains(id))
            .Select(id => byId[id]).ToArray();
        return new(placed, available, editing);
    }

    private static string[] CatalogOrder(Preference preference, Module[] catalog) =>
        (preference.CatalogOrder ?? []).Concat(catalog.Select(item => item.Id)).Distinct(StringComparer.Ordinal).ToArray();

    private static string[] ReplaceVisible(IEnumerable<string> previous, IReadOnlyCollection<string> reordered)
    {
        var visible = reordered.ToHashSet(StringComparer.Ordinal);
        using var sequence = reordered.GetEnumerator();
        return previous.Select(id => visible.Contains(id) && sequence.MoveNext() ? sequence.Current : id).ToArray();
    }

    private static string[] Sanitize(IEnumerable<string> ids) => ids.Where(ValidId).Distinct(StringComparer.Ordinal).ToArray();
    private static bool Contains(IEnumerable<Module> items, string id) => items.Any(module => module.Id == id);
    private static bool ValidId(string? id) => id is { Length: > 0 and <= 160 } &&
        id.All(c => char.IsAsciiLetterOrDigit(c) || c is ':' or '.' or '_' or '-');

    // Use the same Windows collation as the Bar's module menu.
    private static int CompareBarLabel(string left, string right) =>
        CompareStringEx(null, 8, left, left.Length, right, right.Length, 0, 0, 0) - 2;

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
    private static extern int CompareStringEx(string? localeName, uint flags, string left, int leftLength,
        string right, int rightLength, nint version, nint reserved, nint sortHandle);
}
