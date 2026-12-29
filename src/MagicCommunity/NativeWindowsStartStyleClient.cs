using System.Buffers.Binary;
using System.ComponentModel;
using System.Collections.Concurrent;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.IO.Pipes;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Security.Principal;
using System.Text;
using System.Text.Json;
using Microsoft.Win32.SafeHandles;

namespace MagicCommunity;

internal sealed class NativeWindowsStartStyleClient : INativeWindowsStartStyleTransport
{
    internal const int FrameLimit = 16384;
    private readonly NamedPipeServerStream pipe;
    private readonly Process child;
    private readonly string nonce;
    private readonly string sourceCommit, tapFileName;
    private NativeWindowsStartStyleJob? helperJob;
    private readonly CancellationTokenSource lifetime = new();
    private readonly SemaphoreSlim serial = new(1, 1);
    private sealed record Pending(NativeStartStyleRequest Request, TaskCompletionSource<NativeStartStyleReply> Completion);
    private readonly ConcurrentDictionary<string, NativeStartStyleRequest> offered = new(StringComparer.Ordinal);
    private Pending? pending;
    private Task reader = Task.CompletedTask;
    private int disposed;
    private Exception? failure;
    private ulong lastSequence;
    public string SessionEpoch { get; private set; } = "";
    public event Action<NativeStartStyleReply>? StateChanged;
    public event Action<Exception>? Faulted;
    private NativeWindowsStartStyleClient(NamedPipeServerStream pipe, Process child, string nonce, string sourceCommit, string tapFileName)
    { this.pipe = pipe; this.child = child; this.nonce = nonce; this.sourceCommit = sourceCommit; this.tapFileName = tapFileName; }

    internal static async Task<INativeWindowsStartStyleTransport> Start(NativeSystemDeployment deployment, CancellationToken cancellation)
    {
        const string helperName = "MagicStartStyleInjector.exe";
        string root = Path.GetFullPath(deployment.CodeDirectory).TrimEnd(Path.DirectorySeparatorChar);
        string parentImage = Environment.ProcessPath ?? throw new IOException("Start style parent image is unavailable.");
        if (!StringComparer.OrdinalIgnoreCase.Equals(Path.GetDirectoryName(parentImage), root) ||
            !StringComparer.OrdinalIgnoreCase.Equals(Path.GetFileName(parentImage), "MagicCommunity.exe"))
            throw new NotSupportedException("Start style requires the verified installed application host.");
        if (!deployment.Files.TryGetValue(helperName, out string? helperHash))
            throw new FileNotFoundException("Windows Start material components are not in this deployment.");
        string tapName = SelectTap(deployment.Files), tapHash = deployment.Files[tapName];
        string sourceCommit = tapName.Substring("MagicWindowsStartStyleTap-".Length, 40);
        string helper = Path.Combine(root, helperName);
        using var helperLock = NativeWindowsStartStyleBuildProfile.OpenVerified(helper, helperHash, "injector", sourceCommit);
        using var tapLock = NativeWindowsStartStyleBuildProfile.OpenVerified(Path.Combine(root, tapName), tapHash, "tap", sourceCommit);
        string nonce = Convert.ToHexString(RandomNumberGenerator.GetBytes(16)).ToLowerInvariant();
        string name = "Magic.WindowsStartStyle.Parent." + nonce;
        var pipe = CreateLocalPipe(name);
        Process? child = null;
        NativeWindowsStartStyleJob? job = null;
        NativeWindowsStartStyleClient? accepted = null;
        try
        {
            cancellation.ThrowIfCancellationRequested();
            using var own = Process.GetCurrentProcess();
            var info = new ProcessStartInfo(helper) { UseShellExecute = false, CreateNoWindow = true, WorkingDirectory = root };
            foreach (string value in new[] { "--pipe", name, "--parent-pid", Environment.ProcessId.ToString(CultureInfo.InvariantCulture),
                "--parent-created", own.StartTime.ToFileTimeUtc().ToString(CultureInfo.InvariantCulture), "--nonce", nonce }) info.ArgumentList.Add(value);
            child = Process.Start(info) ?? throw new IOException("Start style helper did not start.");
            job = NativeWindowsStartStyleJob.Assign(child, helper);
            accepted = await Accept(pipe, child, helper, nonce, sourceCommit, tapName, cancellation).ConfigureAwait(false);
            accepted.AttachHelperJob(job);
            return accepted;
        }
        catch
        {
            pipe.Dispose(); job?.Dispose();
            if (accepted is not null) await accepted.DisposeAsync().ConfigureAwait(false);
            child?.Dispose(); throw;
        }
    }

