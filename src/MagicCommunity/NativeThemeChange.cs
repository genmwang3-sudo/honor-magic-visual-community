namespace MagicCommunity;

// One intent for the entire UI session, not one per popup. Only the owner may
// complete it. Neither cancellation nor a late broadcast can publish twice.
internal sealed class NativeThemeChange
{
    internal static readonly TimeSpan Deadline = TimeSpan.FromSeconds(4);
    internal sealed record Intent(bool Dark);
    internal readonly record struct Result(bool Dark, string? Problem);
    private Intent? current;
    internal bool? Pending => Volatile.Read(ref current)?.Dark;

    internal Intent? Begin(bool dark)
    {
        var intent = new Intent(dark);
        return Interlocked.CompareExchange(ref current, intent, null) == null ? intent : null;
    }

    internal bool End(Intent intent) => ReferenceEquals(Interlocked.CompareExchange(ref current, null, intent), intent);

    internal static async Task<Result> Apply(Intent intent, Action<bool, CancellationToken> write,
        Func<bool?> read, TimeSpan timeout, CancellationToken stop)
    {
        using var change = CancellationTokenSource.CreateLinkedTokenSource(stop);
        var token = change.Token;
        string? problem = null;
        bool? actual = null;
        try
        {
            // A stalled Windows broadcast cannot delay the next UI command.
            actual = await Task.Run(() =>
            {
                write(intent.Dark, token);
                token.ThrowIfCancellationRequested();
                return read();
            }, token).WaitAsync(timeout, stop).ConfigureAwait(false);
            if (actual != intent.Dark) problem = "Windows 未确认主题切换。";
        }
        catch (TimeoutException)
        {
            change.Cancel();
            problem = "主题切换超时。";
        }
        catch (Exception error) when (error is not OutOfMemoryException && !stop.IsCancellationRequested)
        {
            problem = "主题切换失败。";
        }

        stop.ThrowIfCancellationRequested();
        if (!actual.HasValue)
        {
            try
            {
                actual = await Task.Run(read, stop).WaitAsync(TimeSpan.FromMilliseconds(400), stop).ConfigureAwait(false);
            }
            catch (Exception error) when (error is not OutOfMemoryException && !stop.IsCancellationRequested) { }
        }
        stop.ThrowIfCancellationRequested();
        if (problem != null)
            problem += actual.HasValue ? "已同步 Windows 当前主题。" : "暂时无法核实系统主题，已恢复切换前的显示。";
        return new(actual ?? !intent.Dark, problem);
    }
}
