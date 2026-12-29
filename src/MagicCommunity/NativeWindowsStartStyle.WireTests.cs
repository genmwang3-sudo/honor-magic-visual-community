using System.Buffers.Binary;
using System.Diagnostics;
using System.IO;
using System.IO.Pipes;
using System.Text;
using System.Text.Json;

namespace MagicCommunity;

internal static partial class NativeWindowsStartStyleTests
{
    private static readonly string OwnedSourceCommit = new('a', 40);
    private static readonly string OwnedTapFileName = "MagicWindowsStartStyleTap-" + OwnedSourceCommit + ".dll";
    internal static async Task<object> RunWire(string peerImage)
    {
        var results = new List<object>();
        void Check(string name, bool pass)
        {
            results.Add(new { name, pass });
            File.WriteAllText(Path.Combine(Path.GetDirectoryName(peerImage)!, "wire-progress.json"), JsonSerializer.Serialize(results));
            if (!pass) throw new InvalidOperationException(name);
        }
        async Task WithPeer(string mode, Func<NamedPipeServerStream, Process, string, Task> check)
        {
            string nonce = Guid.NewGuid().ToString("N"), pipeName = "Magic.WindowsStartStyle.Parent." + nonce;
            using var pipe = NativeWindowsStartStyleClient.CreateLocalPipe(pipeName);
            var info = new ProcessStartInfo(peerImage) { UseShellExecute = false, CreateNoWindow = true };
            foreach (string argument in new[] { "--peer", pipeName, nonce, mode }) info.ArgumentList.Add(argument);
            using var child = Process.Start(info) ?? throw new IOException("Owned peer failed to start.");
            using var exitObserver = Process.GetProcessById(child.Id);
            try { await check(pipe, child, nonce); }
            catch (Exception error) { throw new InvalidOperationException("Owned wire mode: " + mode, error); }
            finally { pipe.Dispose(); await exitObserver.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(9)); }
        }
        await WithPeer("normal", async (pipe, child, nonce) =>
        {
            using var deadline = new CancellationTokenSource(TimeSpan.FromSeconds(4));
            await using var client = await NativeWindowsStartStyleClient.Accept(pipe, child, peerImage, nonce, OwnedSourceCommit, OwnedTapFileName, deadline.Token);
            Check("actual helper PID, creation time, image, SID/session and hello authenticate", client.SessionEpoch == Epoch);
            var query = new NativeStartStyleRequest(Guid.NewGuid().ToString("N"), 1, Epoch, 1, "query", default, "medium", .8);
            var found = await client.Exchange(query, deadline.Token);
            Check("framed query proves the owned target", found.Target == OwnedTarget && NativeStartStyleStatus.Matches(query, found, 0));
            int states = 0; client.StateChanged += _ => states++;
            var apply = query with { Id = Guid.NewGuid().ToString("N"), Seq = 2, Operation = "apply", Target = found.Target };
            var applied = await client.Exchange(apply, deadline.Token);
            Check("async state before reply uses same actual pipe", states == 1 && NativeStartStyleStatus.Matches(apply, applied, 10));
            bool rejected = false;
            try { await client.Exchange(apply with { Id = Guid.NewGuid().ToString("N") }, deadline.Token); } catch (InvalidDataException) { rejected = true; }
            Check("outbound sequence cannot replay", rejected);
            var clear = apply with { Id = Guid.NewGuid().ToString("N"), Seq = 3, DesiredRevision = 2, Operation = "clear" };
            Check("clear requires exact terminal restoration counts", NativeStartStyleStatus.Restored(clear, await client.Exchange(clear, deadline.Token), 10));
            var stop = clear with { Id = Guid.NewGuid().ToString("N"), Seq = 4, Operation = "stop" };
            Check("stop uses same peer and exact target identity", NativeStartStyleStatus.Restored(stop, await client.Exchange(stop, deadline.Token), 10));
        });
        foreach (string mode in new[] { "bad-nonce", "wrong-image" })
            await WithPeer(mode, async (pipe, child, nonce) =>
            {
                using var deadline = new CancellationTokenSource(TimeSpan.FromSeconds(3));
                bool rejected = false;
                try
                {
                    await using var client = await NativeWindowsStartStyleClient.Accept(pipe, child,
                        mode == "wrong-image" ? peerImage + ".different" : peerImage, nonce, OwnedSourceCommit, OwnedTapFileName, deadline.Token);
                }
                catch (UnauthorizedAccessException) { rejected = true; }
                Check("real pipe rejects " + mode, rejected);
            });
        await WithPeer("normal", async (pipe, child, nonce) =>
        {
            using var deadline = new CancellationTokenSource(TimeSpan.FromSeconds(4));
            var client = await NativeWindowsStartStyleClient.Accept(pipe, child, peerImage, nonce, OwnedSourceCommit, OwnedTapFileName, deadline.Token);
            int connections = 0;
            await using var model = new NativeWindowsStartStyleCoordinator(_ => { connections++; return Task.FromResult<INativeWindowsStartStyleTransport>(client); }, () => OwnedTarget, _ => { });
            model.Configure(true, new("medium", .8)); await model.Idle;
            Check("production coordinator medium flows through actual pipe", model.State.Verified);
            model.Configure(true, new("high", .6)); await model.Idle;
            Check("production coordinator high updates same pipe", model.State.Verified && model.State.DesiredRevision == 2 && connections == 1);
            model.Configure(false, new("high", .6)); await model.Idle;
            Check("production coordinator clear retains authenticated pipe", model.State.Phase == "cleared" && connections == 1);
            await model.DisposeAsync();
            Check("production coordinator final stop confirms actual reply", model.State.Phase == "stopped");
        });
        foreach (string mode in new[] { "bad-epoch", "bad-source", "oversize", "silent", "disconnect" })
            await WithPeer(mode, async (pipe, child, nonce) =>
            {
                using var connectDeadline = new CancellationTokenSource(TimeSpan.FromSeconds(3));
                await using var client = await NativeWindowsStartStyleClient.Accept(pipe, child, peerImage, nonce, OwnedSourceCommit, OwnedTapFileName, connectDeadline.Token);
                var failed = new TaskCompletionSource<Exception>(TaskCreationOptions.RunContinuationsAsynchronously);
                client.Faulted += error => failed.TrySetResult(error);
                var query = new NativeStartStyleRequest(Guid.NewGuid().ToString("N"), 1, Epoch, 1, "query", default, "medium", .8);
                using var deadline = new CancellationTokenSource(TimeSpan.FromMilliseconds(mode == "silent" ? 160 : 2000));
                bool rejected = false;
                try { await client.Exchange(query, deadline.Token); }
                catch (Exception error) when (error is IOException or InvalidDataException or UnauthorizedAccessException or OperationCanceledException or ObjectDisposedException) { rejected = true; }
                var reason = await failed.Task.WaitAsync(TimeSpan.FromSeconds(2));
                Check("channel loss is observed without a later request: " + mode, mode == "disconnect" || rejected);
                var watch = Stopwatch.StartNew(); rejected = false;
                try { await client.Exchange(query with { Id = Guid.NewGuid().ToString("N"), Seq = 2 }, connectDeadline.Token); }
                catch (IOException) { rejected = true; }
                Check("dead pipe fails immediately instead of leaving old read: " + mode, rejected && watch.ElapsedMilliseconds < 500);
                Check("fault reports original boundary: " + mode, mode switch {
                    "bad-epoch" or "bad-source" => reason is UnauthorizedAccessException,
                    "oversize" => reason is InvalidDataException,
                    "silent" => reason is OperationCanceledException,
                    _ => reason is EndOfStreamException or IOException });
            });

