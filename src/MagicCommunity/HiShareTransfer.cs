using System.ComponentModel;
using System.IO;
using System.Net;
using System.Net.NetworkInformation;
using System.Text.RegularExpressions;

namespace MagicCommunity;

internal delegate Task<int> HiShareRun(string image, IReadOnlyList<string> args, string profile, Action<bool, string> output, CancellationToken token);

internal sealed class HiShareTransfer(HiShareFiles files, HiSharePorts ports, HiShareRun? run = null,
    Func<HiShareNetworkScope>? network = null, Func<HiShareLan, IPAddress, bool>? route = null,
    Func<string?, CancellationToken, Task<FileStream>>? verify = null, TimeProvider? clock = null,
    Func<Action, IDisposable>? subscribe = null) : IDisposable
{
    private sealed class Operation(string stage, HiShareNetworkScope lan)
    {
        internal readonly string Stage = stage;
        internal readonly HiShareNetworkScope Lan = lan;
        internal readonly CancellationTokenSource Stop = new();
        internal string? Reason;
    }

    private readonly object gate = new();
    private readonly TimeProvider time = clock ?? TimeProvider.System;
    private Operation? active;
    private IDisposable? watcher;
    private long watchGeneration;
    private ITimer? expiry;
    private HiShareNetworkScope? selectedLan;
    private long scanStart;
    private HiSharePeer[] peers = [];
    private string message = "选择本地命令行程序后，可查找设备或临时接收。";
    private bool closed;

    internal event Action? Changed;
    internal (bool Busy, string Status, HiSharePeer[] Peers) View
    {
        get { lock (gate) return (active != null, message, peers); }
    }
    internal HiShareNetworkScope CurrentLan() => (network ?? HiShareNetworkScope.Read)();
    private static readonly TimeSpan Lifetime = TimeSpan.FromSeconds(75);

    private sealed class NetworkWatch : IDisposable
    {
        private readonly Action changed;
        internal NetworkWatch(Action action)
        {
            changed = action;
            NetworkChange.NetworkAddressChanged += Address;
            NetworkChange.NetworkAvailabilityChanged += Availability;
        }
        private void Address(object? sender, EventArgs e) => changed();
        private void Availability(object? sender, NetworkAvailabilityEventArgs e) => changed();
        public void Dispose()
        {
            NetworkChange.NetworkAddressChanged -= Address;
            NetworkChange.NetworkAvailabilityChanged -= Availability;
        }
    }

    private void NetworkChanged(long generation)
    {
        lock (gate)
        {
            if (closed || generation != watchGeneration || (active == null && selectedLan == null)) return;
            // A newly joined LAN can reuse the same adapter, subnet and address.
            StopLocked("网络已变化，请重新查找或开启接收。发送结果请先在对端核对。");
        }
        Changed?.Invoke();
    }

    internal void Stop(string reason = "操作已停止。已发出的文件请在对端核对。")
    {
        lock (gate) StopLocked(reason);
        Changed?.Invoke();
    }

    private void StopLocked(string reason)
    {
        Invalidate();
        if (active is { } op) { op.Reason ??= reason; op.Stop.Cancel(); }
        message = reason;
    }

    private void Invalidate()
    {
        peers = []; selectedLan = null;
        expiry?.Dispose(); expiry = null;
        if (active == null && watcher != null) { watchGeneration++; watcher.Dispose(); watcher = null; }
    }

    private void Expire(long stamp)
    {
        lock (gate)
        {
            if (selectedLan == null || scanStart != stamp || active != null) return;
            Invalidate(); message = "附近设备列表已过期，请重新查找。";
        }
        Changed?.Invoke();
    }

    private void Report(Operation op, string value)
    {
        lock (gate)
        {
            if (active != op || op.Stop.IsCancellationRequested || message == value) return;
            message = value;
        }
        Changed?.Invoke();
    }

    internal Task Discover(HiShareNetworkScope approved) => Execute("discover", approved, null, null);
    internal Task Receive(HiShareNetworkScope approved) => Execute("receive", approved, null, null);
    internal Task Send(HiShareNetworkScope approved, HiSharePeer target, string file) => Execute("send", approved, target, file);

    private async Task Execute(string stage, HiShareNetworkScope approved, HiSharePeer? target, string? payload)
    {
        Operation op;
        long started = time.GetTimestamp();
        long selectedAt;
        lock (gate)
        {
            if (closed || active != null) return;
            if (stage == "send" && (target == null || !target.Accepts || !peers.Any(p => ReferenceEquals(p, target)) ||
                approved != selectedLan || time.GetElapsedTime(scanStart) >= Lifetime))
                throw new HiShareProblem("目标已失效或未允许接收，请重新查找并选择。");
            selectedAt = scanStart;
            active = op = new(stage, approved);
            Invalidate(); // Consume a selection before preparing the file. No retry or alternate channel.
            message = stage switch { "discover" => "正在查找附近设备…", "send" => "正在核验并发送…", _ => "正在开启临时接收…" };
        }
        Changed?.Invoke();
        string result = "本次操作未完成。";
        HiSharePeer[] found = [];
        try
        {
            lock (gate)
            {
                if (watcher == null)
                {
                    long generation = ++watchGeneration;
                    watcher = (subscribe ?? (a => new NetworkWatch(a)))(() => NetworkChanged(generation));
                }
            }
            var limit = stage switch { "discover" => TimeSpan.FromSeconds(18), "send" => TimeSpan.FromMinutes(10), _ => TimeSpan.FromMinutes(5) };
            using var timeout = time.CreateTimer(_ => Cancel(op, stage == "receive" ? "5 分钟临时接收已结束。已完成的文件可继续保存。" :
                "操作超时。请先核对对端，需要时再手动重试。"), null, limit, Timeout.InfiniteTimeSpan);
            (result, found) = await Task.Run(async () =>
            {
                var token = op.Stop.Token;
                using var image = await (verify ?? HiShareFiles.Verify)(files.Remembered(), token);
                using var file = stage == "send" ? HiShareFiles.OpenPayload(payload!) : null;
                CheckNetwork();
                if (stage != "send") ports.Check(stage == "receive");
                token.ThrowIfCancellationRequested();
                if (stage == "receive") return (await Serve(op, image.Name), Array.Empty<HiSharePeer>());
                var lines = new List<string>();
                int chars = 0;
                bool sent = false, declined = false;
                string? conflict = null;
                void Output(bool error, string line)
                {
                    if (stage == "discover")
                    {
                        if (error)
                        {
                            if (HiSharePorts.TryBindError(line, false, out var wire, out int code))
                                conflict = ports.Describe(wire, "discover", code);
                            return;
                        }
                        chars += line.Length;
                        if (chars > 32768 || lines.Count >= 256) throw new HiShareProblem("设备发现结果过长，请重试。");
                        lines.Add(line);
                    }
                    else if (error && line == "[失败] 对方拒绝了本次分享") declined = true;
                    else if (!error && line.StartsWith("[完成] 已发送 1 个文件，", StringComparison.Ordinal)) sent = true;
                }
                CheckNetwork();
                string[] args = stage == "discover" ? ["discover", "--seconds", "4"] :
                    ["send", "--to", target!.Endpoint, "--name", "互联电脑", file!.Name];
                int exit = await (run ?? HiShareProcess.Run)(image.Name, args, files.Provider, Output, token);
                token.ThrowIfCancellationRequested();
                if (conflict != null) throw new HiShareProblem(conflict);
                if (stage == "send")
                    return (exit == 0 && sent ? "已发送 1 个文件，请在对端核对保存结果。" :
                        exit != 0 && declined ? "对方拒绝了本次分享。" : "发送未确认，请在对端核对后再决定是否重试。", Array.Empty<HiSharePeer>());
                CheckNetwork();
                var list = HiShareDiscovery.Parse(lines, exit, approved);
                return (list.Length == 0 ? "未发现设备，请在对端开启华为分享并设为可见。" : $"找到 {list.Length} 台设备，请选择接收方。", list);

                void CheckNetwork()
                {
                    token.ThrowIfCancellationRequested();
                    if (target != null && time.GetElapsedTime(selectedAt) >= Lifetime)
                        throw new HiShareProblem("目标已过期，请重新查找并选择。");
                    if (CurrentLan() != approved || (target != null && (approved.NetworkFor(target.Address) is not { } selected ||
                        !(route ?? ((lan, ip) => lan.Direct(ip)))(selected, target.Address))))
                        throw new HiShareProblem("网络或目标路由已变化，请重新查找。");
                }
            });
        }
        catch (OperationCanceledException) { result = "操作已停止。"; }
        catch (HiShareProblem e) { result = e.Message; }
        catch (Exception e) when (e is not OutOfMemoryException)
        { result = e is Win32Exception ? "Windows 未能以普通用户权限启动受限 HiShare 进程，请核对本地程序或系统策略。" :
            "文件、网卡或本地程序不可用，请核对后重试。"; }
        finally
        {
            lock (gate)
            {
                active = null;
                var remaining = Lifetime - time.GetElapsedTime(started);
                if (!closed && op.Reason == null && found.Length > 0 && remaining > TimeSpan.Zero)
                {
                    selectedLan = approved; peers = found; scanStart = started;
                    expiry = time.CreateTimer(_ => Expire(started), null, remaining, Timeout.InfiniteTimeSpan);
                }
                else Invalidate();
                message = op.Reason ?? result;
                op.Stop.Dispose();
            }
            Changed?.Invoke();
        }
    }

    private void Cancel(Operation op, string reason)
    {
        lock (gate)
        {
            if (active != op || op.Stop.IsCancellationRequested) return;
            op.Reason = reason; op.Stop.Cancel();
        }
    }

    private async Task<string> Serve(Operation op, string image)
    {
        using var confirmation = files.PrepareConfirmation();
        string intake = files.NewIntake();
        bool tcpReady = false, udpReady = false, announced = false;
        int pendingPaths = 0;
        bool keepIntake = false;
        using var startup = time.CreateTimer(_ => Cancel(op, "接收端未能在时限内就绪，请重试。"),
            null, TimeSpan.FromSeconds(20), Timeout.InfiniteTimeSpan);
        try
        {
            if (CurrentLan() != op.Lan) throw new HiShareProblem("网络已变化，请重新开启临时接收。");
            await (run ?? HiShareProcess.Run)(image, ["serve", "--dest", intake, "--name", "互联电脑"], files.Provider, (error, line) =>
            {
                if (error)
                {
                    if (line.StartsWith("[中断]", StringComparison.Ordinal))
                    { Report(op, "本次接收中断，请先核对待保存文件。"); return; }
                    if (HiSharePorts.TryBindError(line, true, out var wire, out int code))
                    { Cancel(op, ports.Describe(wire, "receive", code)); return; }
                    if (line.StartsWith("[监听] 0.0.0.0:5684 就绪", StringComparison.Ordinal)) tcpReady = true;
                    if (line.StartsWith("[发现] 监听 0.0.0.0:5684，", StringComparison.Ordinal)) udpReady = true;
                    if (tcpReady && udpReady && !announced)
                    {
                        announced = true;
                        startup.Change(Timeout.InfiniteTimeSpan, Timeout.InfiniteTimeSpan);
                        Report(op, "临时接收已开启（5 分钟）。请在手机上选择「互联电脑」，并在电脑上确认。");
                    }
                    return;
                }
                var m = Regex.Match(line, @"^\[完成\] 收到 ([0-9]{1,4}) 个文件(?: \+ 1 段文本)?，");
                if (m.Success) { pendingPaths = Math.Min(10000, pendingPaths + int.Parse(m.Groups[1].Value)); return; }
                if (pendingPaths > 0 && line.StartsWith("  ", StringComparison.Ordinal) && Path.IsPathFullyQualified(line[2..]))
                {
                    pendingPaths--;
                    try
                    {
                        if (files.Collect(intake, line[2..])) Report(op, "收到普通文件，可点「保存收到的文件」。");
                    }
                    catch (Exception e) when (e is IOException or UnauthorizedAccessException or HiShareProblem)
                    {
                        keepIntake = true;
                        throw new HiShareProblem("已收到文件，但未能移入待保存区。请在本机核对保留的收件目录：" + intake);
                    }
                }
                else if (line == "[拒绝] 已拒绝本次分享，未接收任何文件") Report(op, "已拒绝本次分享，仍在等待新请求。");
            }, op.Stop.Token);
            return announced ? "临时接收已退出。已完成的文件可继续保存。" : "临时接收未能就绪，请检查本机目录权限后重试。";
        }
        finally { if (!keepIntake) files.EndIntake(intake); }
    }

    public void Dispose()
    {
        lock (gate) closed = true;
        Stop("临时操作已结束。");
    }
}