    internal void AttachHelperJob(NativeWindowsStartStyleJob job)
    {
        if (Interlocked.CompareExchange(ref helperJob, job, null) is not null)
            throw new InvalidOperationException("Start style helper Job is already owned.");
        // Fail/Dispose can win before or after this ownership transfer. In both
        // orders the one owned helper is bounded, including during Accept.
        if (Volatile.Read(ref failure) is { } error)
        {
            Interlocked.Exchange(ref helperJob, null)?.Dispose();
            throw new IOException("Start style channel ended during authentication.", error);
        }
        if (Volatile.Read(ref disposed) != 0)
        {
            Interlocked.Exchange(ref helperJob, null)?.Dispose();
            throw new ObjectDisposedException(nameof(NativeWindowsStartStyleClient));
        }
    }

    internal static string SelectTap(IReadOnlyDictionary<string, string> files)
    {
        const string prefix = "MagicWindowsStartStyleTap-";
        string[] candidates = files.Keys.Where(name => name.StartsWith("MagicWindowsStartStyleTap", StringComparison.OrdinalIgnoreCase)).ToArray();
        if (candidates.Length != 1) throw new InvalidDataException("Start style deployment must name exactly one versioned TAP.");
        string tap = candidates[0];
        if (!tap.StartsWith(prefix, StringComparison.Ordinal) || tap.Length != prefix.Length + 40 + 4 || !tap.EndsWith(".dll", StringComparison.Ordinal) ||
            tap.AsSpan(prefix.Length, 40).ContainsAnyExcept("0123456789abcdef"))
            throw new InvalidDataException("Start style TAP source identity differs.");
        return tap;
    }

    // The review runner may call this with an owned protocol-only peer. The
    // production factory above alone selects payloads, hashes and PE profiles.
    internal static async Task<NativeWindowsStartStyleClient> Accept(NamedPipeServerStream pipe, Process child,
        string expectedImage, string nonce, string sourceCommit, string tapFileName, CancellationToken cancellation)
    {
        await pipe.WaitForConnectionAsync(cancellation).ConfigureAwait(false);
        ulong created = checked((ulong)child.StartTime.ToFileTimeUtc());
        if (!GetNamedPipeClientProcessId(pipe.SafePipeHandle, out uint pid) || pid != child.Id ||
            !NativeWindowsStartStyleIdentity.Matches(child.Id, created, expectedImage))
            throw new UnauthorizedAccessException("Start style pipe client identity differs.");
        var result = new NativeWindowsStartStyleClient(pipe, child, nonce, sourceCommit, tapFileName);
        try
        {
            using var hello = JsonDocument.Parse(await ReadFrame(pipe, cancellation).ConfigureAwait(false), new JsonDocumentOptions { MaxDepth = 12 });
            var h = hello.RootElement;
            if (Text(h, "protocol", 64) != NativeWindowsStartStyleBuildProfile.Protocol || Text(h, "kind", 16) != "hello" ||
                Text(h, "nonce", 32) != nonce || h.GetProperty("pid").GetInt32() != child.Id || Decimal(h, "created") != created ||
                Text(h, "profile", 16) != "production" || Text(h, "phase", 32) != "idle" || !Hex32(Text(h, "sessionEpoch", 32)) ||
                Text(h, "sourceCommit", 40) != sourceCommit || Text(h, "tapFileName", 128) != tapFileName ||
                !NativeWindowsStartStyleIdentity.Matches(child.Id, created, expectedImage))
                throw new UnauthorizedAccessException("Start style hello identity differs.");
            result.SessionEpoch = Text(h, "sessionEpoch", 32);
            result.reader = result.ReadReplies();
            return result;
        }
        catch { result.lifetime.Cancel(); pipe.Dispose(); result.lifetime.Dispose(); throw; }
    }

