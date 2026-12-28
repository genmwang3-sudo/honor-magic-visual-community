using System.Diagnostics;
using System.IO;
using System.Reflection;
using System.Text.Json;

namespace MagicCommunity;

// Exercises the actual controller transaction boundaries with owned layouts/files.
// No renderer, Shell action, desktop visibility change or display hotplug occurs.
internal static class DesktopMonitorRuntimeTests
{
    private const BindingFlags Members = BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic;
    internal static object Run(string root)
    {
        string directory = Path.Combine(Path.GetFullPath(root), "artifacts", "monitor-runtime-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(directory);
        var checks = new List<object>();
        var failures = new List<string>();
        void Check(string name, bool condition)
        {
            checks.Add(new { name, pass = condition });
            if (!condition) failures.Add(name);
        }
        string Stamp(object? value) => JsonSerializer.Serialize(value, StateStore.Json);
        Display Screen(string id, bool primary, uint dpi = 96) =>
            new(id, id, "OWNED-" + id, primary ? 0 : 1920, 32, 1920, 1048, primary)
            { PixelX = primary ? 0 : 1920, PixelY = 0, PixelWidth = 1920, PixelHeight = 1080, Dpi = dpi, HardwareIdentity = "owned-hardware-" + id };
        var a = Screen("owned-a", true);
        var b = Screen("owned-b", false, 144);
        DesktopGrid Grid() => new() { Columns = 14, Rows = 9, NativeInitialized = true, Bounded = true };
        AppController Fixture(string name)
        {
            string path = Path.Combine(directory, name);
            Directory.CreateDirectory(path);
            DesktopItem Item(string filename)
            {
                string target = Path.Combine(path, filename);
                File.WriteAllText(target, "owned bytes " + filename);
                return new() { Name = filename, Target = target, FromDesktop = true };
            }
            var local = Item("main.txt");
            var remote = Item("secondary.txt");
            var card = new DesktopCard { Id = Guid.NewGuid().ToString("N"), Type = "system.clock", Columns = 2, Rows = 2, Settings = JsonSerializer.SerializeToElement(new { }) };
            var box = new Box { Id = "owned-box", Name = "Owned folder", Columns = 2, Rows = 2 };
            var main = new Board { Id = a.Id, Name = "Owned primary", RootItems = [local], Cards = [card], Pages = [new() { Id = "a-page", Grid = Grid() }], ActivePageId = "a-page", Paged = true };
            var secondary = new Board { Id = b.Id, Name = "Owned secondary", RootItems = [remote], Boxes = [box], Pages = [new() { Id = "b-page", Grid = Grid() }], ActivePageId = "b-page", Paged = false };
            main.Grid!.Placements[DesktopGridActions.ItemKey(local)] = new(5, 1, 1, 1);
            main.Grid.Placements[DesktopCards.Key(card)] = new(2, 3, 2, 2);
            secondary.Grid!.Placements[DesktopGridActions.ItemKey(remote)] = new(7, 5, 1, 1);
            secondary.Grid.Placements[DesktopGridActions.FolderKey(box)] = new(0, 0, 2, 2);
            var state = new LayoutState { SchemaVersion = 12, Revision = 1, Boards = [main, secondary] };
            DesktopDisplayRecovery.Reconcile(state, [a, b]);
            StateStore.Validate(state);
            var controller = new AppController(path);
            typeof(AppController).GetProperty("State", Members)!.SetValue(controller, state);
            controller.Screens.Clear(); controller.Screens.AddRange([a, b]);
            controller.Store.Save(state);
            return controller;
        }
        void Windows(AppController controller) => controller.Commit(state => DesktopMonitorLayout.SetMode(state, controller.Screens, "windows"), "Owned Windows mode");
        Board Board(AppController controller, string id) => controller.State.Boards.Single(row => row.Id == id);
        DesktopItem Remote(AppController controller) => controller.State.Boards.SelectMany(row => row.RootItems).Single(item => item.Name == "secondary.txt");
        string[] Targets(AppController controller) => controller.State.Boards.SelectMany(row => row.RootItems).Select(item => item.Target).OrderBy(value => value, StringComparer.OrdinalIgnoreCase).ToArray();

        var normal = Fixture("normal");
        string old = Stamp(Board(normal, b.Id));
        normal.ApplyDisplaySnapshot([a]);
        Check("default recovery mode retains secondary files and original page", Stamp(Board(normal, b.Id)) == old && DesktopMonitorLayout.Mode(normal.State) == "recovery");
        Check("default recovery uses the existing offline content view", DesktopDisplayRecovery.Offline(normal.State, normal.Screens).Single().Id == b.Id);

        var c = Fixture("windows");
        var paths = Targets(c);
        var originalMainKeys = DesktopGridActions.Expected(Board(c, a.Id)).Keys.ToHashSet(StringComparer.Ordinal);
        string MainAnchors() => Stamp(Board(c, a.Id).Pages!.Where(page => page.Id == "a-page").Select(page => new
        {
            page.Id, page.Grid.Columns, page.Grid.Rows,
            Placements = page.Grid.Placements.Where(row => originalMainKeys.Contains(row.Key)).ToDictionary(row => row.Key, row => row.Value)
        }).ToList());
        var mainPage = MainAnchors();
        var secondaryPage = Stamp(Board(c, b.Id).Pages);
        string mainActive = Board(c, a.Id).ActivePageId!;
        Windows(c);
        Check("mode selection passes through controller commit and store", DesktopMonitorLayout.Mode(c.Store.Load()) == "windows");
        c.ApplyDisplaySnapshot([a]);
        Check("disconnect publishes topology after the same layout transaction", c.Screens.Count == 1 && Board(c, a.Id).RootItems.Any(item => item.Name == "secondary.txt") && !Board(c, b.Id).RootItems.Any(item => item.Name == "secondary.txt"));
        Check("borrowing keeps a persisted return receipt", DesktopMonitorLayout.HasOpenLoans(c.State, b.Id) && DesktopMonitorLayout.HasOpenLoans(c.Store.Load(), b.Id));
        Check("connected main page and active page are not shuffled", MainAnchors() == mainPage && Board(c, a.Id).ActivePageId == mainActive);
        Check("secondary folder moves as one object and offline container vanishes", Board(c, a.Id).Boxes.Single().Id == "owned-box" && Board(c, b.Id).Boxes.Count == 0 && !DesktopDisplayRecovery.Offline(c.State,c.Screens).Any());
        Check("only one live reference exists and every file path is unchanged", Stamp(Targets(c)) == Stamp(paths) && paths.All(File.Exists));
        Check("loan has no unmanaged file I/O", File.ReadAllText(paths.Single(path => path.EndsWith("secondary.txt", StringComparison.Ordinal))) == "owned bytes secondary.txt");
        var stored = c.Store.Load();
        typeof(AppController).GetProperty("State", Members)!.SetValue(c, stored);
        c.ApplyDisplaySnapshot([a, b]);
        Check("persisted loan returns through actual topology callback", Board(c, b.Id).RootItems.Single().Name == "secondary.txt" && !DesktopMonitorLayout.HasOpenLoans(c.State));
        Check("return restores the exact original secondary page geometry", System.Text.Json.Nodes.JsonNode.DeepEquals(System.Text.Json.Nodes.JsonNode.Parse(secondaryPage), JsonSerializer.SerializeToNode(Board(c, b.Id).Pages, StateStore.Json)));
        Check("return preserves active main page and existing card", Board(c, a.Id).ActivePageId == mainActive && MainAnchors() == mainPage);
        long revision = c.State.Revision;
        c.ApplyDisplaySnapshot([a, b]);
        Check("repeat topology has no duplicate return or needless save", c.State.Revision == revision && Stamp(Targets(c)) == Stamp(paths));

        c.ApplyDisplaySnapshot([a]);
        string remote = Remote(c).Target;
        var enumerate = typeof(AppController).GetMethod("ApplyDesktopSnapshot", Members)!;
        var freshItems = c.State.Boards.SelectMany(board => board.RootItems).Select(item => new DesktopItem { Name = item.Name, Target = item.Target, FromDesktop = true }).ToList();
        var snapshot = new DesktopEnumerationSnapshot(freshItems, [], freshItems.Select(item => item.Target).ToHashSet(StringComparer.OrdinalIgnoreCase));
        enumerate.Invoke(c, [snapshot, "owned-enumeration", Stopwatch.StartNew()]);
        Check("ordinary enumeration preserves the existing loan instance", DesktopMonitorLayout.HasOpenLoans(c.State, b.Id) && Board(c, a.Id).RootItems.Any(item => item.Target == remote));
        // An authoritative missing-target set exercises removal without deleting any file.
        var remaining = freshItems.Where(item => item.Target != remote).ToList();
        enumerate.Invoke(c, [new DesktopEnumerationSnapshot(remaining, [], [], MissingRootTargets: [remote]), "owned-confirmed-missing", Stopwatch.StartNew()]);
        Check("confirmed removal clears its return receipt", !c.State.MonitorLayout!.Loans.Any(loan=>loan.Target==remote) && !Targets(c).Contains(remote));
        c.ApplyDisplaySnapshot([a, b]);
        Check("reconnect never resurrects a removed icon", !Targets(c).Contains(remote) && File.Exists(remote));

        var fail = Fixture("save-failure");
        Windows(fail);
        string stateBefore = Stamp(fail.State), screensBefore = Stamp(fail.Screens), bytesBefore = File.ReadAllText(fail.Store.FilePath);
        // File.Replace cannot replace its backup with an owned directory.
        string backup = fail.Store.BackupPath;
        if (File.Exists(backup)) File.Move(backup, backup + ".owned-preserved");
        Directory.CreateDirectory(backup);
        bool failed = false;
        try { fail.ApplyDisplaySnapshot([a]); } catch (Exception error) when (error is IOException or UnauthorizedAccessException) { failed = true; }
        Check("failed persistence does not publish new topology or live ownership", failed && Stamp(fail.State) == stateBefore && Stamp(fail.Screens) == screensBefore && File.ReadAllText(fail.Store.FilePath) == bytesBefore);

        var deferred = Fixture("deferred-registration");
        Windows(deferred);
        var raw = StateStore.Copy(deferred.State);
        var primary = raw.Boards.Single(board => board.Id == a.Id);
        primary.Pages = null; primary.ActivePageId = null; primary.Paged = false; primary.Grid = new() { Columns = 14, Rows = 9 };
        DesktopGridActions.ReconcileBoard(primary);
        typeof(AppController).GetProperty("State", Members)!.SetValue(deferred, raw);
        deferred.Store.Save(raw);
        deferred.ApplyDisplaySnapshot([a]);
        Check("offline icons remain at origin until primary registration is ready", Board(deferred, b.Id).RootItems.Single().Name == "secondary.txt" && !DesktopMonitorLayout.HasOpenLoans(deferred.State));
        var third = Screen("owned-c", false, 192);
        string deferredOrigin = Stamp(Board(deferred, b.Id).Pages);
        deferred.ApplyDisplaySnapshot([a, third]);
        Check("unregistered defer cannot guess a different screen as the file origin", Board(deferred, b.Id).RootItems.Single().Name == "secondary.txt" &&
            Stamp(Board(deferred, b.Id).Pages) == deferredOrigin && !Board(deferred, third.Id).RootItems.Any(item => item.Name == "secondary.txt"));
        deferred.Commit(state => DesktopPages.Initialize(state, state.Boards.Single(board => board.Id == a.Id), new(0, 0, 96, 96, 1, 14, 9), true), "Owned registration");
        Check("actual registration commit retries deferred lending", Board(deferred, a.Id).RootItems.Any(item => item.Name == "secondary.txt") && DesktopMonitorLayout.HasOpenLoans(deferred.State, b.Id));
        deferred.Commit(state => DesktopMonitorLayout.SetMode(state, deferred.Screens, "recovery"), "Owned recovery mode");
        Check("switching back returns files to the offline origin in one transaction", DesktopMonitorLayout.Mode(deferred.Store.Load()) == "recovery" && Board(deferred, b.Id).RootItems.Single().Name == "secondary.txt" && !DesktopMonitorLayout.HasOpenLoans(deferred.State));

        var overflow=Fixture("content-overflow-notice");var overflowState=StateStore.Copy(overflow.State);
        var overflowMain=overflowState.Boards.Single(board=>board.Id==a.Id);var overflowSource=overflowState.Boards.Single(board=>board.Id==b.Id);
        overflowMain.Grid!.Columns=4;overflowMain.Grid.Rows=2;overflowMain.Paged=false;
        overflowMain.Grid.Placements[DesktopGridActions.ItemKey(overflowMain.RootItems[0])]=new(0,0,1,1);
        overflowMain.Grid.Placements[DesktopCards.Key(overflowMain.Cards![0])]=new(2,0,2,2);
        var overflowCard=new DesktopCard{Id=Guid.NewGuid().ToString("N"),Type="system.clock",Columns=2,Rows=2,Settings=JsonSerializer.SerializeToElement(new{sample="preserve"})};
        overflowSource.Cards=[overflowCard];overflowSource.Grid!.Placements[DesktopCards.Key(overflowCard)]=new(3,0,2,2);
        StateStore.Validate(overflowState);typeof(AppController).GetProperty("State",Members)!.SetValue(overflow,overflowState);overflow.Store.Save(overflowState);Windows(overflow);
        int noticeCount=0;string notice="";overflow.MonitorLayoutNotice+=text=>{noticeCount++;notice=text;};
        overflow.ApplyDisplaySnapshot([a]);
        Check("mixed file folder card overflow uses persisted next page and one notice",noticeCount==1&&notice.Contains("后续页面",StringComparison.Ordinal)&&
            Board(overflow,a.Id).Pages!.Count==2&&Board(overflow,a.Id).Paged&&Board(overflow,a.Id).Cards!.Count==2&&Board(overflow,a.Id).Boxes.Count==1&&
            !DesktopDisplayRecovery.Offline(overflow.State,overflow.Screens).Any()&&overflow.Store.Load().SchemaVersion==15);
        long overflowRevision=overflow.State.Revision;overflow.ApplyDisplaySnapshot([a]);overflow.SetStatus("unrelated owned status");
        Check("repeat topology and ordinary state event do not repeat overflow notice",noticeCount==1&&overflow.State.Revision==overflowRevision);
        overflow.ApplyDisplaySnapshot([a,b]);
        Check("mixed content controller reconnect restores card folder and paging preference",Board(overflow,b.Id).Cards!.Single().Settings.GetProperty("sample").GetString()=="preserve"&&
            Board(overflow,b.Id).Boxes.Single().Id=="owned-box"&&Board(overflow,a.Id).Pages!.Count==1&&!Board(overflow,a.Id).Paged&&!DesktopMonitorLayout.HasOpenLoans(overflow.State)&&noticeCount==1);

        void HoldEnumeration(AppController owner, bool busy) => typeof(AppController).GetField("windowsFolderBusy", Members)!.SetValue(owner, busy);
        string PreserveOwnedFile(AppController owner, string source, string name)
        {
            string folder = Path.Combine(owner.Root, "owned-shell-outcome");
            Directory.CreateDirectory(folder);
            string destination = Path.GetFullPath(Path.Combine(folder, name));
            string allowed = Path.GetFullPath(directory).TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
            if (!Path.GetFullPath(source).StartsWith(allowed, StringComparison.OrdinalIgnoreCase) || !destination.StartsWith(allowed, StringComparison.OrdinalIgnoreCase))
                throw new InvalidDataException("Owned file outcome escaped fixture root.");
            File.Move(source, destination, false);
            return destination;
        }
        foreach (string action in new[] { "recycle", "external-drag", "rename" })
        {
            var journal = Fixture("journal-" + action);
            Windows(journal); journal.ApplyDisplaySnapshot([a]);
            string source = Remote(journal).Target;
            var intent = action == "external-drag" ? DesktopFileChanges.PrepareExternalDrag(journal.Root, source) :
                DesktopFileChanges.Prepare(journal.Root, action, source, null, action == "rename" ? "renamed.txt" : null);
            if (action == "rename") File.Move(source, intent.Destination!, false);
            else PreserveOwnedFile(journal, source, "preserved-" + action + ".txt");
            // Only suppress this fixture's follow-up namespace enumeration; the
            // production recovery/save path below still runs without substitutes.
            HoldEnumeration(journal, true);
            bool recovered = false;
            try
            {
                if (action == "external-drag") journal.FinishNativeDrag(intent.Id);
                else journal.RecoverShellChanges();
                recovered = true;
            }
            catch (Exception error) when (error is InvalidDataException or InvalidOperationException or IOException)
            {
                File.WriteAllText(Path.Combine(journal.Root, "expected-path-failure.txt"), error.ToString());
            }
            HoldEnumeration(journal, false);
            string journalPath = Path.Combine(journal.Root, "data", "shell-changes", intent.Id + ".json");
            Check(action + " uses actual controller journal/save entry", recovered && !File.Exists(journalPath));
            if (action == "rename")
            {
                Check("known rename preserves the loan through persisted recovery", recovered && DesktopMonitorLayout.HasOpenLoans(journal.Store.Load(), b.Id) &&
                    Board(journal, a.Id).RootItems.Any(item => item.Target == intent.Destination));
                if (recovered)
                {
                    journal.ApplyDisplaySnapshot([a, b]);
                    Check("known renamed icon returns to its old cell under the new target", Board(journal, b.Id).RootItems.Single().Target == intent.Destination &&
                        DesktopPages.Position(Board(journal, b.Id), DesktopGridActions.ItemKey(new() { Target = intent.Destination! })) == new GridRect(7, 5, 1, 1));
                }
            }
            else Check(action + " clears missing owner before save without resurrecting it", recovered && !journal.Store.Load().MonitorLayout!.Loans.Any(loan=>loan.Target==source) &&
                !Targets(journal).Contains(source));
        }

        var invalid = Fixture("invalid-topology");
        Windows(invalid);
        string invalidBefore = Stamp(invalid.State), invalidScreens = Stamp(invalid.Screens);
        invalid.ApplyDisplaySnapshot([a, a]); invalid.ApplyDisplaySnapshot([]);
        Check("ambiguous and empty topology never changes state or published screens", Stamp(invalid.State) == invalidBefore && Stamp(invalid.Screens) == invalidScreens);
        return new { allPass = failures.Count == 0, count = checks.Count, failures, checks, directory, scope = "Owned controller/store/enumeration and synthetic display snapshots only; no real display disconnect, renderer, Explorer mutation or user layout." };
    }
}
