using System.IO;

namespace MagicCommunity;

// Event-driven: one exchange at a time and one replaceable desired state.
// Nothing wakes this object while Start and its appearance remain unchanged.
internal sealed class NativeWindowsStartStyleCoordinator : IAsyncDisposable
{
    private readonly object gate = new();
    private readonly Func<CancellationToken, Task<INativeWindowsStartStyleTransport>> connect;
    private readonly Func<NativeStartStyleTarget?> findTarget;
    private readonly Action<NativeStartStyleStatus> publish;
    private readonly CancellationTokenSource stop = new();
    private INativeWindowsStartStyleTransport? transport;
    private NativeStartStyleStatus state = NativeStartStyleStatus.Disabled;
    private NativeStartStyleProfile profile;
    private NativeStartStyleTarget activeTarget;
    private NativeStartStyleTarget lastWriteTarget;
    private bool mayBeStyled;
    private ulong revision, sequence, rootGeneration;
    private NativeStartStyleRequest? currentWrite;
    private long currentWriteStamp;
    private Action<NativeStartStyleReply>? stateListener;
    private Action<Exception>? faultListener;
    private long desiredStamp;
    private bool enabled, pending, running, disposed, connectAttempted, permanentLoss;
    private Task work = Task.CompletedTask;
    private Task? disposal;
    internal NativeStartStyleStatus State { get { lock (gate) return state; } }
    internal Task Idle { get { lock (gate) return work; } }

    internal NativeWindowsStartStyleCoordinator(Func<CancellationToken, Task<INativeWindowsStartStyleTransport>> connect,
        Func<NativeStartStyleTarget?> findTarget, Action<NativeStartStyleStatus> publish)
    { this.connect = connect; this.findTarget = findTarget; this.publish = publish; }

    internal void Configure(bool wanted, NativeStartStyleProfile selected)
    {
        if (selected.Level is not ("medium" or "high") || !double.IsFinite(selected.BackgroundOpacity) || selected.BackgroundOpacity is < 0 or > 1)
            throw new ArgumentOutOfRangeException(nameof(selected));
        lock (gate)
        {
            if (disposed || wanted == enabled && selected == profile) return;
            enabled = wanted; profile = selected; revision++; desiredStamp++; pending = true;
            SetState(new(wanted, wanted ? "pending" : transport is null ? mayBeStyled ? "restore-unconfirmed" : "disabled" : "clearing", "appearance-changed", DesiredRevision: revision));
            StartWork();
        }
    }

    internal void Visible()
    {
        lock (gate)
        {
            if (disposed || !enabled) return;
            desiredStamp++; pending = true;
            SetState(state with { Phase = "pending", Reason = "start-visible", AppliedRevision = 0 });
            StartWork();
        }
    }

    private void StartWork()
    {
        if (running) return;
        running = true;
        work = Task.Run(Pump);
    }

    private bool Current(long stamp) { lock (gate) return !disposed && desiredStamp == stamp; }
    private void SetState(NativeStartStyleStatus value)
    {
        if (state == value) return;
        state = value;
        // The owner posts this immutable value to its UI dispatcher. Publishing
        // never waits for UI work and cannot block the pipe or teardown.
        try { publish(value); } catch (Exception error) when (error is not OutOfMemoryException) { }
    }
    private NativeStartStyleRequest Request(string operation, ulong desired,
        NativeStartStyleTarget target, NativeStartStyleProfile selected) =>
        new(Guid.NewGuid().ToString("N"), ++sequence, transport!.SessionEpoch, desired, operation, target, selected.Level, selected.BackgroundOpacity);

    private async Task<NativeStartStyleReply> Exchange(NativeStartStyleRequest request)
    {
        using var deadline = CancellationTokenSource.CreateLinkedTokenSource(stop.Token);
        deadline.CancelAfter(TimeSpan.FromSeconds(4));
        return await transport!.Exchange(request, deadline.Token).WaitAsync(deadline.Token).ConfigureAwait(false);
    }

