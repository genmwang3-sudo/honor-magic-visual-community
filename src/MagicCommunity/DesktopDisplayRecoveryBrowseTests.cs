using System.IO;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Text.Json;

namespace MagicCommunity;

// No display changes or file operations: all persistence uses owned fixtures.
internal static class DesktopDisplayRecoveryBrowseTests
{
    private static readonly BindingFlags Instance = BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic;
    private static string Json(object value) => JsonSerializer.Serialize(value, StateStore.Json);
    private static void Expect(bool value, string message) { if (!value) throw new InvalidOperationException(message); }
    internal static void Run(string root, Action<string, Action> check)
    {
        Display Screen(string id, bool primary = false, string? hardware = null) =>
            new(id, primary ? "主屏" : "副屏", id, 0, 0, 1920, 1080, primary)
            { PixelWidth = 1920, PixelHeight = 1080, Dpi = 96, HardwareIdentity = hardware ?? "hardware-" + id };
        var main = Screen("a", true); var second = Screen("b"); var third = Screen("c");
        DesktopItem Item(string name) => new() { Name = name, Target = Path.Combine(root, name), FromDesktop = true };
        LayoutState Fixture()
        {
            var state = new LayoutState { SchemaVersion = 8, Boards = [new() { Id = main.Id, Name = "主屏" }, new() {
                Id = second.Id, Name = "副屏", RootItems = [Item("one"), Item("two")],
                Boxes = [new() { Name = "work", ShowFolderName = false, Collapsed = true, Items = [Item("inside-one"), Item("inside-two"), Item("inside-three")] },
                    new() { Name = "other", Items = [Item("other-one"), Item("other-two")] }],
                Cards = [new() { Type = "system.todo", Columns = 4, Rows = 2, Settings = JsonSerializer.SerializeToElement(new { text = "keep settings" }) }] }] };
            foreach (var board in state.Boards) DesktopDisplayRecovery.Pack(board, board.Id == "a" ? main : second, []);
            var source = state.Boards[1]; source.Paged = true;
            var one = DesktopGridActions.ItemKey(source.RootItems[0]); var two = DesktopGridActions.ItemKey(source.RootItems[1]);
            source.Grid!.Placements[one] = new(7, 5, 1, 1);
            DesktopPages.Add(source, false); DesktopPages.Forget(source, two); source.Grid!.Placements[two] = new(9, 6, 1, 1);
            source.IconGrid = new() { Columns = source.Grid.Columns, Rows = source.Grid.Rows, RefWidth = 1920, RefHeight = 1080 };
            source.SortSettings = new() { Mode = "custom", Descending = true };
            DesktopDisplayRecovery.Reconcile(state, [main, second]);
            DesktopDisplayRecovery.Reconcile(state, [main]); StateStore.Validate(state);
            return state;
        }
        DesktopDisplayRecord Memory(LayoutState state, Board board) => state.Displays!.Single(m => m.Id == board.Id);
        void Browse(LayoutState state, Board board)
        {
            var memory = Memory(state, board);
            var keys = DesktopDisplayRecovery.BrowseOrder(board, memory);
            DesktopDisplayRecovery.ReorderBrowse(state, board.Id, keys[^1], keys[0]);
            var box = board.Boxes[0]; var items = DesktopDisplayRecovery.BrowseOrder(board, memory, box.Id);
            DesktopDisplayRecovery.ReorderBrowse(state, board.Id, items[^1], items[0], box.Id);
        }
        LayoutState Restart(LayoutState state)
        {
            var store = new StateStore(Path.Combine(root, "browse-state-" + Guid.NewGuid().ToString("N")));
            store.Save(state); var reopened = new StateStore(store.DirectoryPath); var next = reopened.Load();
            Expect(!reopened.ReadOnly && Json(next) == Json(state), "Browse metadata did not survive a normal save/restart");
            return next;
        }

        foreach (string identity in new[] { "same", "geometry", "unknown-edid", "connector" })
            foreach (bool restart in new[] { false, true })
                check("browse-root-and-folder-preserve-pages-settings-and-anchors-" + identity + "-restart-" + restart, () => {
                    var state = Fixture(); var board = state.Boards[1]; var box = board.Boxes[0];
                    var original = StateStore.Copy(state).Boards[1]; string physicalOrder = Json(Memory(state, board).Order);
                    Browse(state, board);
                    Expect(Json(board) == Json(original) && ReferenceEquals(board.Boxes[0], box), "Browse changed/replaced a desktop object");
                    Expect(Json(Memory(state, board).Order) == physicalOrder && !Memory(state, board).Reordered, "Browse wrote reconnect ordering");
                    var savedRoot = DesktopDisplayRecovery.BrowseOrder(board, Memory(state, board)).ToArray();
                    var savedFolder = DesktopDisplayRecovery.BrowseOrder(board, Memory(state, board), box.Id).ToArray();
                    if (restart) state = Restart(state);
                    var screen = identity switch {
                        "geometry" => second with { Dpi = 192, PixelWidth = 2560, PixelHeight = 1440 },
                        "unknown-edid" => second with { HardwareIdentity = "" },
                        "connector" => second with { Id = "new-port" }, _ => second };
                    DesktopDisplayRecovery.Reconcile(state, [main, screen]); original.Id = screen.Id;
                    board = state.Boards.Single(b => b.Id == screen.Id);
                    Expect(Json(board) == Json(original), "Reconnect changed pages, active page, grid, cards or anchors");
                    DesktopDisplayRecovery.Reconcile(state, [main]);
                    Expect(DesktopDisplayRecovery.BrowseOrder(board, Memory(state, board)).SequenceEqual(savedRoot) &&
                        DesktopDisplayRecovery.BrowseOrder(board, Memory(state, board), box.Id).SequenceEqual(savedFolder), "Browse preference was lost or applied to desktop order");
                    StateStore.Validate(state);
                });

        foreach (bool restart in new[] { false, true })
            foreach (bool missingEdid in new[] { false, true })
                check("legacy-offline-reorder-migrates-without-repack-restart-" + restart + "-missing-edid-" + missingEdid, () => {
                    var state = Fixture(); var board = state.Boards[1]; string original = Json(board);
                    var memory = Memory(state, board); memory.Order.Reverse(); memory.Reordered = true; var saved = memory.Order.ToArray();
                    if (restart) state = Restart(state);
                    DesktopDisplayRecovery.Reconcile(state, [main, missingEdid ? second with { HardwareIdentity = "" } : second]);
                    board = state.Boards[1]; memory = Memory(state, board);
                    Expect(Json(board) == original && !memory.Reordered, "Legacy flag still repacked the desktop");
                    Expect(DesktopDisplayRecovery.BrowseOrder(board, memory).SequenceEqual(saved), "Legacy panel preference was discarded");
                    Expect(memory.Order.SequenceEqual(DesktopDisplayRecovery.Order(board, null)), "Legacy browser order still owns physical ordering");
                    StateStore.Validate(Restart(state));
                });

        foreach (bool newConnector in new[] { false, true })
            check("browse-does-not-suppress-genuine-display-replacement-new-connector-" + newConnector, () => {
                var state = Fixture(); var board = state.Boards[1]; Browse(state, board);
                string pages = Json(board.Pages!); var rootKey = DesktopGridActions.ItemKey(board.RootItems[0]);
                var replacement = second with { Id = newConnector ? "replacement-port" : second.Id, HardwareIdentity = newConnector ? "" : "replacement-hardware" };
                state = Restart(state); var notices = DesktopDisplayRecovery.Reconcile(state, [main, replacement]);
                board = state.Boards.Single(b => b.Id == replacement.Id);
                Expect(Json(board.Pages!) != pages && DesktopPages.Position(board, rootKey) != new GridRect(7, 5, 1, 1) &&
                    Memory(state, board).Hardware == replacement.HardwareIdentity && notices.Any(n => n.Contains("身份已变化", StringComparison.Ordinal)), "Genuine replacement was treated as a browse-only change");
                StateStore.Validate(state);
            });

        check("browse-preserves-unplaced-members-and-page-limit-across-restart-and-reconnect", () => {
            var state = Fixture(); var board = state.Boards[1];
            board.RootItems = Enumerable.Range(0, 4096).Select(i => Item("overflow-" + i)).ToList();
            var tiny = second with { Width = 320, Height = 240, PixelWidth = 320, PixelHeight = 240, Dpi = 384 };
            DesktopDisplayRecovery.Pack(board, tiny, []);
            Expect(board.Unplaced.Count > 0 && board.Pages!.Count == DesktopPages.MaximumPages, "Overflow fixture was not exercised");
            DesktopDisplayRecovery.Reconcile(state, [main]); Browse(state, board); string before = Json(board);
            state = Restart(state); DesktopDisplayRecovery.Reconcile(state, [main, second]);
            Expect(Json(state.Boards[1]) == before && DesktopDisplayRecovery.BrowseOrder(state.Boards[1], Memory(state, state.Boards[1])).Count == DesktopGridActions.Expected(state.Boards[1]).Count, "Reconnect repacked or dropped unplaced members");
            StateStore.Validate(state);
        });

        check("two-offline-displays-browse-independently-and-reconnect-one-at-a-time", () => {
            var state = Fixture();
            var board = new Board { Id = "c", Name = "副屏 2", RootItems = [Item("third-one"), Item("third-two")],
                Boxes = [new() { Name = "third-folder", Items = [Item("third-inside-one"), Item("third-inside-two")] }] };
            state.Boards.Add(board); DesktopDisplayRecovery.Pack(board, third, []);
            DesktopDisplayRecovery.Reconcile(state, [main, second, third]); DesktopDisplayRecovery.Reconcile(state, [main]);
            string secondBefore = Json(state.Boards[1]), thirdBefore = Json(board);
            Browse(state, state.Boards[1]); string otherPreference = Json(Memory(state, board));
            Browse(state, board);
            Expect(Json(Memory(state, state.Boards[1]).BrowseOrders!) != Json(Memory(state, board).BrowseOrders!) && otherPreference != Json(Memory(state, board)), "Display browsing scopes crossed");
            state = Restart(state); DesktopDisplayRecovery.Reconcile(state, [main, third]);
            Expect(Json(state.Boards[1]) == secondBefore && Json(state.Boards[2]) == thirdBefore &&
                DesktopDisplayRecovery.Offline(state, [main, third]).Single().Id == "b", "First reconnect changed another offline display");
            DesktopDisplayRecovery.Reconcile(state, [main, second, third]);
            Expect(Json(state.Boards[1]) == secondBefore && Json(state.Boards[2]) == thirdBefore, "Second reconnect reused the wrong display order");
            StateStore.Validate(state);
        });

        foreach (string kind in new[] { "root", "nested", "folder", "card" })
            foreach (bool extract in new[] { false, true })
                check("browse-does-not-undo-" + (extract ? "extract-" : "remove-") + kind, () => {
                    var state = Fixture(); var board = state.Boards[1]; var box = board.Boxes[0]; Browse(state, board);
                    string key = kind switch {
                        "root" => DesktopGridActions.ItemKey(board.RootItems[0]), "nested" => DesktopGridActions.ItemKey(box.Items[0]),
                        "folder" => DesktopGridActions.FolderKey(box), _ => DesktopCards.Key(board.Cards![0]) };
                    if (extract) DesktopDisplayRecovery.Extract(state, board.Id, key, kind == "nested" ? box.Id : null, state.Boards[0], 0, 4);
                    else {
                        if (kind == "root") board.RootItems.RemoveAt(0);
                        if (kind == "nested") box.Items.RemoveAt(0);
                        if (kind == "folder") board.Boxes.Remove(box);
                        if (kind == "card") DesktopCards.Remove(board, board.Cards![0].Id);
                        DesktopPages.Forget(board, key); DesktopGridActions.ReconcileBoard(board);
                    }
                    string actualSource = Json(board), actualDestination = Json(state.Boards[0]);
                    if (kind != "nested") Expect(!DesktopDisplayRecovery.BrowseOrder(board, Memory(state, board)).Contains(key), "Removed root remains in panel");
                    else Expect(!DesktopDisplayRecovery.BrowseOrder(board, Memory(state, board), box.Id).Contains(key), "Removed folder item remains in panel");
                    state = Restart(state); DesktopDisplayRecovery.Reconcile(state, [main, second]);
                    Expect(Json(state.Boards[1]) == actualSource && Json(state.Boards[0]) == actualDestination, "Reconnect undid a real membership change or moved a surviving anchor");
                    if (kind == "folder") Expect(Memory(state, state.Boards[1]).BrowseOrders?.ContainsKey(box.Id) != true, "Removed folder retains browser state");
                    if (extract) Expect(DesktopPages.Position(state.Boards[0], key) == new GridRect(0, 4, kind == "folder" ? box.Columns : kind == "card" ? 4 : 1, kind == "folder" ? box.Rows : kind == "card" ? 2 : 1), "Explicit destination was lost");
                    StateStore.Validate(state);
                });

        check("browse-does-not-revert-new-members-or-explicit-folder-transfer", () => {
            var state = Fixture(); var board = state.Boards[1]; Browse(state, board);
            var origin = board.Boxes[0]; var destination = board.Boxes[1]; var transferred = origin.Items[0];
            LayoutActions.Move(state, origin.Id, transferred.Target, destination.Id);
            var nested = Item("new-nested"); LayoutActions.Add(origin, [nested]);
            var rootItem = Item("new-root"); board.RootItems.Add(rootItem); DesktopGridActions.ReconcileBoard(board);
            string actual = Json(board); var memory = Memory(state, board);
            Expect(DesktopDisplayRecovery.BrowseOrder(board, memory)[^1] == DesktopGridActions.ItemKey(rootItem) &&
                DesktopDisplayRecovery.BrowseOrder(board, memory, origin.Id)[^1] == DesktopGridActions.ItemKey(nested), "New members were not appended to browsing");
            state = Restart(state); DesktopDisplayRecovery.Reconcile(state, [main, second]);
            Expect(Json(state.Boards[1]) == actual && state.Boards[1].Boxes[1].Items.Any(i => i.Target == transferred.Target), "Reconnect restored an obsolete folder snapshot");
            StateStore.Validate(state);
        });

        check("explicit-restore-after-browse-still-appends-physical-members-without-reordering-existing-pages", () => {
            var state = Fixture(); var source = state.Boards[1]; var destination = state.Boards[0]; Browse(state, source);
            string oldDestination = Json(destination.Pages!); var originalBox = source.Boxes[0]; string boxBefore = Json(originalBox);
            var expectedOrder = DesktopDisplayRecovery.Order(source, Memory(state, source)).ToArray();
            DesktopDisplayRecovery.RestoreTo(state, source.Id, main);
            Expect(state.Boards.Count == 1 && state.Displays!.All(m => m.Id != "b"), "Restore did not remove the source references");
            Expect(Json(destination.Pages!.Take(1)) == oldDestination &&
                destination.Pages!.Skip(1).SelectMany(p => p.Grid.Placements.Keys).SequenceEqual(expectedOrder), "Browse replaced existing pages or changed explicit restore packing");
            Expect(ReferenceEquals(destination.Boxes[0], originalBox) && Json(originalBox) == boxBefore, "Restore reset or reordered folder settings/members");
            StateStore.Validate(Restart(state));
        });

        foreach (string failure in new[] { "key", "before", "folder", "cross-folder", "connected" })
            check("stale-browse-rejected-atomically-" + failure, () => {
                var state = Fixture(); var board = state.Boards[1]; var box = board.Boxes[0];
                var keys = DesktopDisplayRecovery.BrowseOrder(board, Memory(state, board));
                string? folder = failure is "folder" or "cross-folder" ? failure == "folder" ? "missing-folder" : box.Id : null;
                string key = failure == "key" ? "missing" : failure == "cross-folder" ? DesktopGridActions.ItemKey(board.Boxes[1].Items[0]) : keys[^1];
                string before = failure == "before" ? "missing" : failure == "cross-folder" ? DesktopGridActions.ItemKey(box.Items[0]) : keys[0];
                if (failure == "connected") DesktopDisplayRecovery.Reconcile(state, [main, second]);
                string original = Json(state); bool failed = false;
                try { DesktopDisplayRecovery.ReorderBrowse(state, board.Id, key, before, folder); } catch (LayoutEditException) { failed = true; }
                Expect(failed && Json(state) == original, "Stale browse changed layout or metadata");
            });

        check("browse-noop-is-side-effect-free-and-readers-do-not-mutate-metadata", () => {
            var state = Fixture(); var board = state.Boards[1]; string before = Json(state); var memory = Memory(state, board);
            var keys = DesktopDisplayRecovery.BrowseOrder(board, memory);
            DesktopDisplayRecovery.ReorderBrowse(state, board.Id, keys[0], keys[0]);
            DesktopDisplayRecovery.BrowseItems(board.Boxes[0], memory);
            Expect(Json(state) == before && memory.BrowseOrders is null, "Read/noop allocated persistent browsing state");
        });

        foreach (string malformed in new[] { "scopes", "root-size", "folder-size", "duplicate", "null", "key-size", "scope-size", "blank-scope" })
            check("malformed-browse-metadata-rejected-" + malformed, () => {
                var state = Fixture(); var memory = Memory(state, state.Boards[1]); var scope = state.Boards[1].Boxes[0].Id;
                memory.BrowseOrders = new() { [""] = ["valid"] };
                switch (malformed) {
                    case "scopes": memory.BrowseOrders = Enumerable.Range(0, 102).ToDictionary(i => i.ToString(), _ => new List<string>()); break;
                    case "root-size": memory.BrowseOrders[""] = Enumerable.Range(0, 8193).Select(i => i.ToString()).ToList(); break;
                    case "folder-size": memory.BrowseOrders[scope] = Enumerable.Range(0, 2001).Select(i => i.ToString()).ToList(); break;
                    case "duplicate": memory.BrowseOrders[""] = ["duplicate", "duplicate"]; break;
                    case "null": memory.BrowseOrders[""] = null!; break;
                    case "key-size": memory.BrowseOrders[""] = [new string('x', 161)]; break;
                    case "scope-size": memory.BrowseOrders[new string('x', 161)] = []; break;
                    case "blank-scope": memory.BrowseOrders[" "] = []; break;
                }
                bool failed = false; try { StateStore.Validate(state); } catch (InvalidDataException) { failed = true; }
                Expect(failed, "Malformed browser state was accepted");
            });

        check("browse-prunes-removed-scopes-and-supports-all-100-folders-without-growing-past-model-bounds", () => {
            var state = Fixture(); var board = state.Boards[1];
            while (board.Boxes.Count < 100) { int i = board.Boxes.Count; board.Boxes.Add(new() { Name = "folder-" + i, Items = [Item("many-" + i + "-one"), Item("many-" + i + "-two")] }); }
            DesktopGridActions.ReconcileBoard(board);
            foreach (var box in board.Boxes) {
                var keys = box.Items.Select(DesktopGridActions.ItemKey).ToArray();
                DesktopDisplayRecovery.ReorderBrowse(state, board.Id, keys[^1], keys[0], box.Id);
            }
            var rootKeys = DesktopDisplayRecovery.BrowseOrder(board, Memory(state, board));
            DesktopDisplayRecovery.ReorderBrowse(state, board.Id, rootKeys[^1], rootKeys[0]);
            Expect(Memory(state, board).BrowseOrders!.Count == 101, "Valid folder scope limit was rejected");
            state = Restart(state); board = state.Boards[1]; board.Boxes.RemoveRange(0, 99); DesktopGridActions.ReconcileBoard(board);
            DesktopDisplayRecovery.Reconcile(state, [main]);
            var memory = Memory(state, board);
            Expect(memory.BrowseOrders!.Count == 2 && memory.BrowseOrders[""].Count == DesktopGridActions.Expected(board).Count, "Deleted members/scopes accumulated");
            StateStore.Validate(state);
        });

        check("real-recovery-snapshot-uses-browser-order-across-response-pages-and-folder-previews", () => {
            var state = Fixture(); var board = state.Boards[1]; var box = board.Boxes[0];
            for (int i = 0; i < 300; i++) { board.RootItems.Add(Item("paged-root-" + i)); box.Items.Add(Item("paged-nested-" + i)); }
            DesktopDisplayRecovery.Pack(board, second, []); DesktopDisplayRecovery.Reconcile(state, [main]); Browse(state, board);
            string physical = Json(board); var memory = Memory(state, board);
            foreach (string? folderId in new string?[] { null, box.Id }) {
                var expected = DesktopDisplayRecovery.BrowseOrder(board, memory, folderId).ToArray();
                var collected = new List<string>(); int offset = 0;
                do {
                    var view = Snapshot(state, [main], board.Id, folderId, offset);
                    var tiles = view.GetProperty("boards")[0].GetProperty("tiles");
                    collected.AddRange(tiles.EnumerateArray().Select(t => t.GetProperty("key").GetString()!));
                    Expect(tiles.GetArrayLength() <= 256 && view.GetProperty("total").GetInt32() == expected.Length, "Snapshot paging bounds changed");
                    if (folderId is null) {
                        var tile = tiles.EnumerateArray().FirstOrDefault(t => t.GetProperty("key").GetString() == DesktopGridActions.FolderKey(box));
                        if (tile.ValueKind == JsonValueKind.Object) Expect(tile.GetProperty("items").EnumerateArray().Select(t => t.GetProperty("key").GetString()!).SequenceEqual(DesktopDisplayRecovery.BrowseOrder(board, memory, box.Id).Take(9)), "Folder preview ignores browsing order");
                    }
                    offset = view.GetProperty("next").GetInt32();
                } while (offset >= 0);
                Expect(collected.SequenceEqual(expected), "Snapshot skipped/duplicated browser members across pages");
            }
            Expect(Json(board) == physical, "Projection mutated physical layout"); StateStore.Validate(state);
        });
    }

    // Exercise the actual production projection without constructing a controller,
    // renderer, watchers, IPC server or querying/changing the user's displays.
    private static JsonElement Snapshot(LayoutState state, List<Display> screens, string board, string? folder, int offset)
    {
        var controller = (AppController)RuntimeHelpers.GetUninitializedObject(typeof(AppController));
        typeof(AppController).GetField("<State>k__BackingField", Instance)!.SetValue(controller, state);
        typeof(AppController).GetField("<Screens>k__BackingField", Instance)!.SetValue(controller, screens);
        var runtime = (CompositionDesktopRuntime)RuntimeHelpers.GetUninitializedObject(typeof(CompositionDesktopRuntime));
        typeof(CompositionDesktopRuntime).GetField("controller", Instance)!.SetValue(runtime, controller);
        typeof(CompositionDesktopRuntime).GetField("catalog", Instance)!.SetValue(runtime, new DesktopCardCatalog([]));
        var value = typeof(CompositionDesktopRuntime).GetMethod("RecoveryView", Instance)!.Invoke(runtime, [board, folder, offset]);
        return JsonSerializer.SerializeToElement(value, new JsonSerializerOptions { PropertyNamingPolicy = JsonNamingPolicy.CamelCase });
    }
}
