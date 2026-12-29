using System.Net;
using System.Net.Sockets;
using System.Runtime.InteropServices;

namespace MagicCommunity;

// Discovery is a locator only. Nothing in this advertisement grants trust.
// Changed can be raised on a DNS callback thread; UI consumers marshal it.
internal sealed class InterconnectDnsSd : IDisposable
{
    internal const string ServiceType = "_magic-link._tcp.local";
    internal const uint Pending = 9506;
    internal enum Stage { Stopped, Registering, Registered, Stopping, Failed, Disposed }
    internal sealed record State(Stage Phase, long Generation, string Reason, uint Error = 0, bool CleanupPending = false);
    internal sealed record Advertisement(string PeerId, string Address, int Port, int InterfaceIndex)
    {
        internal string HostName => "mv-" + PeerId[..32] + ".local";
        internal string InstanceName => "mv-" + PeerId[..32] + "." + ServiceType;
        internal KeyValuePair<string, string>[] Properties => [new("id", PeerId), new("v", "1")];
    }
    // Kept at the native boundary so tests exercise the actual request buffers,
    // callback ownership and freeing code, without loading/calling dnsapi.dll.
    internal interface IApi
    {
        nint Construct(Advertisement value);
        uint Register(nint request, nint cancel);
        uint Cancel(nint cancel);
        uint DeRegister(nint request);
        void FreeInstance(nint instance);
    }
    [UnmanagedFunctionPointer(CallingConvention.Winapi)]
    internal delegate void NativeComplete(uint status, nint context, nint instance);
    [StructLayout(LayoutKind.Sequential)]
    internal struct RegisterRequest
    {
        internal uint Version, InterfaceIndex;
        internal nint Instance, Callback, Context, Credentials;
        internal int UnicastEnabled;
    }
    private enum Phase { Starting, Pending, Registered, Removing, RemovePending, RemoveFailed, Closed }
    private readonly object gate = new();
    private readonly IApi api;
    private Advertisement? desired;
    private Entry? current;
    private long generation, attempted = -1;
    private bool disposed;
    private State state = new(Stage.Stopped, 0, "广播未开启");
    internal event EventHandler? Changed;
    internal State Status { get { lock (gate) return state; } }
    internal InterconnectDnsSd() : this(new WindowsApi()) { }
    internal InterconnectDnsSd(IApi api) { this.api = api ?? throw new ArgumentNullException(nameof(api)); }