    private void StateChanged(INativeWindowsStartStyleTransport owner, NativeStartStyleReply reply)
    {
        lock (gate)
        {
            if (disposed || permanentLoss || !enabled || !ReferenceEquals(transport, owner) || currentWrite is not { } request ||
                desiredStamp != currentWriteStamp || request.DesiredRevision != revision ||
                !NativeStartStyleStatus.Matches(request, reply, rootGeneration)) return;
            rootGeneration = reply.RootGeneration;
            bool restored = NativeStartStyleStatus.Restored(request, reply, rootGeneration);
            if (restored) mayBeStyled = false;
            string phase = request.Operation is "clear" or "stop" && !restored ? "restore-unconfirmed" : reply.Phase;
            SetState(new(true, phase, reply.Reason, reply.HResult, revision, reply.AppliedRevision,
                reply.Target, reply.RootGeneration, reply.MatchedCount, reply.VerifiedCount, reply.RestoreOutcome));
        }
    }

    private async Task ReleaseTransport(bool attemptStop = false)
    {
        var previous = transport;
        if (previous is null) return;
        if (attemptStop && mayBeStyled)
        {
            try
            {
                using var deadline = new CancellationTokenSource(TimeSpan.FromSeconds(2));
                var request = Request("stop", revision, lastWriteTarget, profile);
                var reply = await previous.Exchange(request, deadline.Token).WaitAsync(deadline.Token).ConfigureAwait(false);
                if (NativeStartStyleStatus.Restored(request, reply, rootGeneration)) mayBeStyled = false;
            }
            catch (Exception error) when (error is not OutOfMemoryException) { }
        }
        transport = null;
        if (stateListener is { } listener) previous.StateChanged -= listener;
        if (faultListener is { } fault) previous.Faulted -= fault;
        stateListener = null;
        faultListener = null;
        await previous.DisposeAsync().AsTask().WaitAsync(TimeSpan.FromSeconds(2)).ConfigureAwait(false);
    }

    private async Task Pump()
    {
        while (true)
        {
            long stamp; bool wanted; ulong desired; NativeStartStyleProfile selected;
            lock (gate)
            {
                if (disposed || !pending) { running = false; return; }
                pending = false; stamp = desiredStamp; wanted = enabled; selected = profile; desired = revision;
            }
            try
            {
                if (!wanted && transport is null) continue;
                if (!wanted && !mayBeStyled)
                {
                    lock (gate) if (Current(stamp)) SetState(state with { Enabled = false, Phase = "cleared", Reason = "already-cleared", DesiredRevision = desired });
                    continue;
                }
                if (wanted && selected.SystemOriginal && transport is null && !mayBeStyled)
                {
                    lock (gate) if (Current(stamp)) SetState(new(true, "system-original", "solid-or-system-policy", DesiredRevision: desired));
                    continue;
                }
                if (transport is null)
                {
                    if (connectAttempted || permanentLoss) throw new IOException("Start style channel ended; restart the community session before reconnecting.");
                    connectAttempted = true;
                    using var deadline = CancellationTokenSource.CreateLinkedTokenSource(stop.Token);
                    deadline.CancelAfter(TimeSpan.FromSeconds(4));
                    var connecting = connect(deadline.Token);
                    try { transport = await connecting.WaitAsync(deadline.Token).ConfigureAwait(false); }
                    catch { _ = DisposeLateConnection(connecting); throw; }
                    sequence = 0;
                    var owner = transport;
                    stateListener = reply => StateChanged(owner, reply);
                    owner.StateChanged += stateListener;
                    faultListener = error =>
                    {
                        lock (gate)
                        {
                            if (disposed || !ReferenceEquals(transport, owner)) return;
                            permanentLoss = true;
                            desiredStamp++; currentWrite = null;
                            SetState(new(enabled, mayBeStyled ? "restore-unconfirmed" : "unavailable", "channel-lost:" + error.GetType().Name,
                                error.HResult, revision));
                        }
                    };
                    owner.Faulted += faultListener;
                }
                if (!Current(stamp)) continue;
                NativeStartStyleTarget target = lastWriteTarget;
                if (wanted && !selected.SystemOriginal)
                {
                    var query = Request("query", desired, default, selected);
                    var discovery = await Exchange(query).ConfigureAwait(false);
                    if (!Current(stamp)) continue;
                    if (!NativeStartStyleStatus.Matches(query, discovery, 0)) throw new InvalidDataException("Start style query receipt differs.");
                    var localTarget = findTarget();
                    if (!discovery.Target.Valid || localTarget is null || discovery.Target != localTarget)
                    {
                        lock (gate) if (Current(stamp)) SetState(new(true, discovery.Target.Valid ? "unavailable" : "no-target", "target-not-confirmed", DesiredRevision: desired));
                        continue;
                    }
                    target = discovery.Target;
                    if (target != activeTarget) rootGeneration = discovery.RootGeneration;
                    else rootGeneration = Math.Max(rootGeneration, discovery.RootGeneration);
                }
                var request = Request(!wanted || selected.SystemOriginal ? "clear" : "apply", desired, target, selected);
                lock (gate)
                {
                    currentWrite = request; currentWriteStamp = stamp;
                    if (request.Operation == "apply") { mayBeStyled = true; lastWriteTarget = target; }
                }
                var reply = await Exchange(request).ConfigureAwait(false);
                if (!Current(stamp)) continue;
                if (reply.RootGeneration < rootGeneration) continue; // Newer async state already won.
                if (!NativeStartStyleStatus.Matches(request, reply, rootGeneration))
                    throw new InvalidDataException("Start style receipt identity, revision or verification differs.");
                activeTarget = target;
                rootGeneration = reply.RootGeneration;
                lock (gate)
                {
                    if (!Current(stamp)) continue;
                    bool restored = NativeStartStyleStatus.Restored(request, reply, rootGeneration);
                    if (restored) mayBeStyled = false;
                    string phase = !wanted || selected.SystemOriginal ? restored ? reply.Phase : "restore-unconfirmed" : reply.Phase;
                    SetState(new(wanted, phase, reply.Reason, reply.HResult, desired, reply.AppliedRevision,
                        reply.Target, reply.RootGeneration, reply.MatchedCount, reply.VerifiedCount, reply.RestoreOutcome));
                }
                // Inactive mode keeps the one authenticated idle connection.
                // Repeated mode toggles must not repeat XAML Initialize.
            }
            catch (OperationCanceledException) when (stop.IsCancellationRequested) { lock (gate) running = false; return; }
            catch (Exception error) when (error is not OutOfMemoryException)
            {
                permanentLoss = connectAttempted;
                try { await ReleaseTransport(attemptStop: true).ConfigureAwait(false); } catch (Exception cleanup) when (cleanup is not OutOfMemoryException) { }
                string phase = !wanted || mayBeStyled ? "restore-unconfirmed" : error is UnauthorizedAccessException ? "denied" : error is NotSupportedException ? "unsupported" : "unavailable";
                lock (gate) if (Current(stamp)) SetState(new(wanted, phase, error.GetType().Name, error.HResult, desired));
            }
        }
    }

