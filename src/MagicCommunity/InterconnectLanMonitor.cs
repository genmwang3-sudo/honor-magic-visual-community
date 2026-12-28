using System.IO;
using System.Net;
using System.Net.Http;
using System.Net.NetworkInformation;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace MagicCommunity;

// Monitor only while enabled. A current, authenticated receiver can follow
// the active physical LAN. A legacy receiver remains on its verified endpoint.
internal sealed class InterconnectLanMonitor : IDisposable
{
    internal sealed record Adapter(string Id,string Name,bool Wireless,bool Up,string[] Addresses,int Index,string Description="",uint RouteMetric=uint.MaxValue,bool UsbTether=false);
    internal sealed record Selection(string Id,string Name,string Host,int Index);
    internal sealed record State(bool Ready,string Reason,string? Address,int Index,string? PeerId,int Port,bool Legacy,string Code="waiting");
    internal interface IAdapters{Adapter[] Read();Adapter[] Read(bool inspectUsb)=>Read();event EventHandler? Changed;}
    internal sealed class WindowsAdapters:IAdapters
    {
        private EventHandler? changed;
        private nint routeHandle;
        private readonly RouteCallback callback;
        internal WindowsAdapters()=>callback=RouteChanged;

        // Route preferences may change without any address or link change.
        // Queue the work: cancellation must never run on the IP Helper callback.
        private delegate void RouteCallback(nint context,nint row,int kind);
        [DllImport("iphlpapi.dll")]
        private static extern uint NotifyRouteChange2(ushort family,RouteCallback callback,nint context,byte initial,out nint handle);
        [DllImport("iphlpapi.dll")]
        private static extern uint CancelMibChangeNotify2(nint handle);
        [DllImport("iphlpapi.dll")]
        private static extern uint GetIpForwardTable([Out] byte[]? table,ref uint bytes,bool sorted);
        private int routeQueued;
        private void RouteChanged(nint context,nint row,int kind)
        {
            if(Interlocked.Exchange(ref routeQueued,1)!=0)return;
            ThreadPool.QueueUserWorkItem(_=>{
                Interlocked.Exchange(ref routeQueued,0);
                changed?.Invoke(this,EventArgs.Empty);
            });
        }
        public event EventHandler? Changed{
            add{
                if(changed is null){
                    NetworkChange.NetworkAddressChanged+=AddressChanged;
                    NetworkChange.NetworkAvailabilityChanged+=AvailabilityChanged;
                    if(OperatingSystem.IsWindows())NotifyRouteChange2((ushort)AddressFamily.InterNetwork,callback,0,0,out routeHandle);
                }
                changed+=value;
            }
            remove{
                changed-=value;
                if(changed is null){
                    if(routeHandle!=0){CancelMibChangeNotify2(routeHandle);routeHandle=0;GC.KeepAlive(callback);}
                    NetworkChange.NetworkAddressChanged-=AddressChanged;
                    NetworkChange.NetworkAvailabilityChanged-=AvailabilityChanged;
                }
            }
        }
        private void AddressChanged(object? sender,EventArgs args)=>changed?.Invoke(this,EventArgs.Empty);
        private void AvailabilityChanged(object? sender,NetworkAvailabilityEventArgs args)=>changed?.Invoke(this,EventArgs.Empty);

