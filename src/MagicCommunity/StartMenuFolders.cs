using System.IO;
using System.Text.Json;

namespace MagicCommunity;

internal sealed record StartMenuFolder(string Id, string Name, string[] Items, string? Anchor = null);

internal sealed record StartMenuLayout(StartMenuFolder[] Folders, string[] Order, string[]? LocalPins = null, string? AllAppsView = null, StartApplication[]? DesktopPins = null)
{
    internal static StartMenuLayout Empty { get; } = new([], []);
}

internal enum StartDrop { Group = 16, Before, After, ExtractBefore, ExtractAfter }

internal static class StartMenuFolders
{
    private const int MaxFolders = 32, MaxMembers = 256;
    private static string FileName(string root) => Path.Combine(root, "start-menu-layout.json");

    internal static StartMenuLayout Read(string root)
    {
        var file = FileName(root);
        if (!File.Exists(file)) file = Path.Combine(root, "start-menu-folders.json");
        if (!File.Exists(file)) return StartMenuLayout.Empty;
        if (new FileInfo(file).Length > 512 * 1024) throw new InvalidDataException("固定文件夹配置过大。");
        using var document = JsonDocument.Parse(File.ReadAllBytes(file));
        var stored = document.RootElement;
        // Upgrade on the next successful edit. Earlier versions stored only a folder array.
        var layout = stored.ValueKind == JsonValueKind.Array
            ? new StartMenuLayout(stored.Deserialize<StartMenuFolder[]>(StateStore.Json) ?? [], [])
            : stored.Deserialize<StartMenuLayout>(StateStore.Json)
                ?? throw new InvalidDataException("固定文件夹配置无效。");
        Validate(layout);
        return layout;
    }

    internal static StartMenuFolder Set(string id, string name, IEnumerable<string> members, string? anchor = null)
    {
        var items = members.ToArray();
        return new(id.Length == 0 ? "app:folder:" + Guid.NewGuid().ToString("N") : id,
            name.Trim(), items, items.Contains(anchor, StringComparer.Ordinal) ? anchor : null);
    }

    internal static (StartMenuFolder[] Folders, StartMenuFolder Folder)? Group(StartApplication[] pins,
        StartMenuFolder[] folders, StartApplication source, StartApplication target)
    {
        bool HasPin(string id) => pins.Any(pin => pin.Id == id && pin.Available);
        bool AlreadyGrouped(string id) => folders.Any(folder => folder.Items.Contains(id, StringComparer.Ordinal));
        if (!source.Available || !target.Available || source.Id == target.Id || source.Children is not null ||
            !HasPin(source.Id) || AlreadyGrouped(source.Id))
            return null;

        if (target.Children is not null)
        {
            int index = Array.FindIndex(folders, folder => folder.Id == target.Id);
            if (index < 0) return null;
            var current = folders[index];
            if (current.Items.Length >= MaxMembers) throw new InvalidDataException("这个文件夹已达到应用数量上限。");
            // Folders saved before drag-and-drop defaulted to their first visible pin.
            var anchor = pins.Any(pin => pin.Id == current.Anchor)
                ? current.Anchor
                : pins.FirstOrDefault(pin => current.Items.Contains(pin.Id, StringComparer.Ordinal))?.Id;
            var updated = current with { Items = [.. current.Items, source.Id], Anchor = anchor };
            var next = (StartMenuFolder[])folders.Clone();
            next[index] = updated;
            return (next, updated);
        }

        if (!HasPin(target.Id) || AlreadyGrouped(target.Id)) return null;
        if (folders.Length >= MaxFolders) throw new InvalidDataException("固定文件夹数量已达到上限。");
        var group = Set("", "文件夹", [target.Id, source.Id], target.Id);
        return ([.. folders, group], group);
    }

    internal static void Write(string root, StartMenuLayout layout)
    {
        Validate(layout);
        string content = JsonSerializer.Serialize(layout, StateStore.Json);
        if (System.Text.Encoding.UTF8.GetByteCount(content) > 512 * 1024)
            throw new InvalidDataException("固定文件夹配置过大。");
        StateStore.AtomicWrite(FileName(root), content, null);
    }