    public async Task<NativeStartStyleReply> Exchange(NativeStartStyleRequest request, CancellationToken cancellation)
    {
        if (request.SessionEpoch != SessionEpoch || !Hex32(request.Id) || request.Seq == 0 || request.Operation != "query" && request.DesiredRevision == 0 ||
            request.Operation is not ("apply" or "query" or "clear" or "stop")) throw new InvalidDataException("Start style command differs.");
        if (request.Operation == "apply" && (!request.Target.Valid || request.Level is not ("medium" or "high") ||
            !double.IsFinite(request.BackgroundOpacity) || request.BackgroundOpacity is < 0 or > 1)) throw new InvalidDataException("Start style apply parameters differ.");
        await serial.WaitAsync(cancellation).ConfigureAwait(false);
        try
        {
            ObjectDisposedException.ThrowIf(Volatile.Read(ref disposed) != 0, this);
            var receipt = new TaskCompletionSource<NativeStartStyleReply>(TaskCreationOptions.RunContinuationsAsynchronously);
            if (Volatile.Read(ref failure) is { } error) throw new IOException("Start style channel has ended.", error);
            if (request.Seq <= lastSequence) throw new InvalidDataException("Start style command sequence did not advance.");
            lastSequence = request.Seq;
            Volatile.Write(ref pending, new(request, receipt));
            offered[request.Id] = request;
            while (offered.Count > 8) offered.TryRemove(offered.Keys.First(), out _);
            var packet = new Dictionary<string, object> {
                ["protocol"] = NativeWindowsStartStyleBuildProfile.Protocol, ["nonce"] = nonce, ["sessionEpoch"] = SessionEpoch,
                ["id"] = request.Id, ["seq"] = request.Seq.ToString(CultureInfo.InvariantCulture), ["op"] = request.Operation,
                ["targetPid"] = request.Target.Pid, ["targetCreated"] = request.Target.Created.ToString(CultureInfo.InvariantCulture),
                ["desiredRevision"] = request.DesiredRevision.ToString(CultureInfo.InvariantCulture)
            };
            if (request.Operation == "apply") { packet["level"] = request.Level; packet["backgroundOpacity"] = request.BackgroundOpacity; }
            byte[] bytes = JsonSerializer.SerializeToUtf8Bytes(packet);
            if (bytes.Length > FrameLimit) throw new InvalidDataException("Start style command exceeds frame bound.");
            byte[] length = new byte[4]; BinaryPrimitives.WriteUInt32LittleEndian(length, (uint)bytes.Length);
            await pipe.WriteAsync(length, cancellation).ConfigureAwait(false);
            await pipe.WriteAsync(bytes, cancellation).ConfigureAwait(false);
            await pipe.FlushAsync(cancellation).ConfigureAwait(false);
            return await receipt.Task.WaitAsync(cancellation).ConfigureAwait(false);
        }
        catch (OperationCanceledException) when (cancellation.IsCancellationRequested)
        {
            // Cancellation belongs to this exchange, not an independently
            // ordered callback that can be unregistered while unwinding.
            Fail(new OperationCanceledException(cancellation));
            throw;
        }
        catch (Exception error) when (error is IOException or ObjectDisposedException)
        {
            Fail(error);
            throw;
        }
        finally { Interlocked.Exchange(ref pending, null); serial.Release(); }
    }