        // MIB_IPFORWARDTABLE starts with a DWORD count. Each MIB_IPFORWARDROW
        // has 14 DWORDs; Metric1 includes the interface cost on supported Windows.
        internal static Dictionary<int,uint> DefaultRoutes(ReadOnlySpan<byte> table)
        {
            var result=new Dictionary<int,uint>();
            const int rowSize=14*sizeof(uint);
            if(table.Length<4||BitConverter.ToUInt32(table)>(table.Length-4)/rowSize)return result;
            int count=BitConverter.ToInt32(table);
            for(int i=0;i<count;i++){
                var row=table.Slice(4+i*rowSize,rowSize);
                if(BitConverter.ToUInt32(row)!=0||BitConverter.ToUInt32(row[4..])!=0||
                    BitConverter.ToUInt32(row[20..]) is not (3 or 4))continue;
                int index=BitConverter.ToInt32(row[16..]);uint metric=BitConverter.ToUInt32(row[36..]);
                if(index>0&&metric<result.GetValueOrDefault(index,uint.MaxValue))result[index]=metric;
            }
            return result;
        }
        private static Dictionary<int,uint> ReadRoutes()
        {
            if(!OperatingSystem.IsWindows())return [];
            uint bytes=0;
            for(int i=0;i<3&&bytes<=4*1024*1024;i++){
                byte[]? table=bytes==0?null:new byte[bytes];
                uint error=GetIpForwardTable(table,ref bytes,false);
                if(error==0&&table is not null)return DefaultRoutes(table);
                if(error!=122)break; // ERROR_INSUFFICIENT_BUFFER, including a concurrent change
            }
            return [];
        }
        // Reading bus evidence is opt-in. A user can rename an adapter, and RNDIS
        // also exists on non-USB buses. Do not persist/log the device instance path.
        internal static bool UsbNetwork(string? instance,string? service,string description)
        {
            if (instance is null || !instance.StartsWith(@"USB\VID_",StringComparison.OrdinalIgnoreCase))return false;
            return string.Equals(service,"UsbNcm",StringComparison.OrdinalIgnoreCase) ||
                   string.Equals(service,"RNDISMP",StringComparison.OrdinalIgnoreCase) ||
                   string.Equals(service,"RNDISMP6",StringComparison.OrdinalIgnoreCase) ||
                   Regex.IsMatch(description,@"\b(?:RNDIS|(?:remote|远程)[\s_-]*NDIS|(?:USB|CDC)[\s_-]*NCM)(?![a-z0-9])",
                       RegexOptions.IgnoreCase|RegexOptions.CultureInvariant);
        }
        private static bool VerifiedUsb(NetworkInterface adapter)
        {
            if (!OperatingSystem.IsWindows() || !Guid.TryParse(adapter.Id,out var id))return false;
            try{
                const string network=@"SYSTEM\CurrentControlSet\Control\Network\{4d36e972-e325-11ce-bfc1-08002be10318}\";
                using var nic=Microsoft.Win32.Registry.LocalMachine.OpenSubKey(network+id.ToString("B")+@"\Connection");
                if(nic?.GetValue("PnpInstanceID") is not string path ||
                   !path.StartsWith(@"USB\VID_",StringComparison.OrdinalIgnoreCase))return false;
                if(UsbNetwork(path,null,adapter.Description))return true;
                using var device=Microsoft.Win32.Registry.LocalMachine.OpenSubKey(@"SYSTEM\CurrentControlSet\Enum\"+path);
                return UsbNetwork(path,device?.GetValue("Service") as string,adapter.Description);
            }catch(Exception error)when(error is UnauthorizedAccessException or IOException or System.Security.SecurityException or ArgumentException){
                return false;
            }
        }
        public Adapter[] Read()=>Read(false);
        public Adapter[] Read(bool inspectUsb){
            // Strict USB selection does not rank default Internet routes.
            var result=new List<Adapter>();var routes=inspectUsb?null:ReadRoutes();
            foreach(var n in NetworkInterface.GetAllNetworkInterfaces()){
                if(n.NetworkInterfaceType is not (NetworkInterfaceType.Wireless80211 or NetworkInterfaceType.Ethernet))continue;
                // Keep conflicting addresses visible. Selection and binding filter virtual adapters.
                try{var ip=n.GetIPProperties();int index=ip.GetIPv4Properties()?.Index??0;result.Add(new(n.Id,n.Name,n.NetworkInterfaceType==NetworkInterfaceType.Wireless80211,n.OperationalStatus==OperationalStatus.Up,
                    ip.UnicastAddresses.Where(a=>a.Address.AddressFamily==AddressFamily.InterNetwork&&Private(a.Address.ToString())).Select(a=>a.Address.ToString()).Distinct().ToArray(),index,n.Description,routes?.GetValueOrDefault(index,uint.MaxValue)??uint.MaxValue,
                    inspectUsb&&n.NetworkInterfaceType==NetworkInterfaceType.Ethernet&&n.OperationalStatus==OperationalStatus.Up&&VerifiedUsb(n)));}
                catch(NetworkInformationException){result.Add(new(n.Id,n.Name,n.NetworkInterfaceType==NetworkInterfaceType.Wireless80211,false,[],0,n.Description));}
            }
            return result.ToArray();
        }
    }
    private readonly object gate=new();
    private readonly string file;
    private readonly IAdapters adapters;
    private readonly Func<object,CancellationToken,Task<JsonElement>> apply;
    private readonly Func<TimeSpan,CancellationToken,Task> delay;
    private readonly SemaphoreSlim serial=new(1,1);
    private readonly CancellationTokenSource stop=new();
    private CancellationTokenSource? pending;
    private string? id,name,acknowledgedHost,peerId;
    private int port;
    private long generation;
    private bool disposed,legacy,lastApplySucceeded,followLan,transferActive,deferred;
    private bool usbOnly;
    private string? appliedTuple;
    internal bool CanSwitchTransport { get { lock(gate)return !disposed && !transferActive && (id is null||followLan&&!legacy); } }
    internal void SetUsbOnly(bool enabled)
    {
        lock(gate){
            if(disposed||usbOnly==enabled)return;
            usbOnly=enabled;
        }
        RequestUpdate(true);
    }
    private State state=new(false,"等待确认已授权局域网",null,0,null,0,false);
    internal event EventHandler? Changed;
    internal State Status{get{lock(gate)return state;}}
    internal InterconnectLanMonitor(string directory,Func<object,CancellationToken,Task<JsonElement>> apply,IAdapters? adapters=null,Func<TimeSpan,CancellationToken,Task>? delay=null,bool usbOnly=false)
    {
        file=Path.Combine(Path.GetFullPath(directory),"interconnect-interface.json");this.apply=apply;this.adapters=adapters??new WindowsAdapters();this.delay=delay??Task.Delay;
        this.usbOnly=usbOnly;
        this.adapters.Changed+=NetworkChanged;
    }
    internal static bool SafeId(string value)=>!string.IsNullOrWhiteSpace(value)&&value.Length<=128&&!value.Any(char.IsControl);
    internal static bool SafeName(string value)=>!string.IsNullOrWhiteSpace(value)&&value.Length<=256&&!value.Any(char.IsControl)&&!Regex.IsMatch(value,"vpn|virtual|tailscale|wireguard|wintun|vgate|loopback",RegexOptions.IgnoreCase|RegexOptions.CultureInvariant);
    private static bool Virtual(string value)=>Regex.IsMatch(value,"vpn|virtual|tailscale|wireguard|wintun|vgate|loopback|zerotier|vmware|hyper-v|vethernet|tap windows|tap-",RegexOptions.IgnoreCase|RegexOptions.CultureInvariant);
    internal static bool SafeAdapter(Adapter value)=>SafeId(value.Id)&&SafeName(value.Name)&&!Virtual(value.Name+" "+value.Description);
    internal static bool Private(string value){if(!IPAddress.TryParse(value,out var ip)||ip.AddressFamily!=AddressFamily.InterNetwork||ip.ToString()!=value)return false;var b=ip.GetAddressBytes();return b[0]==10||b[0]==192&&b[1]==168||b[0]==172&&b[1] is >=16 and <=31;}
    private static bool Peer(string? value)=>value?.Length==64&&value.All(c=>c is >= '0' and <= '9' or >= 'a' and <= 'f');
    private static Selection? Remembered(string file){
        try{if(!File.Exists(file)||new FileInfo(file).Length>8192)return null;var selection=JsonSerializer.Deserialize<Selection>(File.ReadAllText(file));return selection is not null&&SafeId(selection.Id)&&SafeName(selection.Name)&&Private(selection.Host)?selection:null;}catch(Exception error)when(error is IOException or JsonException or UnauthorizedAccessException){return null;}
    }
    internal sealed class NetworkUnavailable(string message):IOException(message);
    // A phone's USB tether can be the cheapest Internet route while peers on
    // its Wi-Fi hotspot live on a different LAN. Match driver descriptions,
    // not editable interface names or ordinary USB Ethernet controllers.
    private static bool RemoteNdis(Adapter adapter)=>!adapter.Wireless&&Regex.IsMatch(adapter.Description,
        @"\b(?:RNDIS|(?:remote|远程)[\s_-]*NDIS)(?![a-z0-9])",RegexOptions.IgnoreCase|RegexOptions.CultureInvariant);
    internal static Selection Select(Adapter[] all,string? previousId=null,bool usbOnly=false)
    {
        var eligible=all.Where(a=>SafeAdapter(a)&&a.Up&&a.Index>0)
            .Select(a=>(Adapter:a,Addresses:a.Addresses.Where(Private).Distinct().ToArray()))
            .Where(row=>row.Addresses.Length==1&&
                all.Count(n=>n.Addresses.Contains(row.Addresses[0],StringComparer.Ordinal))==1&&
                all.Count(n=>n.Id==row.Adapter.Id)==1).ToArray();
        if(usbOnly){
            // One physical USB network, not simply the preferred Internet route.
            // The paired endpoint must still prove its identity over that link.
            var links=eligible.Where(row=>!row.Adapter.Wireless&&row.Adapter.UsbTether).ToArray();
            if(links.Length==0)throw new NetworkUnavailable("等待 USB 连接，请用数据线接入手机并打开 USB 网络共享。");
            if(links.Length!=1)throw new NetworkUnavailable("检测到多个 USB 共享网络，请只保留需要连接的一台。");
            var link=links[0];
            return new(link.Adapter.Id,link.Adapter.Name,link.Addresses[0],link.Adapter.Index);
        }
        // DHCP may expose a new WLAN address before installing its route.
        // A local-only WLAN stays eligible but cannot displace a routed USB link.
        bool routedWlan=eligible.Any(row=>row.Adapter.Wireless&&row.Adapter.RouteMetric!=uint.MaxValue);
        var candidates=eligible.Where(row=>!routedWlan||!RemoteNdis(row.Adapter))
            .OrderBy(row=>row.Adapter.RouteMetric)
            .ThenByDescending(row=>row.Adapter.Id==previousId).ToArray();
        if(candidates.Length==0)throw new NetworkUnavailable("未找到可用局域网，请连接 Wi-Fi 或网线，并检查是否有重复地址。");
        var best=candidates[0];
        if(candidates.Length>1&&best.Adapter.RouteMetric==candidates[1].Adapter.RouteMetric&&best.Adapter.Id!=previousId)
            throw new NetworkUnavailable("多个局域网优先级相同，请确认 Windows 默认网络后刷新。");
        return new(best.Adapter.Id,best.Adapter.Name,best.Addresses[0],best.Adapter.Index);
    }
    // r5 retained an address, not a durable NIC id. Pin any usable evidence
    // present during this wait so a replacement adapter cannot take it over.
    internal static string? LegacyCandidateId(Adapter[] adapters,string host)
    {
        var physical=adapters.Where(SafeAdapter).ToArray();
        var matches=physical.Where(a=>a.Addresses.Contains(host,StringComparer.Ordinal)).ToArray();
        if(matches.Length==1)return matches[0].Id;
        if(matches.Length!=0)return null;
        if(physical.Length==1)return physical[0].Id;
        var disconnected=physical.Where(a=>!a.Up&&!a.Addresses.Any(Private)).ToArray();
        return disconnected.Length==1?disconnected[0].Id:null;
    }
    internal static Selection SelectLegacy(Adapter[] adapters,string host,string? expectedId=null)
    {
        if(!Private(host))throw new IOException("旧版互联的网络地址无法核验，请通过独立接收端选择网络。");
        var owners=adapters.Where(a=>a.Addresses.Contains(host,StringComparer.Ordinal)).ToArray();
        var matches=owners.Where(a=>a.Up).ToArray();
        if(matches.Length==0)throw new IOException("等待旧版互联的原地址恢复；地址已变更时，请通过独立接收端选择网络。");
        if(owners.Length!=1)throw new IOException("旧版互联的原地址出现在多个网卡上，请通过独立接收端选择网络。");
        var candidate=matches[0];
        if(!SafeAdapter(candidate)||candidate.Index<=0||expectedId is not null&&candidate.Id!=expectedId||
            candidate.Addresses.Where(Private).Distinct().Count()!=1)
            throw new IOException("旧版互联无法确认原网卡，请通过独立接收端核对网络。");
        return new(candidate.Id,candidate.Name,host,candidate.Index);
    }
    internal static void RememberValidatedLegacy(string directory,Selection value)
    {
        string file=Path.Combine(Path.GetFullPath(directory),"interconnect-interface.json");
        if(!File.Exists(file)){
            try{Persist(file,value,overwrite:false);return;}
            catch(IOException)when(File.Exists(file)){} // Another starter may have won the lease.
        }
        var existing=Remembered(file);
        if(existing?.Id!=value.Id||existing.Host!=value.Host)
            throw new IOException("旧版互联网卡记录已变化，请通过独立接收端核对网络。");
    }
    internal static Selection SelectAndRemember(string directory,IAdapters? source=null,bool usbOnly=false){
        string file=Path.Combine(Path.GetFullPath(directory),"interconnect-interface.json");var old=Remembered(file);
        var value=Select((source??new WindowsAdapters()).Read(usbOnly),old?.Id,usbOnly);Persist(file,value);return value;
    }
    // A modern receiver uses the previous adapter only to break a route tie.
    internal static Selection? ReadRemembered(string directory)=>Remembered(Path.Combine(Path.GetFullPath(directory),"interconnect-interface.json"));
    private static void Persist(string file,Selection value,bool overwrite=true)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(file)!);
        string temporary=file+".pending-"+Guid.NewGuid().ToString("N");
        try{File.WriteAllText(temporary,JsonSerializer.Serialize(value));File.Move(temporary,file,overwrite);}
        finally{if(File.Exists(temporary))File.Delete(temporary);}
    }
    internal bool Configure(JsonElement settings,bool newInstance=false)
    {
        string? Text(string key)=>settings.TryGetProperty(key,out var v)&&v.ValueKind==JsonValueKind.String?v.GetString():null;
        var host=Text("host");
        if(host is null&&Uri.TryCreate(Text("address"),UriKind.Absolute,out var origin))host=origin.Host;
        string? given=Text("interfaceId"),peer=Text("peerId");
        if(given=="")given=null; // r5 used both absent and empty IDs before its first confirmed binding.
        int endpointPort=settings.TryGetProperty("port",out var pt)&&pt.ValueKind==JsonValueKind.Number&&pt.TryGetInt32(out var pn)?pn:0;
        bool follows=settings.TryGetProperty("followLan",out var flag)&&flag.ValueKind==JsonValueKind.True&&SafeId(given??"")&&Peer(peer);
        lock(gate){
            if(disposed)return false;
            if(id is not null&&!newInstance&&followLan==follows&&(!Peer(peerId)||peer==peerId)&&
                (given is null||given==id||followLan&&follows))return true;
        }
        var old=Remembered(file);
        string? chosen=SafeId(given??"")?given:old?.Id;
        if(chosen is null&&host is not null){
            try{chosen=SelectLegacy(adapters.Read(),host).Id;}catch(IOException){}
        }
        lock(gate){
            if(disposed)return false;
            if(chosen is null||!SafeId(chosen)||given is not null&&!SafeId(given)||Peer(peerId)&&peer!=peerId||
               !follows&&((old is not null&&old.Id!=chosen)||(id is not null&&id!=chosen))){
                if(state.Code=="identity_rejected")return false;
                ++generation;pending?.Cancel();id=null;lastApplySucceeded=false;
                state=new(false,"本机接收端或网卡身份不匹配，请核对后重新开启互联",null,0,null,0,false,"identity_rejected");
                Notify();return false;
            }
            id=chosen;name=Text("interfaceName")??old?.Name;
            acknowledgedHost=Private(host??"")?host:null;
            peerId=Peer(peer)?peer:null;port=endpointPort;legacy=false;followLan=follows;lastApplySucceeded=false;appliedTuple=null;
            transferActive=deferred=false;
        }
        RequestUpdate(true);return true;
    }
    private void Notify(){foreach(var handler in Changed?.GetInvocationList()??[])try{((EventHandler)handler)(this,EventArgs.Empty);}catch(Exception error)when(error is not OutOfMemoryException){}}
    private void NetworkChanged(object? sender,EventArgs args)=>RequestUpdate();
    // An authenticated job event, not a timer, releases a preference-only
    // switch. Re-evaluate the network then; never replay an old destination.
    internal void SetTransferActive(bool active)
    {
        lock(gate){
            if(disposed||transferActive==active)return;
            transferActive=active;
            if(active||!deferred)return;
            deferred=false;
        }
        RequestUpdate();
    }
    private Selection? Candidate(string currentId,bool follow,bool wired,out string reason,out Adapter[] all)
    {
        all=[];
        try{
            all=adapters.Read(wired);
            if(wired&&!follow)throw new NetworkUnavailable("旧接收端不支持有线切换，请先关闭有线模式并更新互联。");
            var choice=follow?Select(all,currentId,wired):Select(all.Where(a=>a.Id==currentId).ToArray());
            // The receiver must never be given a duplicate local IPv4, even on legacy paths.
            reason="";
            return SelectLegacy(all,choice.Host,choice.Id);
        }catch(Exception error)when(error is IOException or NetworkInformationException or InvalidOperationException){
            reason=error is NetworkUnavailable?error.Message:"局域网暂不可用，等待网络恢复";
            return null;
        }
    }
    private static string Key(Selection? value)=>value is null?"paused":string.Join('\n',value.Id,value.Name,value.Host,value.Index.ToString());
    internal void RequestUpdate(bool force=false)
    {
        string current;bool follow,mayDefer,wired;long observed;
        lock(gate){
            if(disposed||id is null)return;
            current=id;follow=followLan;wired=usbOnly;observed=generation;
            mayDefer=follow&&transferActive&&lastApplySucceeded&&state.Ready;
        }
        if(!force||mayDefer){
            var next=Candidate(current,follow,wired,out _,out var all);
            lock(gate){
                if(observed!=generation||!force&&lastApplySucceeded&&appliedTuple==Key(next))return;
                if(mayDefer&&transferActive&&next is not null&&next.Id!=current&&state.Address is {} address){
                    // Address loss, ambiguity or a substituted NIC always wins over a job.
                    try{
                        if(all.Count(a=>a.Id==current)==1&&Key(SelectLegacy(all,address,current))==appliedTuple){
                            deferred=true;return;
                        }
                    }catch(IOException){/* The old endpoint is no longer valid. */}
                }
            }
        }
        CancellationToken token;long epoch;
        lock(gate){
            if(disposed||id is null||observed!=generation)return;
            pending?.Cancel();pending?.Dispose();pending=CancellationTokenSource.CreateLinkedTokenSource(stop.Token);
            token=pending.Token;epoch=++generation;lastApplySucceeded=deferred=false;
            state=new(false,"正在确认当前局域网",null,0,null,0,legacy,"checking");
        }
        Notify();_=Update(epoch,token);
    }
    private async Task Update(long epoch,CancellationToken cancellation)
    {
        bool held=false;
        try{
            await delay(TimeSpan.FromMilliseconds(250),cancellation);await serial.WaitAsync(cancellation);held=true;
            string current;string? oldHost,expectedPeer,oldName;bool oldProtocol,follow,wired;int nextPort;
            lock(gate){
                if(disposed||epoch!=generation||id is null)return;
                current=id;oldName=name;oldHost=acknowledgedHost;oldProtocol=legacy;follow=followLan;wired=usbOnly;expectedPeer=peerId;nextPort=port;
            }
            var target=Candidate(current,follow,wired,out string reason,out _);
            var desired=target?.Host;
            string? nextPeer=expectedPeer;
            if(!oldProtocol){
                try{
                    var result=await apply(new{interfaceId=target?.Id??current,interfaceName=target?.Name??oldName??"",
                        host=desired,followLan=follow,peerId=expectedPeer,usbOnly=wired},cancellation);
                    if(!result.TryGetProperty("paused",out var paused)||paused.ValueKind!=(target is null?JsonValueKind.True:JsonValueKind.False))
                        throw new InvalidDataException("接收端未确认网络状态。");
                    if(target is not null){
                        nextPeer=result.GetProperty("peerId").GetString();
                        if(result.GetProperty("host").GetString()!=desired||!result.GetProperty("port").TryGetInt32(out nextPort)||
                           nextPort is not (18443 or 18444 or 18445 or 18449 or 18451 or 18453)||
                           !Peer(nextPeer)||expectedPeer is not null&&nextPeer!=expectedPeer||
                           follow&&result.GetProperty("interfaceId").GetString()!=target.Id)
                            throw new InvalidDataException("接收端未确认网络地址。");
                    }
                }catch(HttpRequestException error)when(!follow&&error.StatusCode==HttpStatusCode.NotFound){oldProtocol=true;}
            }
            lock(gate){
                if(disposed||epoch!=generation)return;
                bool ready=target is not null&&(!oldProtocol||desired==oldHost&&target.Id==current);
                bool moved=ready&&(desired!=oldHost||target!.Id!=current||port!=nextPort);
                if(ready){
                    Persist(file,target!);id=target!.Id;name=target.Name;peerId=nextPeer;port=nextPort;
                    reason=oldProtocol?"旧接收端仅原地址可用":moved?"已切换至当前局域网":"当前局域网就绪";
                }else if(oldProtocol)reason="旧接收端不支持网络重绑定，请重新开启互联";
                legacy=oldProtocol;if(!legacy)acknowledgedHost=desired;
                state=new(ready,reason,ready?desired:null,ready?target!.Index:0,peerId,ready?port:0,legacy,
                    ready?(moved?"switched":"ready"):"waiting");
                appliedTuple=Key(target);lastApplySucceeded=true;
            }
            Notify();
        }catch(OperationCanceledException)when(cancellation.IsCancellationRequested){}
        catch(Exception error)when(error is not OutOfMemoryException){
            var (code,message)=error switch{
                HttpRequestException{StatusCode:HttpStatusCode.Conflict}=>("ports_busy","互联端口被占用，请检查其他接收程序后刷新状态"),
                HttpRequestException{StatusCode:HttpStatusCode.Forbidden or HttpStatusCode.Unauthorized}=>("denied","本机接收端拒绝切换，请核对服务后重新开启互联"),
                HttpRequestException{StatusCode:HttpStatusCode.UnprocessableEntity}=>("address_changed","网络地址已变化，请刷新状态"),
                InvalidDataException=>("mismatch","网络或接收端身份未获确认，请重新开启互联"),
                _=>("unconfirmed","网络重绑定未获确认，等待网络变化或刷新")
            };
            lock(gate){if(disposed||epoch!=generation)return;lastApplySucceeded=false;state=new(false,message,null,0,null,0,false,code);}
            Notify();
        }
        finally{if(held)serial.Release();}
    }
    public void Dispose(){lock(gate){if(disposed)return;disposed=true;++generation;pending?.Cancel();stop.Cancel();}adapters.Changed-=NetworkChanged;pending?.Dispose();}
}