    internal static bool TryAdvertisement(string peerId, string address, int port, int interfaceIndex, out Advertisement? result)
    {
        result = null;
        if (peerId is null || peerId.Length != 64 || peerId.Any(c => !(c is >= '0' and <= '9' or >= 'a' and <= 'f'))
            || interfaceIndex <= 0 || port is not (18443 or 18444 or 18445 or 18449 or 18451 or 18453)
            || !IPAddress.TryParse(address, out var ip) || ip.AddressFamily != AddressFamily.InterNetwork || ip.ToString() != address) return false;
        var b = ip.GetAddressBytes();
        if (!(b[0] == 10 || b[0] == 172 && b[1] is >= 16 and <= 31 || b[0] == 192 && b[1] == 168)) return false;
        result = new(peerId, address, port, interfaceIndex); return true;
    }
    internal void Update(string peerId, string address, int port, int interfaceIndex)
    {
        lock (gate)
        {
            ObjectDisposedException.ThrowIf(disposed, this);
            if (!TryAdvertisement(peerId, address, port, interfaceIndex, out var next))
            {
                desired = null; ++generation; Retire();
                Set(Stage.Failed, "发现参数无效；未广播", 87);
            }
            else if (desired == next && current is { Retired: false, Phase: Phase.Starting or Phase.Pending or Phase.Registered }) return;
            else { desired = next; ++generation; Retire(); Pump(); }
        }
        Notify();
    }
    internal void Stop()
    {
        lock (gate) { if (current is null && desired is null && (disposed || state.Phase == Stage.Stopped)) return; desired = null; ++generation; Retire(); Pump(); }
        Notify();
    }
    public void Dispose()
    {
        lock (gate) { if (disposed) return; disposed = true; desired = null; ++generation; Retire(); Pump(); }
        Notify();
    }
    private void Set(Stage phase, string reason, uint error = 0) => state = new(phase, generation, reason, error, current is not null && current.Retired);
    private void Notify()
    {
        // An event subscriber must never throw across an unmanaged callback.
        foreach (var handler in Changed?.GetInvocationList() ?? [])
            try { ((EventHandler)handler)(this, EventArgs.Empty); } catch { }
    }
    private void Pump()
    {
        if (current is not null) return;
        if (desired is null) { Set(disposed ? Stage.Disposed : Stage.Stopped, disposed ? "广播已退出" : "广播已停止"); return; }
        if (attempted == generation) return; // Retry only on an explicit update/network event.
        attempted = generation;
        Entry? entry = null;
        try
        {
            entry = new Entry(this, desired); current = entry; Set(Stage.Registering, "正在注册局域网发现");
            uint result = entry.Call(() => api.Register(entry.Request, entry.CancelHandle));
            if (entry.Phase == Phase.Starting)
            {
                if (result == Pending) entry.Phase = Phase.Pending;
                else { Finish(entry); Set(Stage.Failed, "系统未接受发现注册", result); }
            }
            if (current == entry && entry.Retired) Retire();
        }
        catch (Exception error) when (error is not OutOfMemoryException)
        {
            if (entry is not null && current == entry) Finish(entry);
            Set(Stage.Failed, error is DllNotFoundException or EntryPointNotFoundException or PlatformNotSupportedException
                ? "系统不支持局域网发现；可使用二维码连接" : "局域网发现注册失败", Error(error));
        }
    }
    private static uint Error(Exception error) => unchecked((uint)error.HResult);
    private void Retire()
    {
        if (current is not { } entry) return;
        entry.Retired = true;
        Set(Stage.Stopping, "正在撤销旧的发现注册");
        try
        {
            if (entry.Phase == Phase.Pending && !entry.CancelSent)
            {
                entry.CancelSent = true;
                uint result = entry.Call(() => api.Cancel(entry.CancelHandle));
                // Cancel success is not completion. Request/cancel/delegate buffers
                // remain rooted until the completion callback has arrived.
                if (current == entry && result is not (0 or 1223)) Set(Stage.Failed, "发现取消尚未确认", result);
            }
            else if (entry.Phase is Phase.Registered or Phase.RemoveFailed)
            {
                entry.Phase = Phase.Removing;
                uint result = entry.Call(() => api.DeRegister(entry.Request));
                if (entry.Phase == Phase.Removing)
                {
                    if (result == Pending) entry.Phase = Phase.RemovePending;
                    else { entry.Phase = Phase.RemoveFailed; Set(Stage.Failed, "发现撤销失败；可再次停止重试", result); }
                }
            }
        }
        catch (Exception error) when (error is not OutOfMemoryException)
        {
            if (entry.Phase == Phase.Removing) entry.Phase = Phase.RemoveFailed;
            Set(Stage.Failed, "发现撤销尚未确认", Error(error));
        }
    }
    private void Complete(Entry entry, uint status)
    {
        bool notify;
        lock (gate)
        {
            if (current != entry || entry.Phase == Phase.Closed) return;
            notify = !entry.InNativeCall;
            if (entry.Phase is Phase.Starting or Phase.Pending)
            {
                if (status == 0)
                {
                    entry.Phase = Phase.Registered;
                    if (entry.Retired) Retire();
                    else Set(Stage.Registered, "局域网发现已注册");
                }
                else
                {
                    bool retired = entry.Retired;
                    Finish(entry);
                    if (retired) Pump(); else Set(Stage.Failed, "局域网发现注册失败", status);
                }
            }
            else if (entry.Phase is Phase.Removing or Phase.RemovePending)
            {
                if (status == 0) { Finish(entry); Pump(); }
                else { entry.Phase = Phase.RemoveFailed; Set(Stage.Failed, "发现撤销失败；可再次停止重试", status); }
            }
        }
        if (notify) Notify();
    }
    private void Finish(Entry entry)
    {
        entry.Phase = Phase.Closed;
        if (current == entry) current = null;
        entry.RequestRelease();
    }
    private sealed class Entry
    {
        private readonly InterconnectDnsSd owner;
        private readonly NativeComplete callback;
        private GCHandle root;
        internal readonly nint Instance;
        internal nint Request, CancelHandle;
        internal Phase Phase = Phase.Starting;
        internal bool Retired, CancelSent;
        private int nativeDepth, callbackDepth;
        internal bool InNativeCall => nativeDepth != 0;
        private bool releaseRequested, released;
        internal Entry(InterconnectDnsSd owner, Advertisement ad)
        {
            this.owner = owner; callback = OnComplete;
            Instance = owner.api.Construct(ad);
            if (Instance == 0) throw new InvalidOperationException("DnsServiceConstructInstance failed");
            try
            {
                root = GCHandle.Alloc(this);
                Request = Marshal.AllocHGlobal(Marshal.SizeOf<RegisterRequest>());
                CancelHandle = Marshal.AllocHGlobal(nint.Size); Marshal.WriteIntPtr(CancelHandle, 0);
                var request = new RegisterRequest { Version = 1, InterfaceIndex = (uint)ad.InterfaceIndex, Instance = Instance,
                    Callback = Marshal.GetFunctionPointerForDelegate(callback), Context = GCHandle.ToIntPtr(root), UnicastEnabled = 0 };
                Marshal.StructureToPtr(request, Request, false);
            }
            catch { RequestRelease(); throw; }
        }
        internal uint Call(Func<uint> action)
        {
            ++nativeDepth;
            try { return action(); }
            finally { --nativeDepth; ReleaseIfSafe(); }
        }
        internal void RequestRelease() { releaseRequested = true; ReleaseIfSafe(); }
        private void ReleaseIfSafe()
        {
            if (!releaseRequested || released || nativeDepth != 0 || callbackDepth != 0) return;
            released = true;
            if (Request != 0) { Marshal.FreeHGlobal(Request); Request = 0; }
            if (CancelHandle != 0) { Marshal.FreeHGlobal(CancelHandle); CancelHandle = 0; }
            owner.api.FreeInstance(Instance);
            if (root.IsAllocated) root.Free();
        }
        private void OnComplete(uint status, nint context, nint copy)
        {
            lock (owner.gate) ++callbackDepth;
            try { owner.Complete(this, status); }
            catch { /* Never unwind into dnsapi.dll. */ }
            finally
            {
                lock (owner.gate)
                {
                    // DNS callbacks own a separate instance copy; release it as
                    // documented. Do not double-free if a provider returns ours.
                    if (copy != 0 && copy != Instance) owner.api.FreeInstance(copy);
                    --callbackDepth; ReleaseIfSafe();
                }
            }
        }
    }
    private sealed class WindowsApi : IApi
    {
        public nint Construct(Advertisement value)
        {
            if (!OperatingSystem.IsWindowsVersionAtLeast(10)) throw new PlatformNotSupportedException();
            nint ip = Marshal.AllocHGlobal(4), keys = 0, values = 0;
            var strings = new List<nint>();
            try
            {
                Marshal.Copy(IPAddress.Parse(value.Address).GetAddressBytes(), 0, ip, 4);
                var properties = value.Properties;
                keys = Marshal.AllocHGlobal(2 * nint.Size); values = Marshal.AllocHGlobal(2 * nint.Size);
                for (int i = 0; i < 2; ++i)
                {
                    var key = Marshal.StringToHGlobalUni(properties[i].Key); strings.Add(key);
                    var item = Marshal.StringToHGlobalUni(properties[i].Value); strings.Add(item);
                    Marshal.WriteIntPtr(keys, i * nint.Size, key); Marshal.WriteIntPtr(values, i * nint.Size, item);
                }
                return DnsServiceConstructInstance(value.InstanceName, value.HostName, ip, 0, (ushort)value.Port, 0, 0, 2, keys, values);
            }
            finally { foreach (var item in strings) Marshal.FreeHGlobal(item); if (keys != 0) Marshal.FreeHGlobal(keys); if (values != 0) Marshal.FreeHGlobal(values); Marshal.FreeHGlobal(ip); }
        }
        public uint Register(nint request, nint cancel) => DnsServiceRegister(request, cancel);
        public uint Cancel(nint cancel) => DnsServiceRegisterCancel(cancel);
        public uint DeRegister(nint request) => DnsServiceDeRegister(request, 0);
        public void FreeInstance(nint instance) => DnsServiceFreeInstance(instance);
        [DllImport("dnsapi.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
        private static extern nint DnsServiceConstructInstance(string name, string host, nint ip4, nint ip6, ushort port, ushort priority, ushort weight, uint count, nint keys, nint values);
        [DllImport("dnsapi.dll", ExactSpelling = true)] private static extern uint DnsServiceRegister(nint request, nint cancel);
        [DllImport("dnsapi.dll", ExactSpelling = true)] private static extern uint DnsServiceRegisterCancel(nint cancel);
        [DllImport("dnsapi.dll", ExactSpelling = true)] private static extern uint DnsServiceDeRegister(nint request, nint cancel);
        [DllImport("dnsapi.dll", ExactSpelling = true)] private static extern void DnsServiceFreeInstance(nint instance);
    }
}