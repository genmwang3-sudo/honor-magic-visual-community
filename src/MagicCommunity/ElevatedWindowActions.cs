using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.IO.Pipes;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text.Json;
using System.Text;
using Microsoft.Win32.SafeHandles;

namespace MagicCommunity;

internal enum WindowAccess { Idle, Pending, Ready, Cancelled, Failed, Disconnected, Missing }

// One authenticated helper per interactive desktop session. Startup, Settings,
// Win+D and Dock all reuse it. A hotkey never opens a UAC prompt.
internal sealed class ElevatedWindowActions : IDisposable
{
    internal const string Protocol = "Magic.WindowAction/1";
    private readonly NativeSystemDeployment deployment;
    private readonly Action<string, object> log;
    private readonly SemaphoreSlim gate = new(1, 1);
    private readonly CancellationTokenSource lifetime = new();
    private NamedPipeServerStream? pipe;
    private Process? helper;
    private ulong sequence;
    private long startupAttempt;
    private int disposed;
    private long retryAfter;
    internal ElevatedWindowActions(NativeSystemDeployment deployment, Action<string, object> log) { this.deployment = deployment; this.log = log; }
    private int access;
    internal WindowAccess Access => (WindowAccess)Volatile.Read(ref access);
    internal event Action? AccessChanged;

    private void SetAccess(WindowAccess value)
    {
        if (Volatile.Read(ref disposed) == 0 && Interlocked.Exchange(ref access, (int)value) != (int)value)
            AccessChanged?.Invoke();
    }

    // An exit can be delivered after a later attempt has already succeeded.
    // Resolve it under the existing gate, never by process name or polling.
    private void HelperExited(object? sender, EventArgs args) => _ = ObserveExit(sender);
    private async Task ObserveExit(object? sender)
    {
        await gate.WaitAsync().ConfigureAwait(false);
        try
        {
            if (disposed != 0 || sender == null || !ReferenceEquals(sender,helper)) return;
            Disconnect();
            log("window_helper_exited", new { unexpected = true });
        }
        finally { gate.Release(); }
    }