    private static void Validate(StartMenuLayout layout)
    {
        var folders = layout.Folders;
        if (folders is null || layout.Order is null || layout.Order.Length > 8192 ||
            layout.Order.Any(id => !IsAppId(id) && !IsFolderId(id)) ||
            layout.Order.Distinct(StringComparer.Ordinal).Count() != layout.Order.Length)
            throw new InvalidDataException("已固定应用的排列无效。");

        if (layout.LocalPins is { } pins && (pins.Length > 512 || pins.Any(id => !IsAppId(id)) ||
            pins.Distinct(StringComparer.Ordinal).Count() != pins.Length))
            throw new InvalidDataException("社区版开始菜单的固定项无效或已达到上限。");

        if(layout.DesktopPins is {} desktop&&(desktop.Length>512||
            desktop.Select(app=>app.Id).Distinct(StringComparer.Ordinal).Count()!=desktop.Length||
            desktop.Any(app=>!ValidDesktopPin(app))))
            throw new InvalidDataException("桌面开始固定项目无效或超过上限。");
        var folderIds = new HashSet<string>(StringComparer.Ordinal);
        var usedMembers = new HashSet<string>(StringComparer.Ordinal);
        if (folders.Length > MaxFolders) throw new InvalidDataException("固定文件夹数量已达到上限。");
        foreach (var folder in folders)
        {
            if (folder is null || !IsFolderId(folder.Id) || !folderIds.Add(folder.Id) ||
                folder.Name is not { Length: >= 1 and <= 48 } || folder.Name.Any(char.IsControl) ||
                folder.Items is null || folder.Items.Length > MaxMembers ||
                folder.Anchor is not null && !folder.Items.Contains(folder.Anchor, StringComparer.Ordinal))
                throw new InvalidDataException("请输入 1–48 个字符作为文件夹名称，且每个文件夹最多包含 256 个应用。");
            foreach (var app in folder.Items)
                if (!IsAppId(app) || !usedMembers.Add(app))
                    throw new InvalidDataException("固定文件夹应用无效，或同一应用位于多个固定文件夹。");
        }
    }

    private static bool IsAppId(string? id) => id is { Length: 36 } && id.StartsWith("app:", StringComparison.Ordinal)
        && Guid.TryParseExact(id.AsSpan(4), "N", out _);

    private static bool IsFolderId(string? id) => id is { Length: 43 } && id.StartsWith("app:folder:", StringComparison.Ordinal)
        && Guid.TryParseExact(id.AsSpan(11), "N", out _);

    internal static StartApplication[] CanonicalWindowsPins(StartApplication[] windowsPins,StartMenuLayout layout)
    {
        if(layout.DesktopPins is {Length:>0} desktop)
            windowsPins=windowsPins.Select(pin=>{
                var aliases=desktop.Where(item=>DesktopAlias(item,pin)).Take(2).ToArray();
                return aliases.Length==1?pin with{Id=aliases[0].Id}:pin;
            }).ToArray();
        return windowsPins;
    }
    internal static StartApplication[] MergePins(StartApplication[] windowsPins, StartMenuLayout layout, IEnumerable<StartApplication> catalog)
    {
        windowsPins=CanonicalWindowsPins(windowsPins,layout);
        if (layout.LocalPins is not { Length: > 0 } local) return windowsPins;
        var known = catalog.Concat(layout.DesktopPins??[]).Where(app => app.Available && app.Children is null)
            .DistinctBy(app => app.Id).ToDictionary(app => app.Id, StringComparer.Ordinal);
        var seen = windowsPins.Select(app => app.Id).ToHashSet(StringComparer.Ordinal);
        return [.. windowsPins, .. local.Where(id => seen.Add(id) && known.ContainsKey(id)).Select(id => known[id])];
    }

