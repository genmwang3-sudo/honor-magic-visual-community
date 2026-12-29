using MagicCommunity;
using System.Diagnostics;
using System.Security.Cryptography;
using System.Runtime.InteropServices;
using System.Reflection;
using System.Text.Json;
using OwnerState = MagicCommunity.NativeTaskbarProcessIdentity.OwnerState;
internal static class TaskbarChecks
{
    internal static async Task Run(string guard,string directory,Dictionary<string,bool> checks)
    {
        await CheckRecovery(Path.Combine(directory,"owned-lease"),checks);
        string hash=Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(guard)));
        void Check(string name,bool pass){checks[name]=pass;if(!pass)throw new InvalidDataException(name);}
        async Task Visible(IntPtr window,bool value){var clock=Stopwatch.StartNew();while(IsWindowVisible(window)!=value&&clock.ElapsedMilliseconds<2000)await Task.Delay(10);if(IsWindowVisible(window)!=value)throw new TimeoutException("Owned guard fixture visibility differs");}
        Check("taskbar-restoration-preserves-user-settings",!NativeTaskbarRecovery.ShouldRestore(0,1,1,true)&&!NativeTaskbarRecovery.ShouldRestore(0,1,0,false)&&NativeTaskbarRecovery.ShouldRestore(0,1,1,false));
        const string acquiringAlignment = """{"phase":"alignment-acquiring"}""";
        Check("taskbar-alignment-restores-interrupted-lease",
            NativeTaskbarRecovery.HasAlignmentLease([acquiringAlignment, "{partial"]));
        Check("taskbar-alignment-respects-user-change",
            !NativeTaskbarRecovery.HasAlignmentLease([acquiringAlignment, """{"phase":"alignment-user-changed"}"""]));
        Check("taskbar-alignment-preserves-old-journal-and-normal-exit",
            !NativeTaskbarRecovery.HasAlignmentLease(["""{"phase":"ready"}"""]) &&
            !NativeTaskbarRecovery.HasAlignmentLease([acquiringAlignment, """{"phase":"alignment-released"}"""]));
        Directory.CreateDirectory(directory);
        string journal=Path.Combine(directory,"owned-outcome-check.jsonl");
        File.WriteAllText(journal,"{\"userChanged\":false}\n");Check("taskbar-journal-unchanged-outcome-readable",!NativeTaskbarRecovery.UserChanged(journal));
        File.AppendAllText(journal,"{\"userChanged\":true}\n{incomplete");Check("taskbar-journal-preserves-user-change-before-partial-record",NativeTaskbarRecovery.UserChanged(journal));
        using(var large=new FileStream(journal,FileMode.Create,FileAccess.Write))large.SetLength(2*1024*1024);
        Check("taskbar-oversized-history-preserves-preferences-without-blocking",NativeTaskbarRecovery.UserChanged(journal)&&!NativeTaskbarRecovery.ShouldRestore(0,1,1,NativeTaskbarRecovery.UserChanged(journal)));
        File.AppendAllText(journal, "\n" + """{"temporaryAutohide":true,"userChanged":false}""" + "\n{partial");
        Check("taskbar-interrupted-reveal-restores-original-autohide",
            NativeTaskbarRecovery.AppbarOutcome(journal) == (false, true) &&
            NativeTaskbarRecovery.ShouldRestore(1, 1, 0, false, true) &&
            NativeTaskbarRecovery.ShouldRestore(3, 3, 2, false, true));
        Check("taskbar-reveal-restoration-leaves-external-changes",
            !NativeTaskbarRecovery.ShouldRestore(1, 1, 2, false, true) &&
            !NativeTaskbarRecovery.ShouldRestore(1, 1, 0, true, true) &&
            !NativeTaskbarRecovery.ShouldRestore(0, 1, 0, false, true));
        File.AppendAllText(journal, "\n" + """{"temporaryAutohide":false,"userChanged":true}""" + "\n");
        Check("taskbar-released-reveal-survives-long-journal", NativeTaskbarRecovery.AppbarOutcome(journal) == (true, false));
        var logsBefore=Directory.GetFiles(directory,"taskbar-*.jsonl").ToHashSet(StringComparer.OrdinalIgnoreCase);
        using var fixture=new Fixture("MagicGuardFixture-");await Visible(fixture.Window,true);
        using var visibilityChanged = new SemaphoreSlim(0);
        await using(var lease=await NativeTaskbarLease.Start(guard,hash,Environment.ProcessId,Environment.ProcessId,DateTimeOffset.UtcNow.AddSeconds(25),directory,
            fixtureWindow:fixture.Window,onVisibilityChanged:()=>visibilityChanged.Release()))
        {
            await Visible(fixture.Window,false);Check("taskbar-guard-fixture-hidden-after-ready",true);
            ShowWindowAsync(fixture.Window,4);await Task.Delay(100);await Visible(fixture.Window,false);Check("taskbar-guard-rehides-owned-window-on-external-show",true);
            lease.RevealWindowsEntry();await Visible(fixture.Window,true);Check("taskbar-guard-explicit-native-entry-can-be-revealed",true);
            Check("taskbar-dock-observes-the-reveal-event",await visibilityChanged.WaitAsync(2000)&&lease.WindowsEntryVisible);
            await Task.Delay(8300);await Visible(fixture.Window,false);
            Check("taskbar-dock-observes-the-timeout-event",await visibilityChanged.WaitAsync(2000)&&!lease.WindowsEntryVisible);
            string outcome=Directory.GetFiles(directory,"taskbar-*.jsonl").Single(path=>!logsBefore.Contains(path));
            long bytesBefore=new FileInfo(outcome).Length;
            using(var process=Process.GetProcessById(lease.ProcessId)){
                var cpu=process.TotalProcessorTime;await Task.Delay(300);process.Refresh();
                Check("taskbar-reveal-timeout-does-not-spin-or-flood-log",lease.IsAlive&&new FileInfo(outcome).Length-bytesBefore<4096&&process.TotalProcessorTime-cpu<TimeSpan.FromMilliseconds(150));
            }
            using(var log=new StreamReader(new FileStream(outcome,FileMode.Open,FileAccess.Read,FileShare.ReadWrite)))
                Check("taskbar-reveal-timeout-hidden-once",log.ReadToEnd().Split('\n').Count(line=>line.Contains("\"phase\":\"hidden\""))==1);
            lease.RevealWindowsEntry();await Visible(fixture.Window,true);Check("taskbar-reveal-can-rearm-after-timeout",true);
            Check("taskbar-dock-observes-the-rearmed-reveal",await visibilityChanged.WaitAsync(2000)&&lease.WindowsEntryVisible);
            lease.HideWindowsEntry();await Visible(fixture.Window,false);
            Check("taskbar-dock-observes-explicit-hide",await visibilityChanged.WaitAsync(2000)&&!lease.WindowsEntryVisible);
        }
        await Visible(fixture.Window,true);Check("taskbar-guard-normal-stop-restores-fixture",true);
        using(var renderer=StartOwnedWaiter())
        {
            try { await using(var lease=await NativeTaskbarLease.Start(guard,hash,renderer.Id,Environment.ProcessId,DateTimeOffset.UtcNow.AddSeconds(10),directory,fixtureWindow:fixture.Window)){await Visible(fixture.Window,false);renderer.Kill();await renderer.WaitForExitAsync();await Visible(fixture.Window,true);Check("taskbar-guard-renderer-exit-restores-fixture",true);} }
            finally {if(!renderer.HasExited){renderer.Kill();await renderer.WaitForExitAsync();}}
        }
        using(var backend=StartOwnedWaiter())
        {
            try { await using(var lease=await NativeTaskbarLease.Start(guard,hash,Environment.ProcessId,backend.Id,DateTimeOffset.UtcNow.AddSeconds(10),directory,fixtureWindow:fixture.Window)){await Visible(fixture.Window,false);backend.Kill();await backend.WaitForExitAsync();await Visible(fixture.Window,true);Check("taskbar-guard-backend-exit-restores-fixture",true);} }
            finally {if(!backend.HasExited){backend.Kill();await backend.WaitForExitAsync();}}
        }
        bool nullRejected=false;try{await using var invalid=await NativeTaskbarLease.Start(guard,hash,Environment.ProcessId,Environment.ProcessId,null,directory,fixtureWindow:fixture.Window);}catch(InvalidDataException){nullRejected=true;}Check("taskbar-no-deadline-requires-explicit-continuous-mode",nullRejected);
        int interrupted=0;
        await using(var lease=await NativeTaskbarLease.Start(guard,hash,Environment.ProcessId,Environment.ProcessId,null,directory,()=>Interlocked.Exchange(ref interrupted,1),fixture.Window,continuous:true))
        {
            await Visible(fixture.Window,false);await Task.Delay(2300);Check("taskbar-continuous-has-no-deadline-exit",lease.IsAlive&&Volatile.Read(ref interrupted)==0&&!IsWindowVisible(fixture.Window));
        }
        await Visible(fixture.Window,true);Check("taskbar-continuous-normal-stop-restores",true);
        using(var renderer=StartOwnedWaiter())
        {
            try{await using var lease=await NativeTaskbarLease.Start(guard,hash,renderer.Id,Environment.ProcessId,null,directory,fixtureWindow:fixture.Window,continuous:true);await Visible(fixture.Window,false);renderer.Kill();await renderer.WaitForExitAsync();await Visible(fixture.Window,true);Check("taskbar-continuous-renderer-death-restores",true);}
            finally{if(!renderer.HasExited){renderer.Kill();await renderer.WaitForExitAsync();}}
        }
        int expired=0;await using(var lease=await NativeTaskbarLease.Start(guard,hash,Environment.ProcessId,Environment.ProcessId,DateTimeOffset.UtcNow.AddSeconds(2),directory,()=>Interlocked.Exchange(ref expired,1),fixture.Window)){await Visible(fixture.Window,false);await Task.Delay(2300);await Visible(fixture.Window,true);Check("taskbar-guard-acceptance-deadline-restores-and-signals",Volatile.Read(ref expired)==1);}
    }
    internal static async Task CheckRecovery(string directory, Dictionary<string, bool> checks)
    {
        Directory.CreateDirectory(directory);
        string journal = Path.Combine(directory, "lease.json");
        string guardLog = Path.Combine(directory, "owned-taskbar.jsonl");
        void Check(string name, bool pass)
        {
            checks[name] = pass;
            if (!pass) throw new InvalidDataException(name);
        }
        void Record(int ownerPid, long created, string image, bool active = true) =>
            File.WriteAllText(journal, JsonSerializer.Serialize(new {
                SchemaVersion = 1, Active = active, OwnerPid = ownerPid, OwnerCreated = created,
                OwnerImage = image, OriginalState = 1, LeasedState = 1, Windows = Array.Empty<object>(),
                GuardLog = guardLog
            }));
        bool Active() => JsonSerializer.Deserialize<JsonElement>(File.ReadAllBytes(journal)).GetProperty("Active").GetBoolean();
        NativeTaskbarProcessIdentity.OwnerCheck Inspect()
        {
            NativeTaskbarProcessIdentity.OwnerCheck? observed = null;
            NativeTaskbarRecovery.RecoverStale(directory, value => observed = value);
            return observed ?? throw new InvalidDataException("Active lease did not report its owner");
        }
        NativeTaskbarProcessIdentity.OwnerCheck ExpectBlocked()
        {
            try { NativeTaskbarRecovery.Begin(directory, guardLog); }
            catch (NativeTaskbarRecovery.LeaseUnavailable blocked) { return blocked.Owner; }
            throw new InvalidDataException("An unresolved lease allowed takeover");
        }
        bool ReportMatches(NativeTaskbarProcessIdentity.OwnerCheck observed, string status, int error)
        {
            var details = JsonSerializer.SerializeToElement(observed.Diagnostic("startup-recovery"));
            return details.GetProperty("ownerPid").GetInt32() == observed.OwnerPid
                && details.GetProperty("status").GetString() == status
                && details.GetProperty("win32Error").GetInt32() == error
                && details.GetProperty("stage").GetString()?.Length > 0;
        }

        int pid = Environment.ProcessId;
        Check("taskbar-owner-current-process-readable",
            NativeTaskbarProcessIdentity.TryRead(pid, out var current, out _));
        Record(pid, current.Created, current.Image);
        byte[] runningJournal = File.ReadAllBytes(journal);
        var running = Inspect();
        Check("taskbar-lease-running-owner-preserved",
            running.State == OwnerState.Running && ReportMatches(running, "running", 0)
            && ExpectBlocked() == running && runningJournal.SequenceEqual(File.ReadAllBytes(journal)));

        Record(pid, current.Created - 1, current.Image);
        var reused = Inspect();
        Check("taskbar-lease-reused-pid-recovered", reused.State == OwnerState.PidReused
            && ReportMatches(reused, "pid-reused", 0) && !Active());
        bool inspectedAgain = false;
        NativeTaskbarRecovery.RecoverStale(directory, _ => inspectedAgain = true);
        Check("taskbar-lease-recovery-idempotent", !inspectedAgain && !Active());

        Record(pid, current.Created, current.Image + ".different");
        Check("taskbar-lease-image-mismatch-recovered", Inspect().State == OwnerState.PidReused && !Active());

        using (var child = StartOwnedWaiter())
        {
            int childPid = child.Id;
            Check("taskbar-owner-fixture-readable", NativeTaskbarProcessIdentity.TryRead(childPid, out var owner, out _));
            child.Kill();
            using var exitTimeout = new CancellationTokenSource(TimeSpan.FromSeconds(5));
            await child.WaitForExitAsync(exitTimeout.Token);
            Record(childPid, owner.Created, owner.Image);
            var exited = Inspect();
            Check("taskbar-lease-exited-owner-recovered", exited.State == OwnerState.Exited
                && exited.Win32Error is 0 or 87 && ReportMatches(exited, "exited", exited.Win32Error) && !Active());
        }

        // Windows rejects OpenProcess for the System process even with the
        // limited query handle used for normal startup.
        Record(4, current.Created, current.Image);
        var protectedReuse = Inspect();
        Check("taskbar-lease-protected-reused-pid-confirmed-by-snapshot", protectedReuse.State == OwnerState.PidReused
            && ReportMatches(protectedReuse, "pid-reused", 5) && protectedReuse.Stage == "process-snapshot-image" && !Active());

        Record(4, current.Created, Path.Combine(directory, "System"));
        byte[] unknownJournal = File.ReadAllBytes(journal);
        var unreadable = Inspect();
        Check("taskbar-lease-query-denied-preserved", unreadable.State == OwnerState.QueryFailed
            && ReportMatches(unreadable, "identity-query-failed", 5)
            && ExpectBlocked() == unreadable && unknownJournal.SequenceEqual(File.ReadAllBytes(journal)));

        Record(0, current.Created, current.Image);
        var invalid = Inspect();
        Check("taskbar-lease-invalid-pid-is-unknown", invalid.State == OwnerState.QueryFailed && Active());

        int attempts = 0;
        var acquired = await NativeTaskbarRecovery.WaitForAvailable(() =>
        {
            if (++attempts == 1) throw new NativeTaskbarRecovery.LeaseUnavailable(running);
            return journal;
        }, timeoutMs: 2000);
        Check("taskbar-running-owner-can-hand-off-during-startup", attempts == 2 && acquired == journal);
        bool preservedError = false;
        try
        {
            await NativeTaskbarRecovery.WaitForAvailable(
                () => throw new NativeTaskbarRecovery.LeaseUnavailable(unreadable), timeoutMs: 0);
        }
        catch (NativeTaskbarRecovery.LeaseUnavailable blocked) { preservedError = blocked.Owner == unreadable; }
        Check("taskbar-startup-timeout-keeps-owner-and-win32-error", preservedError);

        using var cancelled = new CancellationTokenSource();
        cancelled.Cancel();
        bool stopped = false;
        try { await NativeTaskbarRecovery.WaitForAvailable(() => throw new InvalidOperationException(), cancelled.Token); }
        catch (OperationCanceledException) { stopped = true; }
        Check("taskbar-startup-recovery-honors-cancellation", stopped);
    }

    private static Process StartOwnedWaiter(){var start=new ProcessStartInfo(Environment.ProcessPath!){UseShellExecute=false,CreateNoWindow=true};start.ArgumentList.Add(Assembly.GetExecutingAssembly().Location);start.ArgumentList.Add("--guard-owned-wait");return Process.Start(start)!;}
    [DllImport("user32.dll")]private static extern bool ShowWindowAsync(IntPtr h,int mode);
    [DllImport("user32.dll")]private static extern bool IsWindowVisible(IntPtr window);
}