    internal async Task Ensure(CancellationToken cancellation, bool startup = false)
    {
        long observed=Interlocked.Read(ref startupAttempt);
        if (startup && observed != 0) return;
        // A brief Dock or Win+D pipe operation also takes this gate. Only an
        // actual consent attempt can satisfy or replace another startup request.
        bool alreadyStarting=Access==WindowAccess.Pending;
        await gate.WaitAsync(cancellation);
        try
        {
            ObjectDisposedException.ThrowIf(disposed != 0, this);
            if (pipe?.IsConnected == true && helper is not null && !helper.HasExited) return;
            if(startup && Interlocked.Read(ref startupAttempt) != 0) return;
            if(alreadyStarting||observed!=Interlocked.Read(ref startupAttempt))throw new InvalidOperationException("本次管理员授权未完成，请稍后重试。");
            if (Environment.TickCount64 < Interlocked.Read(ref retryAfter)) throw new InvalidOperationException("管理员授权刚结束，请稍候再点击一次重试。");
            Interlocked.Increment(ref startupAttempt);
            SetAccess(WindowAccess.Pending);
            var prior = helper;
            if(prior is not null) { pipe?.Dispose(); pipe=null; try { await prior.WaitForExitAsync(cancellation).WaitAsync(TimeSpan.FromSeconds(2),cancellation); } catch(TimeoutException) { throw new InvalidOperationException("上一次管理员窗口助手尚未退出，请稍后重试。"); } }
            Disconnect();
            if (!deployment.Files.TryGetValue("MagicWindowAction.exe", out var expected))
                throw new InvalidOperationException("缺少管理员窗口助手。" + InstalledDesktop.Repair);
            string executable = Path.Combine(deployment.CodeDirectory, "MagicWindowAction.exe");
            // Keep the verified image open through consent and handshake.
            using var image = File.OpenRead(executable);
            if (!StringComparer.OrdinalIgnoreCase.Equals(Convert.ToHexString(SHA256.HashData(image)), expected))
                throw new InvalidDataException("管理员窗口助手校验失败。");
            string nonce = Guid.NewGuid().ToString("N"), name = "Magic.WindowAction." + nonce;
            pipe = new(name, PipeDirection.InOut, 1, PipeTransmissionMode.Byte, PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly, 16384, 16384);
            using var owner = Process.GetCurrentProcess();
            var start = new ProcessStartInfo(executable) { UseShellExecute = true, Verb = "runas", WorkingDirectory = deployment.CodeDirectory };
            start.ArgumentList.Add(name); start.ArgumentList.Add(Environment.ProcessId.ToString());
            start.ArgumentList.Add(owner.StartTime.ToFileTimeUtc().ToString()); start.ArgumentList.Add(nonce);
            cancellation.ThrowIfCancellationRequested();
            log("window_helper_uac_requested", new { protocol = Protocol, sessionId = owner.SessionId, startup });
            // ShellExecute may wait for the secure desktop. Never block WPF or the
            // renderer; cancellation closes the pipe even if consent arrives late.
            helper = await Task.Run(() =>
            {
                var process = Process.Start(start) ?? throw new InvalidOperationException("管理员窗口助手未启动。");
                if (Volatile.Read(ref disposed) != 0) { process.Dispose(); throw new OperationCanceledException(); }
                return process;
            }, cancellation);
            using var ready = CancellationTokenSource.CreateLinkedTokenSource(cancellation, lifetime.Token);
            ready.CancelAfter(TimeSpan.FromSeconds(8));
            while (true)
            {
                await pipe.WaitForConnectionAsync(ready.Token);
                if (GetNamedPipeClientProcessId(pipe.SafePipeHandle, out uint peer) && peer == helper.Id &&
                    helper.SessionId == owner.SessionId &&
                    StringComparer.OrdinalIgnoreCase.Equals(Path.GetFullPath(ProcessImage((uint)helper.Id)), Path.GetFullPath(executable))) break;
                pipe.Disconnect(); // untrusted connection cannot supply commands or shut the helper down
            }
            var hello = await Read(pipe, ready.Token);
            if (hello.GetProperty("protocol").GetString() != Protocol || hello.GetProperty("nonce").GetString() != nonce) throw new InvalidDataException("管理员窗口助手协议不兼容。");
            ready.Token.ThrowIfCancellationRequested();
            helper.Exited += HelperExited;
            helper.EnableRaisingEvents = true;
            if (helper.HasExited) throw new IOException("管理员窗口助手已退出。");
            sequence = 0;
            SetAccess(WindowAccess.Ready);
            log("window_helper_ready", new { pid = helper.Id, sessionId = owner.SessionId, protocol = Protocol, startup });
        }
        catch (Win32Exception error) when (error.NativeErrorCode == 1223)
        {
            Disconnect(); Interlocked.Exchange(ref retryAfter, Environment.TickCount64 + 1000);
            SetAccess(WindowAccess.Cancelled);
            log("window_helper_uac_cancelled", new { win32Error = 1223, startup });
            throw new InvalidOperationException("已取消管理员窗口授权；之后点击可重新授权。", error);
        }
        catch(Exception error) when(error is not OutOfMemoryException)
        {
            if (Access == WindowAccess.Pending)
            {
                Disconnect();
                Interlocked.Exchange(ref retryAfter, Environment.TickCount64 + 1000);
                SetAccess(deployment.Files.ContainsKey("MagicWindowAction.exe") ? WindowAccess.Failed : WindowAccess.Missing);
                log("window_helper_start_failed", new { startup, reason=error.GetType().Name, code=error.HResult });
            }
            throw;
        }
        finally { gate.Release(); }
    }
    internal async Task<JsonElement> Perform(JsonElement identity, string action, CancellationToken cancellation)
    {
        if (action is not ("activate" or "restore" or "minimize" or "close")) throw new InvalidDataException("管理员助手不支持该操作。");
        await gate.WaitAsync(cancellation);
        try
        {
            if (pipe?.IsConnected != true || helper is null || helper.HasExited) throw new InvalidOperationException("管理员窗口助手已退出，请再次点击重试。");
            using var deadline = CancellationTokenSource.CreateLinkedTokenSource(cancellation, lifetime.Token);
            deadline.CancelAfter(TimeSpan.FromSeconds(3));
            string id = Guid.NewGuid().ToString("N");
            bool foregroundGranted = (action is "activate" or "restore") && AllowSetForegroundWindow((uint)helper.Id);
            var request = new { protocol = Protocol, id, sequence = (++sequence).ToString(), action,
                hwnd = identity.GetProperty("hwnd").GetString(), pid = identity.GetProperty("pid").GetString(),
                created = identity.GetProperty("created").GetString(), path = identity.GetProperty("path").GetString() };
            await Write(pipe, request, deadline.Token);
            var result = await Read(pipe, deadline.Token);
            if (result.GetProperty("protocol").GetString() != Protocol || result.GetProperty("id").GetString() != id) throw new InvalidDataException("管理员窗口助手响应身份不匹配。");
            log("window_helper_action", new { id, action, helperPid = helper.Id, foregroundGranted, result });
            return result;
        }
        catch { Disconnect(); throw; }
        finally { gate.Release(); }
    }
    // Page selection is optional and never starts an elevation request.
    internal async Task TrySelectPerformance(CancellationToken token)
    {
        if (Access != WindowAccess.Ready || !gate.Wait(0)) return;
        try
        {
            if (token.IsCancellationRequested || pipe?.IsConnected != true || helper is null || helper.HasExited) return;
            using var timeout = CancellationTokenSource.CreateLinkedTokenSource(token, lifetime.Token);
            timeout.CancelAfter(TimeSpan.FromSeconds(2));
            string id=Guid.NewGuid().ToString("N");
            await Write(pipe,new { protocol=Protocol, id, sequence=(++sequence).ToString(),
                action="task-performance", until=(GetTickCount64()+2400).ToString() },timeout.Token);
            var reply=await Read(pipe,timeout.Token);
            if(reply.GetProperty("protocol").GetString()!=Protocol||reply.GetProperty("id").GetString()!=id)
                throw new InvalidDataException("窗口助手响应不匹配。");
            log("performance_page_request",new { queued=reply.GetProperty("accepted").GetBoolean() });
        }
        catch(Exception e) when(e is not OutOfMemoryException)
        {
            Disconnect();
            if(!token.IsCancellationRequested)log("performance_page_unavailable",new { reason=e.GetType().Name });
        }
        finally { gate.Release(); }
    }
    // Use the same Windows clock as both ends of the native transport, including
    // time spent asleep. The helper checks the deadline again before the move.
    [DllImport("kernel32.dll")] private static extern ulong GetTickCount64();