    private async Task ReadReplies()
    {
        try
        {
            while (!lifetime.IsCancellationRequested)
            {
                using var doc = JsonDocument.Parse(await ReadFrame(pipe, lifetime.Token).ConfigureAwait(false), new JsonDocumentOptions { MaxDepth = 12 });
                var p = doc.RootElement;
                if (Text(p, "protocol", 64) != NativeWindowsStartStyleBuildProfile.Protocol || Text(p, "nonce", 32) != nonce ||
                    Text(p, "sessionEpoch", 32) != SessionEpoch || Text(p, "sourceCommit", 40) != sourceCommit ||
                    Text(p, "tapFileName", 128) != tapFileName) throw new UnauthorizedAccessException("Start style frame authentication differs.");
                string kind = Text(p, "kind", 16);
                if (kind is not ("reply" or "state")) throw new InvalidDataException("Start style frame kind differs.");
                var reply = ParseReply(p);
                if (!offered.TryGetValue(reply.Id, out var known) || known.Seq != reply.Seq) continue;
                if (kind == "state") StateChanged?.Invoke(reply);
                var current = Volatile.Read(ref pending);
                if (current is null || current.Request.Id != reply.Id || current.Request.Seq != reply.Seq) continue;
                bool restoration = current.Request.Operation is "clear" or "stop";
                bool terminal = reply.Phase is "cleared" or "stopped" or "unsupported" or "failed";
                if ((!restoration && kind == "reply") || restoration && terminal) current.Completion.TrySetResult(reply);
            }
        }
        catch (Exception error) when (error is not OutOfMemoryException) { Fail(error); }
    }

    private void Fail(Exception error)
    {
        bool first = Interlocked.CompareExchange(ref failure, error, null) is null;
        Volatile.Read(ref pending)?.Completion.TrySetException(error);
        Interlocked.Exchange(ref helperJob, null)?.Dispose();
        if (!first || Volatile.Read(ref disposed) != 0) return;
        lifetime.Cancel(); pipe.Dispose();
        try { Faulted?.Invoke(error); } catch (Exception callback) when (callback is not OutOfMemoryException) { }
    }
    internal static NativeStartStyleReply ParseReply(JsonElement p)
    {
        var identity = p.GetProperty("targetIdentity");
        int pid = identity.GetProperty("pid").GetInt32();
        ulong created = Decimal(identity, "created");
        if (pid < 0 || (pid == 0) != (created == 0)) throw new InvalidDataException("Start style target identity differs.");
        string phase = Text(p, "phase", 32);
        if (phase is not ("idle" or "no-target" or "attaching" or "attached" or "applying" or "applied" or "restoring" or "cleared" or "stopping" or "stopped" or "unsupported" or "failed"))
            throw new InvalidDataException("Start style phase differs.");
        var brush = p.GetProperty("effectiveBrushValues");
        if (brush.ValueKind != JsonValueKind.Array || brush.GetArrayLength() > 2) throw new InvalidDataException("Start style slot bound.");
        var names = new HashSet<string>(StringComparer.Ordinal);
        foreach (var slot in brush.EnumerateArray())
        {
            if (!names.Add(Text(slot, "slot", 128))) throw new InvalidDataException("Duplicate Start style slot.");
            Text(slot, "brushType", 256); Text(slot, "valueSource", 128); Text(slot, "property", 32);
            var opacity = slot.GetProperty("effectiveOpacity");
            if (opacity.ValueKind != JsonValueKind.Null && (!opacity.TryGetDouble(out double number) || !double.IsFinite(number) || number is < 0 or > 1))
                throw new InvalidDataException("Start style readback opacity differs.");
            slot.GetProperty("owned").GetBoolean(); slot.GetProperty("verified").GetBoolean();
        }
        uint Count(JsonElement obj, string field) { uint n = obj.GetProperty(field).GetUInt32(); if (n > 4096) throw new InvalidDataException("Start style count bound."); return n; }
        var restore = p.GetProperty("restoreOutcome");
        return new(Text(p, "id", 32), Decimal(p, "seq"), Text(p, "sessionEpoch", 32), Decimal(p, "desiredRevision"), Decimal(p, "appliedRevision"),
            phase, p.GetProperty("applied").GetBoolean(), Text(p, "reason", 256), p.GetProperty("hresult").GetInt32(),
            new(pid, created), Decimal(p, "rootGeneration"), checked((int)Count(p, "matchedCount")), checked((int)Count(p, "verifiedCount")), brush.Clone(),
            new(Count(restore, "attempted"), Count(restore, "restored"), Count(restore, "yielded"), Count(restore, "pending"), Count(restore, "failed")));
    }