    private static bool ValidDesktopPin(StartApplication? app)=>app is not null&&IsAppId(app.Id)&&
        app.Name is {Length:>0 and <=512}&&!app.Name.Any(char.IsControl)&&app.Children is null&&app.TileArguments is null&&
        app.Target is {Length:<=32700}&&app.Aumid is {Length:<=512}&&app.Location is {Length:<=32700}&&
        (WindowsStartSearch.IsLocalPath(app.Target)||DesktopStartPin.Virtual(app.Target)||app.Target==""&&NativeJumpLists.ValidId(app.Aumid));
    private static bool DesktopAlias(StartApplication saved,StartApplication actual)=>
        saved.Id==actual.Id || saved.Location.EndsWith(".lnk",StringComparison.OrdinalIgnoreCase)&&
        (string.Equals(saved.Location,actual.Location,StringComparison.OrdinalIgnoreCase)||
         string.Equals(saved.Location,actual.Target,StringComparison.OrdinalIgnoreCase));
    internal static StartApplication CanonicalDesktopPin(StartMenuLayout layout,StartApplication app)
    {
        if(!ValidDesktopPin(app))throw new InvalidDataException("桌面固定目标无效。");
        var aliases=(layout.DesktopPins??[]).Where(saved=>DesktopAlias(saved,app)).Take(2).ToArray();
        return aliases.Length==1?app with{Id=aliases[0].Id}:app;
    }
    internal static StartMenuLayout SetDesktopPin(StartMenuLayout layout,StartApplication app)
    {
        app=CanonicalDesktopPin(layout,app);
        var next=SetLocalPin(layout,app.Id,true);
        return next with{DesktopPins=[..(next.DesktopPins??[]).Where(old=>old.Id!=app.Id),app]};
    }

    internal static StartMenuLayout SetLocalPin(StartMenuLayout layout, string id, bool pinned)
    {
        var pins = layout.LocalPins ?? [];
        if (!IsAppId(id) || pins.Contains(id, StringComparer.Ordinal) == pinned) return layout;
        if (pinned) return layout with { LocalPins = [.. pins, id] };
        var folders = layout.Folders.ToList();
        int parent = folders.FindIndex(folder => folder.Items.Contains(id, StringComparer.Ordinal));
        string? empty = null;
        if (parent >= 0)
        {
            var folder = folders[parent];
            var remaining = folder.Items.Where(item => item != id).ToArray();
            if (remaining.Length == 0) { empty = folder.Id; folders.RemoveAt(parent); }
            else folders[parent] = Set(folder.Id, folder.Name, remaining, folder.Anchor);
        }
        return layout with
        {
            LocalPins = pins.Where(pin => pin != id).ToArray(),
            DesktopPins = layout.DesktopPins?.Where(app=>app.Id!=id).ToArray(),
            Folders = folders.ToArray(),
            Order = layout.Order.Where(item => item != id && item != empty).ToArray()
        };
    }

    internal static StartApplication[] Pinned(StartApplication[] pins, StartMenuFolder[] folders, string[]? order = null)
    {
        var lookup = folders.SelectMany(folder => folder.Items.Select(id => (id, folder)))
            .ToDictionary(pair => pair.id, pair => pair.folder, StringComparer.Ordinal);
        var byId = pins.ToLookup(pin => pin.Id, StringComparer.Ordinal);
        var grouped = new HashSet<string>(StringComparer.Ordinal);
        StartApplication Folder(StartMenuFolder folder) => new(folder.Id, folder.Name, "", "",
            Children: folder.Items.SelectMany(id => byId[id]).ToArray());
        var items = new List<StartApplication>();
        foreach (var app in pins)
        {
            if (!lookup.TryGetValue(app.Id, out var folder)) items.Add(app);
            else if ((folder.Anchor is not { } anchor || app.Id == anchor || !byId.Contains(anchor)) &&
                     grouped.Add(folder.Id))
                items.Add(Folder(folder));
        }
        items.AddRange(folders.Where(folder => !grouped.Contains(folder.Id)).Select(Folder));
        if (order is not { Length: > 0 }) return items.ToArray();

        var byOrder = items.ToLookup(item => item.Id, StringComparer.Ordinal);
        var ordered = order.ToHashSet(StringComparer.Ordinal);
        return order.SelectMany(id => byOrder[id]).Concat(items.Where(item => !ordered.Contains(item.Id))).ToArray();
    }

    internal static StartMenuLayout WithFolders(StartApplication[] pins, StartMenuLayout previous, StartMenuFolder[] folders)
    {
        if (previous.Order.Length == 0) return previous with { Folders = folders };
        var present = Pinned(pins, folders).Select(app => app.Id).ToHashSet(StringComparer.Ordinal);
        var order = Pinned(pins, previous.Folders, previous.Order)
            .SelectMany(app => app.Children is not null && !present.Contains(app.Id)
                ? app.Children.Select(child => child.Id) : [app.Id])
            .Where(present.Contains).Distinct(StringComparer.Ordinal).ToArray();
        return previous with { Folders = folders, Order = order };
    }