    // Never call Ensure from a hotkey. Only use an already authenticated session.
    // Do not queue behind an unrelated Dock action or a pending UAC prompt.
    internal async Task<(string Outcome,string Reason)> TransferDesktop(JsonElement move, CancellationToken token)
    {
        if (!await gate.WaitAsync(0,token).ConfigureAwait(false)) return ("declined","busy");
        bool sent = false;
        try
        {
            if (disposed!=0 || pipe?.IsConnected != true || helper is null || helper.HasExited)
                return ("declined","not_authorized");
            if (!ulong.TryParse(move.GetProperty("queued").GetString(),out var queued) ||
                unchecked(GetTickCount64()-queued)>=250)
                return ("declined","expired");
            using var deadline = CancellationTokenSource.CreateLinkedTokenSource(token,lifetime.Token);
            deadline.CancelAfter(TimeSpan.FromSeconds(3));
            string id = Guid.NewGuid().ToString("N");
            string? Field(string name) => move.GetProperty(name).GetString();
            var payload = new { protocol=Protocol, id, sequence=(++sequence).ToString(),
                action=move.GetProperty("back").GetBoolean()?"wind-return":"wind-park",
                hwnd=Field("hwnd"), pid=Field("pid"), created=Field("created"), path=Field("path"),
                thread=Field("thread"), windowClass=Field("windowClass"), receipt=Field("receipt"),
                origin=Field("origin"), reserved=Field("reserved"), queued=Field("queued"), input=Field("input") };
            sent=true;
            await Write(pipe,payload,deadline.Token).ConfigureAwait(false);
            var reply=await Read(pipe,deadline.Token).ConfigureAwait(false);
            if(reply.GetProperty("protocol").GetString()!=Protocol || reply.GetProperty("id").GetString()!=id)
                throw new InvalidDataException("管理员窗口助手响应身份不匹配。");
            // A different target closing must not tear down the session that
            // still owns other windows. Older helpers omit submitted on refusal.
            if(reply.TryGetProperty("status",out var status)&&status.GetString() is "target_expired" or "unsupported_action")
                return ("declined",status.GetString()!);
            if(!reply.GetProperty("submitted").GetBoolean())return ("declined","rejected");
            return reply.GetProperty("accepted").GetBoolean()?("submitted","accepted"):("uncertain","pending");
        }
        catch(Exception e) when(e is not OutOfMemoryException)
        {
            Disconnect();
            return (sent?"uncertain":"declined",e.GetType().Name);
        }
        finally { gate.Release(); }
    }