    private static async Task DisposeLateConnection(Task<INativeWindowsStartStyleTransport> connecting)
    {
        try { var late = await connecting.ConfigureAwait(false); await late.DisposeAsync().AsTask().WaitAsync(TimeSpan.FromSeconds(2)).ConfigureAwait(false); }
        catch (Exception error) when (error is not OutOfMemoryException) { }
    }

    public ValueTask DisposeAsync()
    {
        lock (gate)
        {
            if (disposal is not null) return new(disposal);
            disposed = true; pending = false; desiredStamp++; stop.Cancel();
            return new(disposal = StopAfterWork(work));
        }
    }

    private async Task StopAfterWork(Task pendingWork)
    {
        bool confirmed = false, acknowledged = false;
        try
        {
            await pendingWork.WaitAsync(TimeSpan.FromSeconds(5)).ConfigureAwait(false);
            lock (gate) confirmed = !mayBeStyled;
            if (transport is { } peer)
            {
                using var deadline = new CancellationTokenSource(TimeSpan.FromSeconds(2));
                var request = Request("stop", revision, lastWriteTarget, profile);
                var reply = await peer.Exchange(request, deadline.Token).WaitAsync(deadline.Token).ConfigureAwait(false);
                confirmed = NativeStartStyleStatus.Restored(request, reply, rootGeneration);
                acknowledged = confirmed;
            }
        }
        catch (Exception error) when (error is not OutOfMemoryException) { }
        finally
        {
            try { await ReleaseTransport().ConfigureAwait(false); } catch (Exception error) when (error is not OutOfMemoryException) { }
            lock (gate) SetState(new(false, confirmed ? "stopped" : "restore-unconfirmed", confirmed ? acknowledged ? "stop-confirmed" : "no-apply-issued" : "stop-not-confirmed",
                RestoreOutcome: confirmed ? default : new(0, 0, 0, 1, 0)));
            stop.Dispose();
        }
    }
}