        using (var own = Process.GetCurrentProcess())
        {
            ulong born = (ulong)own.StartTime.ToFileTimeUtc();
            Check("same owned process identity reads", NativeWindowsStartStyleIdentity.Matches(own.Id, born, peerImage));
            Check("same PID with wrong creation time is rejected", !NativeWindowsStartStyleIdentity.Matches(own.Id, born + 1, peerImage));
        }
        async Task FaultedJob(bool lateHandoff)
        {
            using var deadline = new CancellationTokenSource(TimeSpan.FromSeconds(4));
            string nonce = Guid.NewGuid().ToString("N"), name = "Magic.WindowsStartStyle.Parent." + nonce, gateName = "Magic.OwnedStart.FaultGate." + nonce;
            using var pipe = NativeWindowsStartStyleClient.CreateLocalPipe(name);
            using var faultGate = new NamedPipeServerStream(gateName, PipeDirection.Out, 1, PipeTransmissionMode.Byte, PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly);
            var gateConnected = faultGate.WaitForConnectionAsync(deadline.Token);
            var info = new ProcessStartInfo(peerImage) { UseShellExecute = false, CreateNoWindow = true };
            foreach (string arg in new[] { "--peer", name, nonce, "gated-fault", gateName }) info.ArgumentList.Add(arg);
            using var child = Process.Start(info) ?? throw new IOException("Owned gated peer did not start.");
            using var exitObserver = Process.GetProcessById(child.Id);
            using var job = NativeWindowsStartStyleJob.Assign(child, peerImage);
            await using var client = await NativeWindowsStartStyleClient.Accept(pipe, child, peerImage, nonce, OwnedSourceCommit, OwnedTapFileName, deadline.Token);
            await gateConnected;
            if (!lateHandoff) client.AttachHelperJob(job);
            var lost = new TaskCompletionSource<Exception>(TaskCreationOptions.RunContinuationsAsynchronously);
            client.Faulted += error => lost.TrySetResult(error);
            var query = new NativeStartStyleRequest(Guid.NewGuid().ToString("N"), 1, Epoch, 1, "query", default, "medium", .8);
            await client.Exchange(query, deadline.Token);
            Check("gated peer reaches idle before fault: " + lateHandoff, !lost.Task.IsCompleted && !exitObserver.HasExited);
            await faultGate.WriteAsync(new byte[] { 1 }, deadline.Token); await faultGate.FlushAsync(deadline.Token);
            Check("controlled idle frame failure arrives: " + lateHandoff, await lost.Task.WaitAsync(TimeSpan.FromSeconds(2)) is InvalidDataException);
            if (lateHandoff)
            {
                Check("job still belongs to caller before delayed handoff", !exitObserver.HasExited);
                bool rejected = false;
                try { client.AttachHelperJob(job); } catch (IOException) { rejected = true; }
                Check("handoff after failed Accept cannot retain the owned job", rejected);
            }
            await exitObserver.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(2));
            Check("idle failure closes helper job without Pump or Dispose: " + lateHandoff, exitObserver.HasExited);
        }
        await FaultedJob(lateHandoff: false);
        await FaultedJob(lateHandoff: true);
        Process WaitChild()
        {
            var info = new ProcessStartInfo(peerImage) { UseShellExecute = false, CreateNoWindow = true };
            info.ArgumentList.Add("--wait-for-job"); return Process.Start(info) ?? throw new IOException("Owned waiting child did not start.");
        }
        using (var child = WaitChild())
        {
            using var job = NativeWindowsStartStyleJob.Assign(child, peerImage);
            Check("helper-only job assigns verified owned child", !child.HasExited);
            job.Dispose(); job.Dispose();
            await child.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(2));
            Check("owner close terminates waiting owned child without polling", child.HasExited);
        }
        using (var child = WaitChild())
        {
            bool rejected = false;
            try { using var job = NativeWindowsStartStyleJob.AssignVerified(child, peerImage, new((nint)(-1))); }
            catch (System.ComponentModel.Win32Exception) { rejected = true; }
            await child.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(2));
            Check("actual invalid-job assignment denies helper and cleans owned child before apply", rejected && child.HasExited);
        }
        string ownerReport = Path.Combine(Path.GetDirectoryName(peerImage)!, "job-owner.json");
        var ownerInfo = new ProcessStartInfo(peerImage) { UseShellExecute = false, CreateNoWindow = true };
        foreach (string arg in new[] { "--job-owner", typeof(NativeWindowsStartStyleJob).Assembly.Location, ownerReport }) ownerInfo.ArgumentList.Add(arg);
        using (var owner = Process.Start(ownerInfo) ?? throw new IOException("Owned job parent did not start."))
        {
            await owner.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(4));
            using var report = JsonDocument.Parse(File.ReadAllText(ownerReport));
            int pid = report.RootElement.GetProperty("pid").GetInt32(); long born = report.RootElement.GetProperty("created").GetInt64();
            Check("own job parent exited without managed Dispose", owner.ExitCode == 0);
            Check("OS closes noninherited job on owner death", NativeTaskbarProcessIdentity.CheckOwner(pid, born, report.RootElement.GetProperty("image").GetString()!).CanRecover);
        }
        foreach (var invalid in new[] { new byte[] { 0, 0, 0, 0 }, new byte[] { 1, 64, 0, 0 } })
        {
            bool rejected = false;
            try { await NativeWindowsStartStyleClient.ReadFrame(new MemoryStream(invalid), CancellationToken.None); } catch (InvalidDataException) { rejected = true; }
            Check("length rejected before body allocation " + results.Count, rejected);
        }
        var image = ProfileImage("production");
        string commit = NativeWindowsStartStyleBuildProfile.Verify(new MemoryStream(image), "injector", "production", new('a', 40));
        Check("actual PE export RVAs yield matching immutable profile and UTF16 source", commit == new string('a', 40));
        foreach (string change in new[] { "fixture", "write", "execute", "forwarded", "role", "flags", "size", "decoy", "arch",
            "source-upper", "source-nonhex", "source-null", "source-missing", "source-forwarded", "source-mismatch" })
        {
            byte[] bad = (byte[])image.Clone();
            switch (change)
            {
                case "fixture": bad = ProfileImage("owned-fixture"); break;
                case "write": U32(bad, 0x1AC, 0xC0000040); break;
                case "execute": U32(bad, 0x1AC, 0x60000040); break;
                case "forwarded": U32(bad, 0x240, 0x1010); break;
                case "role": bad[0x358] = (byte)'x'; break;
                case "flags": U32(bad, 0x368, 1); break;
                case "size": U32(bad, 0x320, 119); break;
                case "decoy": bad[0x260] = (byte)'x'; break;
                case "arch": BinaryPrimitives.WriteUInt16LittleEndian(bad.AsSpan(0x84, 2), 0x14c); break;
                case "source-upper": bad[0x400] = (byte)'A'; break;
                case "source-nonhex": bad[0x400] = (byte)'g'; break;
                case "source-null": bad[0x450] = 1; break;
                case "source-missing": bad[0x290] = (byte)'x'; break;
                case "source-forwarded": U32(bad, 0x244, 0x1010); break;
                case "source-mismatch": bad[0x400] = (byte)'b'; break;
            }
            bool rejected = false;
            try { NativeWindowsStartStyleBuildProfile.Verify(new MemoryStream(bad), "injector", "production", new('a', 40)); }
            catch (Exception error) when (error is InvalidDataException or BadImageFormatException) { rejected = true; }
            Check("PE gate rejects " + change + " without loading code", rejected);
        }
        string tapName = "MagicWindowsStartStyleTap-" + new string('a', 40) + ".dll";
        Check("TAP selected only from one versioned manifest member", NativeWindowsStartStyleClient.SelectTap(new Dictionary<string, string> { [tapName] = "owned" }) == tapName);
        foreach (var names in new[] { Array.Empty<string>(), new[] { "MagicWindowsStartStyleTap.dll" },
            new[] { tapName, "MagicWindowsStartStyleTap-" + new string('b', 40) + ".dll" }, new[] { tapName.ToUpperInvariant() }, new[] { tapName.Replace(".dll", "-other.dll") },
            new[] { tapName.Replace(new string('a', 40), new string('g', 40)) }, new[] { tapName, "MagicWindowsStartStyleTap-../x.dll" } })
        {
            bool rejected = false;
            try { NativeWindowsStartStyleClient.SelectTap(names.ToDictionary(n => n, _ => "owned")); } catch (InvalidDataException) { rejected = true; }
            Check("TAP manifest zero/multiple/invalid member rejected " + results.Count, rejected);
        }
        return new { allPass = true, checks = results.Count, results, scope = "Owned protocol-only child processes, actual authenticated byte pipes and synthetic nonexecutable PE fixtures", actualStartOpened = false, targetInjected = false };
    }
    private static void U32(byte[] bytes, int at, uint value) => BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(at, 4), value);
    private static byte[] ProfileImage(string profile)
    {
        byte[] b = new byte[0x600];
        BinaryPrimitives.WriteUInt16LittleEndian(b, 0x5A4D); U32(b, 0x3C, 0x80); U32(b, 0x80, 0x4550);
        BinaryPrimitives.WriteUInt16LittleEndian(b.AsSpan(0x84), 0x8664); BinaryPrimitives.WriteUInt16LittleEndian(b.AsSpan(0x86), 1);
        BinaryPrimitives.WriteUInt16LittleEndian(b.AsSpan(0x94), 240); BinaryPrimitives.WriteUInt16LittleEndian(b.AsSpan(0x98), 0x20B);
        U32(b, 0xB8, 0x1000); U32(b, 0xBC, 0x200); U32(b, 0xD0, 0x2000); U32(b, 0xD4, 0x200); U32(b, 0x104, 16);
        U32(b, 0x108, 0x1000); U32(b, 0x10C, 40);
        Encoding.ASCII.GetBytes(".rdata").CopyTo(b, 0x188); U32(b, 0x190, 0x400); U32(b, 0x194, 0x1000);
        U32(b, 0x198, 0x400); U32(b, 0x19C, 0x200); U32(b, 0x1AC, 0x40000040);
        U32(b, 0x214, 2); U32(b, 0x218, 2); U32(b, 0x21C, 0x1040); U32(b, 0x220, 0x1048); U32(b, 0x224, 0x1050);
        U32(b, 0x240, 0x1100); U32(b, 0x244, 0x1200); U32(b, 0x248, 0x1060); U32(b, 0x24C, 0x1090);
        BinaryPrimitives.WriteUInt16LittleEndian(b.AsSpan(0x252), 1);
        Encoding.ASCII.GetBytes(NativeWindowsStartStyleBuildProfile.Export).CopyTo(b, 0x260);
        Encoding.ASCII.GetBytes(NativeWindowsStartStyleBuildProfile.SourceExport).CopyTo(b, 0x290);
        Encoding.Unicode.GetBytes(new string('a', 40)).CopyTo(b, 0x400);
        Encoding.ASCII.GetBytes("MAGIC_START_STYLE_PROFILE_V1").CopyTo(b, 0x300); U32(b, 0x320, 120); U32(b, 0x324, 1);
        Encoding.ASCII.GetBytes(NativeWindowsStartStyleBuildProfile.Protocol).CopyTo(b, 0x328); Encoding.ASCII.GetBytes(profile).CopyTo(b, 0x348);
        Encoding.ASCII.GetBytes("injector").CopyTo(b, 0x358); U32(b, 0x368, profile == "production" ? 0u : 1u);
        U32(b, 0x36C, profile == "production" ? 1u : 0u); U32(b, 0x370, 1); return b;
    }
}