    internal static async Task Write(Stream stream, object value, CancellationToken cancellation)
    {
        byte[] bytes = JsonSerializer.SerializeToUtf8Bytes(value);
        if (bytes.Length is 0 or > 16384) throw new InvalidDataException("Window action frame exceeds bound.");
        await stream.WriteAsync(BitConverter.GetBytes(bytes.Length), cancellation);
        await stream.WriteAsync(bytes, cancellation); await stream.FlushAsync(cancellation);
    }
    internal static async Task<JsonElement> Read(Stream stream, CancellationToken cancellation)
    {
        byte[] header = new byte[4]; await stream.ReadExactlyAsync(header, cancellation);
        int count = BitConverter.ToInt32(header);
        if (count is <= 0 or > 16384) throw new InvalidDataException("Window action frame exceeds bound.");
        byte[] bytes = new byte[count]; await stream.ReadExactlyAsync(bytes, cancellation);
        using var document = JsonDocument.Parse(bytes, new JsonDocumentOptions { MaxDepth = 8 });
        return document.RootElement.Clone();
    }
    // Capture only the published Dock tickets. Never infer a target from a PID
    // at shutdown. A lost/in-flight reply is left to the user in Task View.
    internal static string[] ExitReceipts(JsonElement snapshot)
    {
        if (snapshot.ValueKind!=JsonValueKind.Object || !snapshot.TryGetProperty("desktopParking",out var rows) ||
            rows.ValueKind!=JsonValueKind.Array || rows.GetArrayLength()>8) return [];
        List<string> result=[];
        foreach(var row in rows.EnumerateArray())
        {
            if(row.ValueKind!=JsonValueKind.Object ||
                !row.TryGetProperty("confirmed",out var confirmed)||confirmed.ValueKind!=JsonValueKind.True||
                !row.TryGetProperty("recovery",out var recovery)||recovery.ValueKind!=JsonValueKind.False||
                !row.TryGetProperty("token",out var value)||value.ValueKind!=JsonValueKind.String||
                value.GetString() is not {} token||!ulong.TryParse(token,out var id)||id==0||id.ToString()!=token)continue;
            if(!result.Contains(token))result.Add(token);
        }
        return result.ToArray();
    }

