using System.IO;
using System.Windows.Threading;

namespace MagicCommunity;

// Subscribed only while this page is visible. One bounded request at a time;
// epochs reject late completions even if a future provider ignores cancellation.
internal sealed class InterconnectSettingsSession(IInterconnectSettingsBackend backend, Dispatcher dispatcher) : IDisposable
{
    private CancellationTokenSource? pending;
    private bool active, disposed, refreshQueued;
    private long epoch;
    private bool actionError;
    internal InterconnectSettingsAction? ActiveAction { get; private set; }
    private int eventPosted;
    internal InterconnectSettingsSnapshot Snapshot { get; private set; } = UnavailableInterconnectSettingsBackend.Snapshot;
    internal bool Busy => pending is not null;
    internal string Message { get; private set; } = "";
    internal event Action? Changed;
    internal TimeSpan Timeout { get; init; } = TimeSpan.FromSeconds(8);
    internal TimeSpan StartupTimeout { get; init; } = TimeSpan.FromSeconds(35);

    internal void Activate()
    {
        dispatcher.VerifyAccess();
        if (active || disposed) return;
        active = true;
        backend.Changed += BackendChanged;
        _ = Run(null);
    }
    internal void Deactivate()
    {
        dispatcher.VerifyAccess();
        if (!active) return;
        active = false;
        backend.Changed -= BackendChanged;
        ++epoch;
        var previous = pending; pending = null; previous?.Cancel();
        refreshQueued = false;
        Message = ""; actionError = false; ActiveAction = null;
        // Pairing credentials must not be retained by an invisible page.
        Snapshot = Snapshot with { Pairing = null };
    }
    private void BackendChanged(object? sender, EventArgs args)
    {
        if (dispatcher.HasShutdownStarted || Interlocked.Exchange(ref eventPosted, 1) != 0) return;
        _ = dispatcher.BeginInvoke(() =>
        {
            Interlocked.Exchange(ref eventPosted, 0);
            if (!active || disposed) return;
            if (Busy) refreshQueued = true;
            else _ = Run(null, background: true);
        }, DispatcherPriority.Background);
    }
    internal Task Refresh()
    {
        dispatcher.VerifyAccess();if(!active||disposed||Busy)return Task.CompletedTask;
        if(backend is IInterconnectRefreshBackend reconnect)reconnect.RequestRefresh();
        return Run(null);
    }
    internal Task Execute(InterconnectSettingsRequest request) => Run(request);
    private async Task Run(InterconnectSettingsRequest? request, bool background = false)
    {
        dispatcher.VerifyAccess();
        if (!active || disposed || Busy) return;
        if (request is not null && !InterconnectSettingsContract.Allows(Snapshot, request))
        {
            Message = "信息已变化或此操作不可用，请刷新后重试。"; actionError = true;
            Changed?.Invoke(); return;
        }
        using var cancellation = new CancellationTokenSource(request?.Action == InterconnectSettingsAction.StartService ? StartupTimeout : Timeout);
        pending = cancellation; long generation = ++epoch;
        ActiveAction = request?.Action;
        bool keepError = background && actionError;
        if (!keepError) { actionError = false; Message = request is null ? "正在读取互联状态…" : "正在提交…"; }
        Changed?.Invoke();
        try
        {
            InterconnectSettingsSnapshot? next;
            string message;
            bool failedAction = false;
            if (request is null)
            {
                next = await backend.Read(cancellation.Token).WaitAsync(cancellation.Token);
                message = "";
            }
            else
            {
                var result = await backend.Execute(request, cancellation.Token).WaitAsync(cancellation.Token);
                if (!Enum.IsDefined(result.Outcome) || result.Message is null || result.Message.Length > 512 ||
                    result.Outcome == InterconnectSettingsOutcome.Applied && (result.Snapshot is null || result.Snapshot.Revision <= request.ExpectedRevision))
                    throw new InvalidDataException("互联服务尚未确认应用结果。");
                next = result.Snapshot;
                if (result.Outcome == InterconnectSettingsOutcome.Unavailable && next is null)
                    next = Snapshot with { Available = false, Pairing = null, Status = "互联服务当前不可用" };
                failedAction = result.Outcome is InterconnectSettingsOutcome.Failed or InterconnectSettingsOutcome.Rejected or InterconnectSettingsOutcome.Unavailable;
                message = result.Outcome switch
                {
                    InterconnectSettingsOutcome.Applied => result.Message.Length > 0 ? result.Message : "设置已应用。",
                    InterconnectSettingsOutcome.Pending => "请求待处理，尚未应用。" + result.Message,
                    _ => result.Message.Length > 0 ? result.Message : "操作未应用。"
                };
            }
            if (!active || disposed || generation != epoch || cancellation.IsCancellationRequested) return;
            if (next is not null)
            {
                var validated = InterconnectSettingsContract.Validate(next);
                if (validated.Revision < Snapshot.Revision) throw new InvalidDataException("互联服务返回了过期状态。");
                Snapshot = validated;
            }
            if (!keepError) { Message = message; actionError = failedAction; }
        }
        catch (OperationCanceledException) when (cancellation.IsCancellationRequested)
        {
            if (active && generation == epoch)
            {
                if (!keepError) { Message = "请求已超时，尚未确认应用结果，请刷新后核对。"; actionError = request is not null; }
                if (request is null) Snapshot = Snapshot with { Available = false, Pairing = null, Status = "互联状态读取超时" };
            }
        }
        catch (Exception error) when (error is not OutOfMemoryException)
        {
            if (active && generation == epoch)
            {
                if (!keepError) { Message = "暂时无法读取或应用互联设置，请稍后重试。"; actionError = request is not null; }
                if (request is null) Snapshot = Snapshot with { Available = false, Pairing = null, Status = "暂时无法读取互联状态" };
            }
        }
        finally
        {
            if (generation == epoch)
            {
                pending = null; ActiveAction = null;
                if (active && !disposed)
                {
                    Changed?.Invoke();
                    if (refreshQueued) { refreshQueued = false; _ = Run(null, background: true); }
                }
            }
        }
    }
    public void Dispose()
    {
        dispatcher.VerifyAccess();
        if (disposed) return;
        Deactivate(); disposed = true; Changed = null;
    }
}