    internal static async Task<byte[]> ReadFrame(Stream stream, CancellationToken cancellation)
    {
        byte[] prefix = new byte[4]; await stream.ReadExactlyAsync(prefix, cancellation).ConfigureAwait(false);
        uint length = BinaryPrimitives.ReadUInt32LittleEndian(prefix);
        if (length is 0 or > FrameLimit) throw new InvalidDataException("Start style frame exceeds bound.");
        byte[] body = new byte[length]; await stream.ReadExactlyAsync(body, cancellation).ConfigureAwait(false); return body;
    }
    private static string Text(JsonElement p, string name, int bound)
    {
        string value = p.GetProperty(name).GetString() ?? throw new InvalidDataException("Missing Start style text.");
        if (value.Length > bound) throw new InvalidDataException("Start style text bound."); return value;
    }
    private static ulong Decimal(JsonElement p, string name)
    {
        string value = Text(p, name, 20);
        if (!ulong.TryParse(value, NumberStyles.None, CultureInfo.InvariantCulture, out ulong result) || result.ToString(CultureInfo.InvariantCulture) != value)
            throw new InvalidDataException("Start style uint64 must be canonical decimal text.");
        return result;
    }
    private static bool Hex32(string value) => value.Length == 32 && value.All(c => c is >= '0' and <= '9' or >= 'a' and <= 'f');

    internal static NamedPipeServerStream CreateLocalPipe(string name)
    {
        using var identity = WindowsIdentity.GetCurrent();
        string sddl = "D:P(A;;GA;;;" + (identity.User?.Value ?? throw new UnauthorizedAccessException()) + ")";
        if (!ConvertStringSecurityDescriptorToSecurityDescriptor(sddl, 1, out nint security, out _)) throw new Win32Exception();
        try
        {
            var attributes = new SecurityAttributes { Size = Marshal.SizeOf<SecurityAttributes>(), Descriptor = security };
            var handle = CreateNamedPipe("\\\\.\\pipe\\" + name, 0x40080003, 8, 1, FrameLimit, FrameLimit, 0, ref attributes);
            if (handle.IsInvalid) { int error = Marshal.GetLastPInvokeError(); handle.Dispose(); throw new Win32Exception(error); }
            return new NamedPipeServerStream(PipeDirection.InOut, true, false, handle);
        }
        finally { LocalFree(security); }
    }

    public async ValueTask DisposeAsync()
    {
        if (Interlocked.Exchange(ref disposed, 1) != 0) return;
        lifetime.Cancel(); pipe.Dispose(); StateChanged = null; Faulted = null;
        try { await reader.WaitAsync(TimeSpan.FromSeconds(2)).ConfigureAwait(false); } catch (Exception e) when (e is not OutOfMemoryException) { }
        Interlocked.Exchange(ref helperJob, null)?.Dispose();
        child.Dispose(); lifetime.Dispose();
    }
    [StructLayout(LayoutKind.Sequential)] private struct SecurityAttributes { internal int Size; internal nint Descriptor; [MarshalAs(UnmanagedType.Bool)] internal bool Inherit; }
    [DllImport("advapi32.dll", EntryPoint = "ConvertStringSecurityDescriptorToSecurityDescriptorW", CharSet = CharSet.Unicode, SetLastError = true)] private static extern bool ConvertStringSecurityDescriptorToSecurityDescriptor(string text, uint revision, out nint descriptor, out uint size);
    [DllImport("kernel32.dll", EntryPoint = "CreateNamedPipeW", CharSet = CharSet.Unicode, SetLastError = true)] private static extern SafePipeHandle CreateNamedPipe(string name, uint mode, uint flags, uint count, uint output, uint input, uint timeout, ref SecurityAttributes attributes);
    [DllImport("kernel32.dll")] private static extern nint LocalFree(nint memory);
    [DllImport("kernel32.dll", SetLastError = true)] private static extern bool GetNamedPipeClientProcessId(SafePipeHandle pipe, out uint pid);
}