    internal static (StartMenuLayout Layout, string Selected)? ApplyDrop(StartApplication[] pins, StartMenuLayout layout,
        StartApplication source, StartApplication target, StartDrop operation, string? openFolder)
    {
        if (!source.Available || !target.Available || source.Id == target.Id) return null;
        var root = Pinned(pins, layout.Folders, layout.Order);
        var order = root.Select(app => app.Id).Distinct(StringComparer.Ordinal).ToArray();
        bool after = operation is StartDrop.After or StartDrop.ExtractAfter;
        bool extract = operation is StartDrop.ExtractBefore or StartDrop.ExtractAfter;
        if (openFolder is null)
        {
            if (extract || !order.Contains(source.Id) || !order.Contains(target.Id)) return null;
            if (operation == StartDrop.Group)
            {
                if (Group(pins, layout.Folders, source, target) is not { } grouped) return null;
                var projected = order.Where(id => id != source.Id)
                    .Select(id => id == target.Id ? grouped.Folder.Id : id).ToArray();
                return (layout with { Folders = grouped.Folders, Order = projected }, grouped.Folder.Id);
            }

            var shifted = Move(order, source.Id, target.Id, after);
            return shifted.SequenceEqual(order) ? null : (layout with { Order = shifted }, source.Id);
        }

        int parentIndex = Array.FindIndex(layout.Folders, folder => folder.Id == openFolder);
        if (operation == StartDrop.Group || parentIndex < 0 || source.Children is not null) return null;
        var parent = layout.Folders[parentIndex];
        if (!parent.Items.Contains(source.Id) || !pins.Any(pin => pin.Id == source.Id && pin.Available)) return null;
        var folders = layout.Folders.ToList();
        if (extract)
        {
            if (!order.Contains(target.Id)) return null;
            var remaining = parent.Items.Where(id => id != source.Id).ToArray();
            if (remaining.Length == 0) folders.RemoveAt(parentIndex);
            else folders[parentIndex] = Set(parent.Id, parent.Name, remaining, parent.Anchor);
            var moved = Move(order, source.Id, target.Id, after);
            if (remaining.Length == 0) moved = moved.Where(id => id != parent.Id).ToArray();
            return (layout with { Folders = folders.ToArray(), Order = moved }, source.Id);
        }

        if (!parent.Items.Contains(target.Id)) return null;
        var children = Move(parent.Items, source.Id, target.Id, after);
        if (children.SequenceEqual(parent.Items)) return null;
        folders[parentIndex] = parent with { Items = children };
        return (layout with { Folders = folders.ToArray() }, source.Id);
    }

    private static string[] Move(string[] order, string source, string target, bool after)
    {
        var moved = order.Where(id => id != source).ToList();
        moved.Insert(moved.IndexOf(target) + (after ? 1 : 0), source);
        return moved.ToArray();
    }

    // Programs and CommonPrograms contain the real shortcut directories under
    // Windows All apps. Start's pinned layout is a separate export.
    internal static StartApplication[] ReadPrograms(IEnumerable<string> roots, Func<string, StartApplication> resolve,
        CancellationToken token)
    {
        var folders = new Dictionary<string, List<StartApplication>>(StringComparer.CurrentCultureIgnoreCase);
        foreach (string root in roots.Where(Directory.Exists))
        {
            foreach (string path in ApplicationSearchFiles.Read([root], token))
            {
                var relative = Path.GetRelativePath(root, path);
                int split = relative.IndexOf(Path.DirectorySeparatorChar);
                if (split <= 0) continue;
                var app = resolve(path);
                if (!app.Available) continue;
                string name = relative[..split];
                if (!folders.TryGetValue(name, out var children)) folders.Add(name, children = []);
                children.Add(app);
            }
        }
        return folders.OrderBy(pair => pair.Key, StringComparer.CurrentCultureIgnoreCase)
            .Select(pair => new StartApplication(WindowsStartCatalog.Id("program-folder:" + pair.Key), pair.Key, "", "",
                Children: pair.Value.DistinctBy(app => app.Id).OrderBy(app => app.Name, StringComparer.CurrentCultureIgnoreCase).ToArray()))
            .ToArray();
    }
}