    internal async Task CloseAsync(JsonElement snapshot)
    {
        if(Interlocked.Exchange(ref disposed,1)!=0)return;
        lifetime.Cancel();
        if(!gate.Wait(0)){Disconnect();return;}
        try
        {
            if(pipe?.IsConnected!=true||helper is null||helper.HasExited)return;
            var receipts=ExitReceipts(snapshot);
            if(receipts.Length==0)return;
            using var deadline=new CancellationTokenSource(350);
            string id=Guid.NewGuid().ToString("N");
            await Write(pipe,new{protocol=Protocol,id,sequence=(++sequence).ToString(),action="shutdown",
                queued=GetTickCount64().ToString(),receipts},deadline.Token).ConfigureAwait(false);
            var reply=await Read(pipe,deadline.Token).ConfigureAwait(false);
            if(reply.GetProperty("protocol").GetString()==Protocol && reply.GetProperty("id").GetString()==id)
                log("desktop_shortcut_exit",new{submitted=reply.GetProperty("returnSubmitted").GetInt32()});
        }
        catch(Exception e) when(e is not OutOfMemoryException)
        {
            log("desktop_shortcut_exit_unconfirmed",new{reason=e.GetType().Name});
        }
        finally {Disconnect();gate.Release();}
    }
    private void Disconnect()
    {
        var old = pipe; pipe = null; old?.Dispose();
        var process = Interlocked.Exchange(ref helper, null);
        if (process != null) { process.Exited -= HelperExited; process.Dispose(); }
        if (Access == WindowAccess.Ready) SetAccess(WindowAccess.Disconnected);
    }
    public void Dispose()
    {
        if (Interlocked.Exchange(ref disposed, 1) != 0) return;
        lifetime.Cancel();
        // EOF is authenticated by ownership of this private server endpoint.
        // The helper also waits on the exact owner process handle, including crash.
        Disconnect();
    }
    private static string ProcessImage(uint pid)
    {
        using var process = OpenProcess(0x1000, false, pid);
        if(process.IsInvalid) throw new Win32Exception();
        uint count=32768; var path=new StringBuilder((int)count);
        if(!QueryFullProcessImageName(process,0,path,ref count)) throw new Win32Exception();
        return path.ToString();
    }
    [DllImport("kernel32.dll", SetLastError=true)] private static extern SafeProcessHandle OpenProcess(uint access,bool inherit,uint pid);
    [DllImport("kernel32.dll", CharSet=CharSet.Unicode,SetLastError=true)] private static extern bool QueryFullProcessImageName(SafeProcessHandle process,uint flags,StringBuilder path,ref uint length);
    [DllImport("kernel32.dll", SetLastError = true)] private static extern bool GetNamedPipeClientProcessId(SafePipeHandle pipe, out uint process);
    [DllImport("user32.dll")] private static extern bool AllowSetForegroundWindow(uint process);
}

// Installed on the WPF dispatcher (which pumps WinEvents), before UAC is shown.
// Together with the backend's opaque window generation, this invalidates the
// original click when its HWND is destroyed while consent is pending.
internal sealed class WindowActionObservation : IDisposable
{
    private readonly IntPtr target;
    private readonly WinEvent callback;
    private IntPtr hook;
    private int expired;
    internal bool Expired => Volatile.Read(ref expired) != 0;
    internal WindowActionObservation(IntPtr target)
    {
        this.target = target; callback = OnEvent;
        hook = SetWinEventHook(0x8001, 0x8001, IntPtr.Zero, callback, 0, 0, 0);
        if (hook == IntPtr.Zero) throw new Win32Exception();
    }
    private void OnEvent(IntPtr source, uint evt, IntPtr window, int objectId, int child, uint thread, uint time) { if (window == target && objectId == 0 && child == 0) Interlocked.Exchange(ref expired, 1); }
    public void Dispose() { if (hook != IntPtr.Zero) { UnhookWinEvent(hook); hook = IntPtr.Zero; } GC.KeepAlive(callback); }
    private delegate void WinEvent(IntPtr hook, uint evt, IntPtr window, int objectId, int child, uint thread, uint time);
    [DllImport("user32.dll", SetLastError = true)] private static extern IntPtr SetWinEventHook(uint min, uint max, IntPtr module, WinEvent callback, uint pid, uint thread, uint flags);
    [DllImport("user32.dll")] private static extern bool UnhookWinEvent(IntPtr hook);
}
