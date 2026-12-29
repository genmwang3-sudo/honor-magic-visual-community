using System.Diagnostics;
using System.IO;
using System.Net;
using System.Net.Http;
using System.Net.Http.Json;
using System.Net.NetworkInformation;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Security.Cryptography.X509Certificates;
using System.Text;
using System.Text.Json;
using System.Windows.Threading;

namespace MagicCommunity;

// Process-scoped receiver host. Opening the settings page never opens a browser
// or starts a listener. The explicit Enable button starts the private service.
internal sealed class InterconnectServiceHost : IInterconnectSettingsBackend, IInterconnectRefreshBackend, IDisposable
{
    private static readonly Dictionary<string,InterconnectServiceHost> Hosts=new(StringComparer.OrdinalIgnoreCase);
    internal static InterconnectServiceHost ForRoot(string root)
    {
        root=Path.GetFullPath(root);if(!Hosts.TryGetValue(root,out var host)||host.disposed)Hosts[root]=host=new(root);return host;
    }
    internal static void CloseAll(){foreach(var host in Hosts.Values)host.Dispose();Hosts.Clear();}
    private readonly Dispatcher ui=Dispatcher.CurrentDispatcher;
    private readonly string root;
    private bool unreadableSettings,blockedPayload;
    internal static event Action<string>? IntegrationChanged;
    private InterconnectSystemIntegration integration=new(false,false);
    internal bool ContextMenuEnabled=>integration.ContextMenu;
    internal void BindExplorer(Func<IInterconnectExplorer> factory)
    {
        if(explorer!=null||disposed)return;
        explorer=factory();
        SyncExplorer(); // Remove our stale verbs after an interrupted exit.
    }
    private IInterconnectExplorer? explorer;
    private bool CanRegister=>explorer!=null&&!disposed&&!legacyUnconfirmed&&native is {Online:true}&&integration.ContextMenu;
    internal bool ExplorerAllowed=>CanRegister&&integration.WindowsMenu;
    private void SyncExplorer(bool retry=false)
    {
        if(explorer==null)return;
        string? problem=explorer.Apply(ExplorerAllowed,retry);
        string? message=problem??(integration.WindowsMenu&&!ExplorerAllowed?"Windows 右键已暂停，互联恢复后自动启用。":null);
        if(integration.WindowsMessage!=message)integration=integration with{WindowsMessage=message};
    }
    // Created only by an explicit visit to Huawei Share. Its existing 75 s
    // expiration and network watcher own the only copy of the discovery result.
    internal HiShareTransfer? Nearby { get; private set; }
    internal HiShareTransfer OpenSharing(HiShareFiles files)
    {
        ui.VerifyAccess(); ObjectDisposedException.ThrowIf(disposed, this);
        return Nearby ??= new HiShareTransfer(files, new HiSharePorts(root));
    }
    private sealed record LegacySession(string Host,string PeerId,string? InterfaceId);
    private sealed class LegacyMigrationException(string message):IOException(message);
    private sealed class AutomaticStart(string? adapterId,LegacySession? legacy=null,bool manual=false)
    {
        internal readonly string? AdapterId=adapterId;
        internal readonly bool Manual=manual;
        internal readonly LegacySession? Legacy=legacy;
        internal EventHandler? Network;
        internal CancellationTokenSource? Debounce;
        internal string? AttemptedTuple;
        internal string? CandidateId=legacy?.InterfaceId;
        internal bool Running,Dirty;
    }
    private sealed class StartOperation(long generation,bool automatic,CancellationToken cancellation)
    {
        internal readonly long Generation=generation;
        internal bool Automatic=automatic;
        internal bool Adopted,CreatedReceiver,LegacyConfirmed;
        internal LegacySession? Legacy;
        internal InterconnectLanMonitor.Selection? LegacySelection;
        internal readonly CancellationTokenSource Stop=CancellationTokenSource.CreateLinkedTokenSource(cancellation);
        internal readonly TaskCompletionSource Completion=new(TaskCreationOptions.RunContinuationsAsynchronously);
        internal InterconnectNativeSession? Attached;
    }
    private AutomaticStart? automaticStart;
    private StartOperation? startup;
    private long startupGeneration;
    private bool automaticSuppressed;
    internal void AutoStartIfEnabled()
    {
        ui.VerifyAccess();if(disposed||automaticSuppressed||!integration.AutoStart||native is not null||automaticStart is not null)return;
        if(!ComponentsReady()){
            BlockPayload(PayloadMissing);
            return;
        }
        var remembered=InterconnectLanMonitor.ReadRemembered(Path.Combine(root,"data"));LegacySession? legacy=null;
        if(remembered is null&&HasLegacyRecord()){
            try{legacy=ReadLegacySession();}
            catch(LegacyMigrationException error){startupFailure=error.Message;Changed?.Invoke(this,EventArgs.Empty);return;}
        }
        var intent=new AutomaticStart(remembered?.Id,legacy);automaticStart=intent;
        // Subscribe before sampling, including r5's evidenced legacy address.
        if(intent.AdapterId is not null||legacy is not null||integration.UsbOnly){
            intent.Network=(_,_)=>OnUi(()=>QueueAutomatic(intent));adapters.Changed+=intent.Network;
        }
        EvaluateAutomatic(intent);
    }
    private bool OwnsAutomatic(AutomaticStart intent)=>!disposed&&!automaticSuppressed&&(intent.Manual||integration.AutoStart)&&automaticStart==intent;
    private void WaitForLan()
    {
        // A manual enable while offline survives this session only. Subscribe
        // before resampling, so a concurrent network return cannot be missed.
        CloseAutomatic(false);
        var intent=new AutomaticStart(InterconnectLanMonitor.ReadRemembered(Path.Combine(root,"data"))?.Id,manual:true);
        automaticStart=intent;
        intent.Network=(_,_)=>OnUi(()=>QueueAutomatic(intent));
        adapters.Changed+=intent.Network;
        QueueAutomatic(intent);
    }
    private void QueueAutomatic(AutomaticStart intent)
    {
        if(!OwnsAutomatic(intent))return;
        intent.Debounce?.Cancel();intent.Debounce?.Dispose();var timer=intent.Debounce=new();
        _=AfterNetworkChange(intent,timer.Token);
    }
    private async Task AfterNetworkChange(AutomaticStart intent,CancellationToken cancellation)
    {
        try{await Task.Delay(250,cancellation);OnUi(()=>EvaluateAutomatic(intent));}catch(OperationCanceledException){}
    }
    private void EvaluateAutomatic(AutomaticStart intent)
    {
        if(!OwnsAutomatic(intent))return;
        if(intent.Debounce is not null&&!ComponentsReady()){BlockPayload(PayloadMissing);Changed?.Invoke(this,EventArgs.Empty);return;}
        string tuple="initial-without-lease";
        if(intent.Manual||intent.AdapterId is not null||intent.Legacy is not null||integration.UsbOnly){
            try{
                var snapshot=adapters.Read(integration.UsbOnly);
                InterconnectLanMonitor.Selection value;
                if(intent.Legacy is {} prior){
                    intent.CandidateId??=InterconnectLanMonitor.LegacyCandidateId(snapshot,prior.Host);
                    if(intent.CandidateId is null){
                        // Without any identifiable original candidate, a future hot-plug
                        // that happens to reuse the address cannot acquire this intent.
                        CloseAutomatic(false);automaticSuppressed=true;
                        startupFailure="旧版互联无法唯一确定原网卡，请核对原网络后手动开启互联，或通过配套接收端选择网络。";
                        Changed?.Invoke(this,EventArgs.Empty);return;
                    }
                    value=InterconnectLanMonitor.SelectLegacy(snapshot,prior.Host,intent.CandidateId);
                    intent.CandidateId=value.Id;
                }else value=InterconnectLanMonitor.Select(snapshot,intent.AdapterId,integration.UsbOnly);
                tuple=value.Id+"\n"+value.Name+"\n"+value.Host+"\n"+value.Index;
            }
            catch(Exception error)when(error is IOException or NetworkInformationException or InvalidOperationException){
                intent.AttemptedTuple=null;
                string waiting=intent.Legacy is not null?error.Message:
                    error is InterconnectLanMonitor.NetworkUnavailable?error.Message+" 网络就绪后自动开启互联。":"等待局域网就绪后自动开启互联。";
                Diagnostic(integration.UsbOnly?"usb":"network","waiting");
                if(startupFailure!=waiting){startupFailure=waiting;Changed?.Invoke(this,EventArgs.Empty);}return;
            }
        }
        if(intent.Running){intent.Dirty=true;return;}
        if(intent.AttemptedTuple==tuple)return;
        intent.AttemptedTuple=tuple;intent.Running=true;_=StartAutomatic(intent);
    }
    private async Task StartAutomatic(AutomaticStart intent)
    {
        try{await Start(CancellationToken.None,!intent.Manual,intent.Legacy);}
        catch(Exception error){if(OwnsAutomatic(intent)&&error is not OperationCanceledException){RecordStartupFailure(error);Changed?.Invoke(this,EventArgs.Empty);}}
        finally{
            if(OwnsAutomatic(intent)){
                intent.Running=false;
                if(!intent.Manual&&intent.AdapterId is null&&intent.Legacy is null&&!integration.UsbOnly)CloseAutomatic(false);
                else if(intent.Dirty){intent.Dirty=false;EvaluateAutomatic(intent);}
            }
        }
    }
    private void CloseAutomatic(bool cancelStartup)
    {
        var intent=automaticStart;automaticStart=null;
        if(intent is not null){if(intent.Network is not null)adapters.Changed-=intent.Network;intent.Debounce?.Cancel();intent.Debounce?.Dispose();}
        if(cancelStartup&&startup?.Automatic==true)CancelStartup();
    }
    private void CancelStartup(bool detach=true)
    {
        ++startupGeneration;var operation=startup;startup=null;
        if(operation is null)return;
        operation.Stop.Cancel();
        if(detach&&operation.Attached is not null&&native==operation.Attached)Detach();
    }
    private CommunitySettingsWindow? settingsWindow;
    internal void ShowSettings(AppController controller){
        if(settingsWindow is null){settingsWindow=new(controller,null,this);settingsWindow.Closed+=(_,_)=>settingsWindow=null;}
        settingsWindow.Navigate("互联");settingsWindow.Show();
        if(settingsWindow.WindowState==System.Windows.WindowState.Minimized)settingsWindow.WindowState=System.Windows.WindowState.Normal;
        settingsWindow.Activate();
    }
    private string session;
    private InterconnectNativeSession? native;
    private PairedDesktopClipboard? clipboard;
    private InterconnectLanMonitor? lan;
    private readonly Func<string,InterconnectNativeSession> sessionFactory;
    private readonly InterconnectLanMonitor.IAdapters adapters;
    private readonly InterconnectDnsSd discovery;
    private readonly Func<InterconnectLanMonitor.Selection,CancellationToken,Task>? launcher;
    private readonly SemaphoreSlim starting=new(1,1);
    private string? signature,advertised;
    private long noticeSequence,authenticatedGeneration;
    private bool listening=true,legacyUnconfirmed;
    private long revision,remoteRevision;
    private bool owned,disposed;
    private string? startupFailure,lastDiagnostic;
    private InterconnectSettingsSnapshot? latest;
    internal InterconnectTopDrop? TopDrop {get;private set;}
    public event EventHandler? Changed;
    internal event Action? CoordinatorChanged;
    // The receiver working directory is always inside this installation. Never
    // look for a loose CLI beside the desktop or above its installation root.
    private static string ReceiverDirectory(string directory)=>Path.Combine(directory,"companions","interconnect","receiver");
    internal static string? LocateReceiver(string directory)
    {
        string receiver=ReceiverDirectory(directory);
        return File.Exists(Path.Combine(receiver,"receiver-cli.mjs"))?receiver:null;
    }
    internal static string ManagedAssembly(string directory)=>Path.Combine(directory,"companions","interconnect","host","Magic.Interconnect.Host.dll");
    internal static string BundledDotnet(string directory)=>Path.Combine(directory,"dotnet","dotnet.exe");

    private const string Repair="互联组件缺失或校验失败。请用完整安装包覆盖安装后刷新，无需解除配对。";
    private const string Unreadable="无法读取互联设置，请检查数据目录权限或文件占用后刷新状态。";
    private const string PayloadMissing="receiver_payload_missing",PayloadInvalid="receiver_payload_invalid";
    private const string LockFile="interconnect-managed.lock.json";
    // The CLI loads these modules as static imports, even for disabled features.
    // The separate viewer and an unlinked HiShare CLI are not receiver prerequisites.
    private static readonly string[] Modules=[
        "agenda","cast-control","cast-window-runtime","companion-channels","device-server","download-destination",
        "file-stream","file-transfer","managed-host","native-settings","paired-clipboard","panel-history","panel-server",
        "peer-identity","protocol","qr-png","receiver-cli","receiver-network","topdrop","transfer-limits","windows-protection"
    ];
    private static bool OrdinaryDirectory(string path)=>
        new DirectoryInfo(path) is {Exists:true} dir && !dir.Attributes.HasFlag(FileAttributes.ReparsePoint);
    private static bool Present(string parent,string name)=>
        new FileInfo(Path.Combine(parent,name)) is {Exists:true,Length:>0} file && !file.Attributes.HasFlag(FileAttributes.ReparsePoint);
    private static bool InstallationFailure(Exception error)=>error is IOException or UnauthorizedAccessException or JsonException or System.Security.SecurityException;
    private static bool RuntimeAvailable(string directory)
    {
        string runtime=Path.Combine(directory,"dotnet"),fxr=Path.Combine(runtime,"host","fxr");
        if(!OrdinaryDirectory(runtime)||!Present(runtime,"dotnet.exe")||!OrdinaryDirectory(Path.Combine(runtime,"host"))||
            !OrdinaryDirectory(fxr)||!OrdinaryDirectory(Path.Combine(runtime,"shared")))return false;
        string core=Path.Combine(runtime,"shared","Microsoft.NETCore.App"),desktop=Path.Combine(runtime,"shared","Microsoft.WindowsDesktop.App");
        if(!OrdinaryDirectory(core)||!OrdinaryDirectory(desktop))return false;
        foreach(string folder in Directory.EnumerateDirectories(fxr,"10.0.*")){
            string version=Path.GetFileName(folder);
            if(!Version.TryParse(version,out _)||!OrdinaryDirectory(folder)||!Present(folder,"hostfxr.dll"))continue;
            string runtimeCore=Path.Combine(core,version),runtimeDesktop=Path.Combine(desktop,version);
            if(OrdinaryDirectory(runtimeCore)&&OrdinaryDirectory(runtimeDesktop)&&Present(runtimeCore,"hostpolicy.dll")&&
                Present(runtimeCore,"coreclr.dll")&&Present(runtimeCore,"System.Private.CoreLib.dll")&&
                Present(runtimeDesktop,"System.Security.Cryptography.ProtectedData.dll"))return true;
        }
        return false;
    }
    internal static bool ManagedAvailable(string directory)
    {
        try{
            string component=Path.Combine(directory,"companions","interconnect"),receiver=ReceiverDirectory(directory);
            string panel=Path.Combine(receiver,"panel"),host=Path.Combine(component,"host");
            return OrdinaryDirectory(directory)&&Present(directory,LockFile)&&OrdinaryDirectory(Path.Combine(directory,"companions"))&&
                OrdinaryDirectory(component)&&RuntimeAvailable(directory)&&
                OrdinaryDirectory(host)&&Present(host,"Magic.Interconnect.Host.dll")&&Present(host,"Magic.Interconnect.Host.runtimeconfig.json")&&
                Present(host,"Magic.Interconnect.Host.deps.json")&&OrdinaryDirectory(Path.Combine(component,"runtime"))&&Present(component,"runtime/node.exe")&&
                OrdinaryDirectory(receiver)&&OrdinaryDirectory(Path.Combine(receiver,"dist"))&&Present(receiver,"dist/hulian.apk")&&
                OrdinaryDirectory(Path.Combine(receiver,"vendor"))&&Present(receiver,"vendor/qrcode-2.0.4.mjs")&&
                OrdinaryDirectory(panel)&&OrdinaryDirectory(Path.Combine(panel,"icons"))&&Present(panel,"index.html")&&Present(panel,"panel.css")&&
                Present(panel,"panel.js")&&Present(panel,"cast-video.js")&&Present(panel,"cast-feed.js")&&Modules.All(name=>Present(receiver,name+".mjs"));
        }catch(Exception error)when(InstallationFailure(error)){return false;}
    }

    // Verify the two locked inputs used on startup off the UI thread and only
    // for a new child. No executable path ever comes from the JSON document.
    internal static async Task VerifyLockedInputs(string directory,CancellationToken cancellation)
    {
        try{
            using var marker=File.OpenRead(Path.Combine(directory,LockFile));
            if(marker.Length>65536)throw new InvalidDataException();
            using var json=JsonDocument.Parse(marker);
            var root=json.RootElement;
            if(root.GetProperty("format").GetString()!="Magic.Interconnect.Managed/1")throw new InvalidDataException();
            foreach(string relative in new[]{"runtime/node.exe","receiver/dist/hulian.apk"}){
                string? digest=root.GetProperty("files").EnumerateArray().Single(row=>row.GetProperty("path").GetString()==relative).GetProperty("sha256").GetString();
                using var file=File.OpenRead(Path.Combine(directory,"companions","interconnect",relative));
                var actual=await SHA256.HashDataAsync(file,cancellation).ConfigureAwait(false);
                if(!string.Equals(Convert.ToHexString(actual),digest,StringComparison.OrdinalIgnoreCase))throw new InvalidDataException();
            }
        }catch(Exception error)when(InstallationFailure(error)||error is InvalidDataException or InvalidOperationException or KeyNotFoundException){
            throw new IOException(PayloadInvalid,error);
        }
    }
    internal static async Task ReadStartupSignal(StreamReader reader,string expected,CancellationToken cancellation)
    {
        // Windows process pipes can remain pending until their writer closes.
        if(await reader.ReadLineAsync(cancellation).AsTask().WaitAsync(cancellation)!=expected)throw new InvalidDataException("接收端启动交接信号不匹配。");
    }
    internal static void ReceiverEnvironment(ProcessStartInfo start,string directory)
    {
        string runtime=Path.Combine(directory,"dotnet");
        start.Environment["DOTNET_ROOT"]=runtime;start.Environment["DOTNET_ROOT_X64"]=runtime;start.Environment["DOTNET_MULTILEVEL_LOOKUP"]="0";
        foreach(string key in new[]{"DOTNET_STARTUP_HOOKS","DOTNET_ADDITIONAL_DEPS","DOTNET_SHARED_STORE","DOTNET_ROLL_FORWARD","DOTNET_ROLL_FORWARD_TO_PRERELEASE"})start.Environment.Remove(key);
    }
    internal InterconnectServiceHost(string root,Func<string,InterconnectNativeSession>? sessionFactory=null,
        InterconnectLanMonitor.IAdapters? adapters=null,InterconnectDnsSd? discovery=null,
        Func<InterconnectLanMonitor.Selection,CancellationToken,Task>? launcher=null)
    {
        this.sessionFactory=sessionFactory??(directory=>new InterconnectNativeSession(directory));
        this.adapters=adapters??new InterconnectLanMonitor.WindowsAdapters();
        this.discovery=discovery??new InterconnectDnsSd();this.launcher=launcher;
        this.discovery.Changed+=DiscoveryChanged;
        this.root=root;session=Path.Combine(root,"data","interconnect","phone");
        string legacySession=Path.Combine(root,"data","interconnect-r4","phone");if(!Directory.Exists(session)&&Directory.Exists(legacySession))session=legacySession;
        LoadIntegration();
    }
    private void LoadIntegration()
    {
        try{
            using var file=File.OpenRead(Path.Combine(root,"data","interconnect-integration.json"));
            if(file.Length>65536)throw new InvalidDataException();
            integration=JsonSerializer.Deserialize<InterconnectSystemIntegration>(file)??throw new JsonException();
        }
        catch(FileNotFoundException){integration=new(false,false);}
        catch(DirectoryNotFoundException){integration=new(false,false);}
        catch(Exception error)when(InstallationFailure(error)||error is InvalidDataException){
            // This constructor is also called by the main desktop, even when
            // interconnect is off. Do not overwrite a busy or damaged file.
            unreadableSettings=true;Diagnostic("settings","integration_unavailable");return;
        }
        unreadableSettings=false;
    }
    private bool ComponentsReady()=>launcher is not null||ManagedAvailable(AppContext.BaseDirectory);
    private void BlockPayload(string code)
    {
        blockedPayload=true;automaticSuppressed=true;CloseAutomatic(false);
        startupFailure=null;Diagnostic("startup",code);
    }
    // The optional explicit session is attached synchronously by the desktop.
    // A stale directory must not take down the desktop or trigger a new receiver.
    internal void Attach(string directory)
    {
        ui.VerifyAccess();ObjectDisposedException.ThrowIf(disposed,this);if(native is not null)return;
        string previous=session;
        try{AttachCore(directory);}
        catch(Exception error)when(InstallationFailure(error)||error is ArgumentException or NotSupportedException or System.ComponentModel.Win32Exception){
            if(native is not null)Detach();
            session=previous;automaticSuppressed=true;
            startupFailure="互联会话目录不可用，请检查目录权限并重新开启互联。";
            Diagnostic("attach","session_unavailable");
        }
    }
    private void AttachCore(string directory)
    {
        session=Path.GetFullPath(directory);var source=sessionFactory(session);native=source;
        source.SetNetworkReady(false);noticeSequence=authenticatedGeneration=0;signature=null;listening=true;
        lan=new(Path.Combine(root,"data"),(body,cancellation)=>source.Call("/network/update",body,cancellation),adapters,usbOnly:integration.UsbOnly);
        lan.Changed+=NetworkChanged;adapters.Changed+=AdapterChanged;
        clipboard=new(action=>new PairedWindowsClipboard(action),(route,body,ct)=>source.Call(route,body,ct));
        TopDrop=new(session,ui,source);source.Changed+=NativeChanged;source.Start();CoordinatorChanged?.Invoke();
    }
    private void OnUi(Action action){if(disposed||ui.HasShutdownStarted)return;if(ui.CheckAccess())action();else _=ui.InvokeAsync(()=>{if(!disposed)action();});}
    private void NativeChanged(object? sender,InterconnectNativeSession.Notice notice)
    {
        if(sender is not InterconnectNativeSession source)return;
        OnUi(()=>{
            if(native!=source||notice.Generation!=source.Generation||notice.Sequence<=noticeSequence)return;noticeSequence=notice.Sequence;
            if(notice.Online&&notice.Snapshot.TryGetProperty("features",out _)){
                // A socket can reconnect to the same descriptor after an outage.
                // Recheck once per authenticated lease, never on every status read.
                bool renewed=authenticatedGeneration!=0&&authenticatedGeneration!=notice.Generation;
                authenticatedGeneration=notice.Generation;
                ObserveSettings(notice.Snapshot,renewed);
            }
            if(notice.Online&&notice.Snapshot.TryGetProperty("job",out var job))
                lan?.SetTransferActive(job.ValueKind==JsonValueKind.Object&&job.TryGetProperty("state",out var phase)&&
                    phase.ValueKind==JsonValueKind.String&&phase.GetString() is "checking" or "preparing" or "committed");
            if(!notice.Online){source.SetNetworkReady(false);StopAdvertisement();SyncExplorer();}
            else SyncNetwork();
            if(notice.Sequence!=noticeSequence)return; // Network readiness can publish a newer notice synchronously.
            bool clipOnline=!legacyUnconfirmed&&notice.Online&&source.NetworkReady&&notice.Snapshot.TryGetProperty("online",out var link)&&link.ValueKind==JsonValueKind.True;
            clipboard?.Update(clipOnline,notice.Snapshot.TryGetProperty("clipboard",out var clip)?clip:default);
            string next=notice.Online+":"+notice.Instance+":"+notice.Reason+":"+notice.Snapshot.GetProperty("ready")+":"+(notice.Snapshot.TryGetProperty("settingsRevision",out var rev)?rev.ToString():"settings");
            if(signature!=next){signature=next;Changed?.Invoke(this,EventArgs.Empty);}
        });
    }
    private void ObserveSettings(JsonElement state,bool newInstance=false)
    {
        // A native event can precede StartCore's awaited state response. Keep
        // Configure/Persist/network updates gated until legacy identity commits.
        if(legacyUnconfirmed)return;
        bool before=listening;listening=!state.TryGetProperty("listening",out var live)||live.ValueKind!=JsonValueKind.False;
        lan?.Configure(state,newInstance);if(before&&!listening&&lan?.Status.Ready==true)lan.RequestUpdate(true);SyncNetwork();
    }
    private void NetworkChanged(object? sender,EventArgs args)=>OnUi(()=>{
        var network=lan;if(network is null||sender!=network||native is null)return;
        var status=network.Status;
        if(status.Code!="checking")Diagnostic(integration.UsbOnly?"usb":"network",status.Code);
        if(status is {Ready:true,Legacy:false})listening=true; // Authenticated /network/update acknowledgment.
        SyncNetwork();Changed?.Invoke(this,EventArgs.Empty);
    });
    private void AdapterChanged(object? sender,EventArgs args)=>OnUi(()=>{if(native is {Online:false} source)source.ScheduleReconnect();});
    private void DiscoveryChanged(object? sender,EventArgs args)=>OnUi(()=>Changed?.Invoke(this,EventArgs.Empty));
    private void SyncNetwork()
    {
        if(native is not {} source||lan is not {} network)return;
        SyncExplorer();
        var state=network.Status;bool ready=source.Online&&state.Ready&&listening;source.SetNetworkReady(ready);
        if(!ready||state.PeerId is null||state.Address is null){StopAdvertisement();return;}
        string tuple=state.PeerId+":"+state.Address+":"+state.Port+":"+state.Index;
        if(advertised==tuple)return;advertised=tuple;
        discovery.Update(state.PeerId,state.Address,state.Port,state.Index);
    }
    private void StopAdvertisement(){if(advertised is null)return;advertised=null;discovery.Stop();}
    public void RequestRefresh()
    {
        ui.VerifyAccess();if(disposed)return;
        if(native is null){
            if(unreadableSettings){
                bool menu=integration.ContextMenu;LoadIntegration();
                if(integration.ContextMenu!=menu)IntegrationChanged?.Invoke(root);
            }
            SyncExplorer(true);
            blockedPayload=false;
            if(automaticStart is {} intent){intent.AttemptedTuple=null;QueueAutomatic(intent);}
            return;
        }
        SyncExplorer(true);
        if(!native.Online)native.RequestReconnect();
        else lan?.RequestUpdate(true);
    }
    private async Task<JsonElement> Call(string route,object body,CancellationToken cancellation)
    {
        var source=native??throw new IOException("互联服务尚未开启。");
        var value=await source.Call(route,body,cancellation);
        if(disposed||native!=source)throw new IOException("互联服务会话已变化。");return value;
    }
    private InterconnectSettingsSnapshot Off(string message)
    {
        bool available=!unreadableSettings&&!blockedPayload&&ComponentsReady();
        if(!available)message=unreadableSettings?Unreadable:Repair;
        InterconnectSettingsAction[] actions=available?[InterconnectSettingsAction.StartService,InterconnectSettingsAction.ContextMenu,InterconnectSettingsAction.AutoStart,InterconnectSettingsAction.UsbOnly]:[];
        if(available&&integration.WindowsMenu&&explorer!=null)actions=[..actions,InterconnectSettingsAction.WindowsMenu];
        if(available&&(automaticStart is not null||startup is not null))actions=[..actions,InterconnectSettingsAction.StopService];
        return latest=new(++revision,available,message,new(Environment.MachineName,null,null,RuntimeInformation.OSDescription),[],null,integration,[],actions);
    }
    private InterconnectSettingsSnapshot Recovering(string reason)
    {
        if(latest is null)return Off(reason);
        return latest=latest with{Revision=++revision,Status=reason,Integration=integration,Pairing=null,Local=latest.Local with{Address=null},
            Devices=latest.Devices.Select(device=>device with{Connected=false,Status=reason}).ToArray(),
            Actions=latest.Actions.Where(a=>a!=InterconnectSettingsAction.WindowsMenu||integration.WindowsMenu).Append(InterconnectSettingsAction.StartService).Append(InterconnectSettingsAction.StopService).Distinct().ToArray()};
    }
    public async Task<InterconnectSettingsSnapshot> Read(CancellationToken cancellation)
    {
        if(native is null)return Off(startupFailure??"互联未开启");
        if(legacyUnconfirmed)return Off("正在核对旧版互联的原网络和接收端身份");
        if(!native.Online)return Recovering(native.Status.Reason);
        try {var state=await Call("/settings/state",new{},cancellation);if(legacyUnconfirmed)return Off("正在核对旧版互联的原网络和接收端身份");ObserveSettings(state);remoteRevision=state.GetProperty("revision").GetInt64();
            var network=lan?.Status;
            bool localReady=native?.Online==true&&native.NetworkReady&&network?.Ready==true&&
                state.GetProperty("address").GetString()==$"https://{network.Address}:{network.Port}";
            if(network?.Code=="identity_rejected")return Off(network.Reason);
            string? networkReason=network?.Ready==true&&!localReady?"正在确认当前局域网":network?.Reason;
            var features=state.GetProperty("features");var device=state.GetProperty("device");
            bool ClipFlag(string key)=>device.ValueKind==JsonValueKind.Object&&device.TryGetProperty("clipboard",out var clip)&&clip.ValueKind==JsonValueKind.Object&&clip.TryGetProperty(key,out var result)&&result.ValueKind==JsonValueKind.True;
            InterconnectPairedDevice[] devices=device.ValueKind==JsonValueKind.Object?[new(device.GetProperty("id").GetString()!,device.GetProperty("name").GetString()!,device.GetProperty("platform").GetString()!,localReady&&device.GetProperty("connected").GetBoolean(),localReady?device.GetProperty("status").GetString()!:networkReason??"等待局域网恢复",ClipFlag("capable"),ClipFlag("pcOn"),ClipFlag("phoneOn"))]:[];
            InterconnectPairing? pairing=null;long expires=state.GetProperty("expires").GetInt64();
            if(localReady&&expires>DateTimeOffset.UtcNow.ToUnixTimeMilliseconds()&&state.GetProperty("qr").ValueKind==JsonValueKind.String)
                pairing=new(state.GetProperty("code").GetString()!,Convert.FromBase64String(state.GetProperty("qr").GetString()!),DateTimeOffset.FromUnixTimeMilliseconds(expires));
            string Key(string id)=>id switch{"file-transfer"=>"files","calendar-sync"=>"calendar","notifications-sync"=>"notifications","phone-call"=>"phone","km-share"=>"input",_=>"cast"};
            var rows=InterconnectSettingsContract.Features.Select(feature=>new InterconnectFeatureState(feature.Id,
                features.GetProperty(Key(feature.Id)).GetBoolean(),true,
                state.TryGetProperty("featureReasons",out var reasons)&&reasons.TryGetProperty(Key(feature.Id),out var reason)&&reason.ValueKind==JsonValueKind.String?reason.GetString():null)).ToArray();
            string summary=devices.FirstOrDefault()?.Status??(localReady?"服务已开启 · 请扫码连接":networkReason??"等待局域网恢复");
            if(localReady&&integration.UsbOnly)summary="USB 有线 · "+summary;
            else if(localReady&&network?.Code=="switched")summary="已切换网络 · "+summary;
            if(localReady&&discovery.Status.Phase==InterconnectDnsSd.Stage.Failed)summary+=" · 局域网发现不可用，可扫码连接";
            InterconnectSettingsAction[] actions=[InterconnectSettingsAction.Rename,InterconnectSettingsAction.Unpair,
                InterconnectSettingsAction.Connect,InterconnectSettingsAction.Disconnect,InterconnectSettingsAction.Feature,
                InterconnectSettingsAction.Clipboard,InterconnectSettingsAction.ContextMenu,InterconnectSettingsAction.AutoStart,InterconnectSettingsAction.UsbOnly,
                InterconnectSettingsAction.StopService,InterconnectSettingsAction.OpenPanel];
            if(CanRegister||integration.WindowsMenu&&explorer!=null)actions=[..actions,InterconnectSettingsAction.WindowsMenu];
            if(localReady)actions=[..actions,InterconnectSettingsAction.RefreshPairing];
            return latest=InterconnectSettingsContract.Validate(new(++revision,true,summary,
                new(state.GetProperty("name").GetString()!,state.GetProperty("id").GetString(),localReady?state.GetProperty("address").GetString():null,RuntimeInformation.OSDescription),devices,pairing,integration,rows,actions));
        }catch(OperationCanceledException){throw;}
        catch(Exception error)when(error is not OutOfMemoryException){
            Diagnostic("settings",ErrorCode(error));
            return Off(error is HttpRequestException?StartupFailureMessage(error):"接收端状态暂不可用，请刷新后重试。");
        }
    }
    public async Task<InterconnectSettingsResult> Execute(InterconnectSettingsRequest request,CancellationToken cancellation)
    {
        if(legacyUnconfirmed&&request.Action is not (InterconnectSettingsAction.StartService or InterconnectSettingsAction.StopService or InterconnectSettingsAction.AutoStart or InterconnectSettingsAction.ContextMenu))
            return new(InterconnectSettingsOutcome.Rejected,"等待原接收端身份核对完成。",await Read(cancellation));
        if(latest is null||!InterconnectSettingsContract.Allows(latest,request))return new(InterconnectSettingsOutcome.Rejected,"信息已变化，请刷新重试。",await Read(cancellation));
        long requestGeneration=0;
        try {
            if(request.Action is InterconnectSettingsAction.ContextMenu or InterconnectSettingsAction.AutoStart or InterconnectSettingsAction.WindowsMenu or InterconnectSettingsAction.UsbOnly){
                bool menuWasVisible=integration.ContextMenu;
                bool on=request.Enabled==true;
                if(request.Action==InterconnectSettingsAction.UsbOnly){
                    if(startup is not null||lan is {CanSwitchTransport:false})
                        return new(InterconnectSettingsOutcome.Rejected,"请先完成当前连接或传输。旧接收端请先关闭互联。",await Read(cancellation));
                    if(on&&HasLegacyRecord()&&InterconnectLanMonitor.ReadRemembered(Path.Combine(root,"data")) is null)
                        return new(InterconnectSettingsOutcome.Rejected,"请先在原网络开启互联，完成旧版配对迁移。",await Read(cancellation));
                }
                var nextIntegration=request.Action switch{
                    InterconnectSettingsAction.UsbOnly=>integration with{UsbOnly=on},
                    InterconnectSettingsAction.WindowsMenu=>integration with{WindowsMenu=on},
                    InterconnectSettingsAction.ContextMenu=>integration with{ContextMenu=on,WindowsMenu=on&&integration.WindowsMenu},
                    _=>integration with{AutoStart=on}
                };
                bool enabling=request.Action==InterconnectSettingsAction.WindowsMenu&&on;
                if(enabling){
                    if(!CanRegister)return new(InterconnectSettingsOutcome.Rejected,"请先开启互联并注册社区版右键入口。",await Read(cancellation));
                    if(explorer!.Apply(true,true) is {} error)return new(InterconnectSettingsOutcome.Failed,error,await Read(cancellation));
                }
                try{StateStore.AtomicWrite(Path.Combine(root,"data","interconnect-integration.json"),JsonSerializer.Serialize(nextIntegration),null);}
                catch{if(enabling)SyncExplorer(true);throw;}
                integration=nextIntegration;
                if(request.Action==InterconnectSettingsAction.UsbOnly){
                    lan?.SetUsbOnly(on);
                    if(automaticStart is {} intent){intent.AttemptedTuple=null;QueueAutomatic(intent);}
                }else SyncExplorer(true);
                if(request.Action==InterconnectSettingsAction.AutoStart){if(!integration.AutoStart){if(automaticStart?.Manual!=true)CloseAutomatic(true);}else automaticSuppressed=false;}
                if(integration.ContextMenu!=menuWasVisible)IntegrationChanged?.Invoke(root);
                Changed?.Invoke(this,EventArgs.Empty);
                return new(InterconnectSettingsOutcome.Applied,integration.WindowsMessage??"社区版互联设置已保存。",await Read(cancellation));
            }
            if(request.Action==InterconnectSettingsAction.StartService){
                automaticSuppressed=false;var task=Start(cancellation);requestGeneration=startupGeneration;await task;
                var view=await Read(cancellation);
                return view.Actions.Contains(InterconnectSettingsAction.OpenPanel)
                    ?new(InterconnectSettingsOutcome.Applied,"互联已开启。",view)
                    :new(InterconnectSettingsOutcome.Failed,view.Status,view);
            }
            if(request.Action==InterconnectSettingsAction.StopService){
                var pending=startup;bool unadoptedOwned=pending is{CreatedReceiver:true,Adopted:false};
                automaticSuppressed=true;CloseAutomatic(false);CancelStartup(false);
                if(legacyUnconfirmed&&!unadoptedOwned){
                    if(native==pending?.Attached)Detach();
                    startupFailure=null;return new(InterconnectSettingsOutcome.Applied,"原启动已取消。",Off("互联未开启"));
                }
                if(unadoptedOwned){
                    try{await pending!.Completion.Task;}catch(OperationCanceledException){}
                    if(native==pending!.Attached)Detach();startupFailure=null;
                    return new(InterconnectSettingsOutcome.Applied,"原启动已取消。",await Read(cancellation));
                }
                if(native is null){startupFailure=null;return new(InterconnectSettingsOutcome.Applied,"互联已关闭。",Off("互联未开启"));}
            }
            if(request.Action==InterconnectSettingsAction.OpenPanel){var state=await Call("/settings/state",new{},cancellation);var panel=InterconnectSettingsContract.PanelEntry(state.GetProperty("panel").GetString()!,request.Value);Process.Start(new ProcessStartInfo(panel.AbsoluteUri){UseShellExecute=true})?.Dispose();return new(InterconnectSettingsOutcome.Applied,"已打开网页面板。",await Read(cancellation));}
            string action=request.Action switch{InterconnectSettingsAction.Rename=>"rename",InterconnectSettingsAction.RefreshPairing=>"refresh-pairing",InterconnectSettingsAction.Unpair=>"unpair",InterconnectSettingsAction.Connect=>"connect",InterconnectSettingsAction.Disconnect=>"disconnect",InterconnectSettingsAction.Clipboard=>"clipboard",InterconnectSettingsAction.Feature=>"feature",InterconnectSettingsAction.StopService=>"stop",_=>throw new InvalidOperationException("此操作尚未接入。")};
            if(native?.Online!=true)native?.RequestReconnect();
            await Call("/settings/action",new{action,revision=remoteRevision,deviceId=request.DeviceId,value=request.Value,enabled=request.Enabled},cancellation);
            if(request.Action==InterconnectSettingsAction.StopService){Detach();startupFailure=null;return new(InterconnectSettingsOutcome.Applied,"互联已关闭。",Off("互联未开启"));}
            return new(InterconnectSettingsOutcome.Applied,"设置已应用。",await Read(cancellation));
        }catch(OperationCanceledException){throw;}
        catch(InterconnectLanMonitor.NetworkUnavailable error)when(request.Action==InterconnectSettingsAction.StartService&&requestGeneration==startupGeneration&&!disposed){
            startupFailure=error.Message+" 网络就绪后自动开启互联。";
            Diagnostic("network","waiting");WaitForLan();
            return new(InterconnectSettingsOutcome.Applied,"正在等待网络，点击“关闭互联”可取消。",Off(startupFailure));
        }
        catch(Exception error){
            if(request.Action==InterconnectSettingsAction.StartService&&requestGeneration==startupGeneration&&!disposed){
                RecordStartupFailure(error);var failed=Off(startupFailure??Repair);
                return new(InterconnectSettingsOutcome.Failed,failed.Status,failed);
            }
            return new(InterconnectSettingsOutcome.Failed,"未能应用，请刷新状态后重试。",await Read(cancellation));
        }
    }
    internal static string StartupFailureMessage(Exception error)
    {
        string detail=error.Message;
        if(error is InterconnectLanMonitor.NetworkUnavailable)return detail;
        if(error is HttpRequestException http)return http.StatusCode switch{
            HttpStatusCode.Forbidden or HttpStatusCode.Unauthorized=>"本机接收端未通过认证，请核对互联版本和登录账户后重试。",
            HttpStatusCode.InternalServerError=>"本机接收端状态读取失败，请刷新状态，仍失败时请重启社区版。",
            _=>"暂时无法连接本机接收端，请刷新状态后重试。"
        };
        if(detail=="receiver_already_running")return "本机已有互联接收端运行，请刷新状态或检查旧版接收程序。";
        if(detail=="network_lease_changed")return "启动期间网络已切换，请刷新状态后重新开启互联。";
        if(detail is PayloadMissing or PayloadInvalid)return Repair;
        if(error is CryptographicException or JsonException or InvalidDataException)return "本机互联配置或启动信息未通过校验，请核对安装与登录账户。";
        if(detail.Contains("EADDRINUSE",StringComparison.Ordinal)||detail.Contains("INTERCONNECT_PORT_BUSY",StringComparison.Ordinal))return "互联端口被占用，请关闭旧的互联测试工具后重试。";
        if(detail.StartsWith("旧版互联",StringComparison.Ordinal)||detail.StartsWith("等待旧版互联",StringComparison.Ordinal))return detail;
        if(error is UnauthorizedAccessException)return "互联组件无法访问，请检查安装文件和数据目录权限。";
        if(detail=="请只保留一条与手机相连的局域网，或通过独立接收端指定地址。")return detail;
        if(error is OperationCanceledException)return "互联启动超时，请重试；详情已记录到互联启动日志。";
        return "互联接收端未能启动，详情已记录到互联启动日志。";
    }
    private static string ErrorCode(Exception error)=>error switch{
        HttpRequestException{StatusCode:{} status}=>"http_"+(int)status,
        HttpRequestException=>"local_connection_failed",
        OperationCanceledException=>"timeout",
        UnauthorizedAccessException=>"access_denied",
        LegacyMigrationException=>"legacy_unverified",
        CryptographicException or JsonException or InvalidDataException=>"invalid_local_state",
        _=>error.Message switch{
            "INTERCONNECT_PORT_BUSY" or "receiver_already_running" or "receiver_payload_missing" or
            "network_lease_changed" or "receiver_start_failed" or "receiver_start_interrupted" or "interconnect_host_failed"=>error.Message,
            _=>"startup_failed"
        }
    };
    private void Diagnostic(string phase,string code)
    {
        // Fixed categories only. Exception messages can contain paths, IPs or credentials.
        if(lastDiagnostic==phase+"/"+code)return;
        try{
            string directory=Path.Combine(root,"logs");Directory.CreateDirectory(directory);
            File.AppendAllText(Path.Combine(directory,"interconnect-startup.jsonl"),
                JsonSerializer.Serialize(new{at=DateTimeOffset.Now,phase,code})+Environment.NewLine);
            lastDiagnostic=phase+"/"+code;
        }catch{ /* A diagnostic write must not prevent retry. */ }
    }
    private void RecordStartupFailure(Exception error)
    {
        if(error.Message is PayloadMissing or PayloadInvalid){BlockPayload(error.Message);return;}
        startupFailure=StartupFailureMessage(error);
        Diagnostic("startup",ErrorCode(error));
    }
    internal static string[] NetworkArguments(InterconnectLanMonitor.Selection selected,bool supportsLease,string? legacyPeer=null)
    {
        if(legacyPeer is not null)return ["-HostAddress",selected.Host,"-ExpectedPeerId",legacyPeer];
        return supportsLease?["-HostAddress",selected.Host,"-InterfaceId",selected.Id,"-InterfaceName",selected.Name]:["-HostAddress",selected.Host];
    }
    private Task Start(CancellationToken cancellation,bool automatic=false,LegacySession? legacy=null)
    {
        ui.VerifyAccess();ObjectDisposedException.ThrowIf(disposed,this);cancellation.ThrowIfCancellationRequested();
        if(startup is {} existing){if(!automatic)existing.Automatic=false;return existing.Completion.Task.WaitAsync(cancellation);}
        var operation=new StartOperation(++startupGeneration,automatic,cancellation){Legacy=legacy};operation.Stop.CancelAfter(TimeSpan.FromSeconds(35));startup=operation;
        _=RunStartup(operation);return operation.Completion.Task.WaitAsync(cancellation);
    }
    private void CheckStartup(StartOperation operation){operation.Stop.Token.ThrowIfCancellationRequested();if(disposed||startup!=operation||startupGeneration!=operation.Generation)throw new OperationCanceledException("启动意图已失效");}
    private void AttachStartup(StartOperation operation)
    {
        ui.VerifyAccess();CheckStartup(operation);
        legacyUnconfirmed=operation.Legacy is not null&&!operation.LegacyConfirmed;
        // Managed startup must observe attachment failures and roll back.
        try{if(native is null)AttachCore(session);}finally{operation.Attached=native;}
    }
    private async Task RunStartup(StartOperation operation)
    {
        bool held=false;
        try{
            await starting.WaitAsync(operation.Stop.Token);held=true;CheckStartup(operation);
            await StartCore(operation);CheckStartup(operation);CloseAutomatic(false);operation.Completion.TrySetResult();
        }catch(Exception error){
            if(startup==operation&&!operation.Adopted&&operation.Attached is not null&&native==operation.Attached)Detach();
            if(error is OperationCanceledException)operation.Completion.TrySetCanceled();else operation.Completion.TrySetException(error);
        }finally{if(startup==operation)startup=null;if(held)starting.Release();operation.Stop.Dispose();}
    }
    private static bool CompatiblePort(int value)=>value is 18443 or 18444 or 18445 or 18449 or 18451 or 18453;
    private bool HasLegacyRecord()=>
        File.Exists(Path.Combine(root,"data","interconnect-interface.json"))||
        new[]{"config.json","server-cert.pem","server-key.dpapi","pairing-state-v2.json"}.Any(name=>File.Exists(Path.Combine(session,name)));

    private LegacySession ReadLegacySession()
    {
        const string missing="旧版互联缺少可核验的网络或身份记录，请使用配套接收端核对原会话并选择网络。";
        string data=Path.Combine(root,"data");
        if(File.Exists(Path.Combine(data,"interconnect-interface.json"))&&InterconnectLanMonitor.ReadRemembered(data) is null)
            throw new LegacyMigrationException("旧版互联网卡记录无法核验，请使用配套接收端核对原会话并选择网络。");
        try{
            var config=new FileInfo(Path.Combine(session,"config.json"));
            var cert=new FileInfo(Path.Combine(session,"server-cert.pem"));
            var key=new FileInfo(Path.Combine(session,"server-key.dpapi"));
            if(!config.Exists||config.Length is <2 or >32768||!cert.Exists||cert.Length is <1 or >32768||!key.Exists||key.Length is <1 or >32768)
                throw new LegacyMigrationException(missing);
            using var document=JsonDocument.Parse(File.ReadAllText(config.FullName));
            var value=document.RootElement;
            if(value.ValueKind!=JsonValueKind.Object||!value.TryGetProperty("host",out var h)||h.ValueKind!=JsonValueKind.String||
                !InterconnectLanMonitor.Private(h.GetString()!)||!value.TryGetProperty("port",out var p)||p.ValueKind!=JsonValueKind.Number||
                !p.TryGetInt32(out var port)||!CompatiblePort(port))throw new LegacyMigrationException(missing);
            string? recordedId=null;
            if(value.TryGetProperty("interfaceId",out var id)&&id.ValueKind!=JsonValueKind.Null){
                if(id.ValueKind!=JsonValueKind.String)throw new LegacyMigrationException(missing);
                if(id.GetString() is {Length:>0} existing){
                    if(!InterconnectLanMonitor.SafeId(existing))throw new LegacyMigrationException(missing);
                    recordedId=existing;
                }
            }
            using var certificate=X509Certificate2.CreateFromPem(File.ReadAllText(cert.FullName));
            string peer=Convert.ToHexString(SHA256.HashData(certificate.PublicKey.ExportSubjectPublicKeyInfo())).ToLowerInvariant();
            return new(h.GetString()!,peer,recordedId);
        }catch(LegacyMigrationException){throw;}
        catch(Exception error)when(error is IOException or UnauthorizedAccessException or JsonException or CryptographicException or ArgumentException){
            throw new LegacyMigrationException(missing);
        }
    }
    private void PrepareLegacyStartup(StartOperation operation)
    {
        if(operation.Legacy is null&&(InterconnectLanMonitor.ReadRemembered(Path.Combine(root,"data")) is not null||!HasLegacyRecord()))return;
        var prior=ReadLegacySession();
        if(operation.Legacy is {} initial&&initial!=prior)
            throw new LegacyMigrationException("旧版互联会话记录已变化，请重新核对原网络及接收端。");
        operation.Legacy=prior;
        var candidate=automaticStart is {} intent&&intent.Legacy==prior?intent.CandidateId:prior.InterfaceId;
        operation.LegacySelection=InterconnectLanMonitor.SelectLegacy(adapters.Read(),prior.Host,candidate);
    }
    private void ConfirmLegacyStartup(StartOperation operation,JsonElement state)
    {
        CheckStartup(operation);
        if(operation.Legacy is not {} prior||operation.LegacyConfirmed)return;
        const string mismatch="旧版互联未能确认原接收端身份，请使用配套接收端核对原会话并选择网络。";
        if(ReadLegacySession()!=prior||state.ValueKind!=JsonValueKind.Object||
            !state.TryGetProperty("peerId",out var peer)||peer.ValueKind!=JsonValueKind.String||peer.GetString()!=prior.PeerId||
            !state.TryGetProperty("address",out var a)||a.ValueKind!=JsonValueKind.String||
            !Uri.TryCreate(a.GetString(),UriKind.Absolute,out var address)||!CompatiblePort(address.Port)||
            a.GetString()!=$"https://{prior.Host}:{address.Port}")throw new LegacyMigrationException(mismatch);
        InterconnectLanMonitor.Selection current;
        try{current=InterconnectLanMonitor.SelectLegacy(adapters.Read(),prior.Host,operation.LegacySelection!.Id);}
        catch(IOException error){throw new LegacyMigrationException(error.Message);}
        if(state.TryGetProperty("host",out var host)&&(host.ValueKind!=JsonValueKind.String||host.GetString()!=prior.Host)||
            state.TryGetProperty("port",out var port)&&(port.ValueKind!=JsonValueKind.Number||!port.TryGetInt32(out int n)||n!=address.Port)||
            state.TryGetProperty("interfaceId",out var id)&&id.ValueKind!=JsonValueKind.Null&&
            (id.ValueKind!=JsonValueKind.String||id.GetString() is {Length:>0} given&&given!=current.Id))
            throw new LegacyMigrationException(mismatch);
        CheckStartup(operation);
        try{InterconnectLanMonitor.RememberValidatedLegacy(Path.Combine(root,"data"),current);}
        catch(IOException){throw new LegacyMigrationException("旧版互联网卡记录无法确认，请通过独立接收端核对网络。");}
        operation.LegacyConfirmed=true;legacyUnconfirmed=false;ObserveSettings(state);
    }
    private async Task StartCore(StartOperation operation)
    {
        var cancellation=operation.Stop.Token;CheckStartup(operation);
        startupFailure=null;
        if(!ComponentsReady())throw new IOException(PayloadMissing);
        PrepareLegacyStartup(operation);
        if(integration.UsbOnly&&operation.Legacy is not null)
            throw new LegacyMigrationException("请先关闭有线模式，在原网络完成旧版配对迁移。");
        if(native is not null||File.Exists(Path.Combine(session,"topdrop-native.json"))){
            try{
                if(native is null)await ui.InvokeAsync(()=>AttachStartup(operation));
                else if(operation.Legacy is not null){operation.Attached=native;legacyUnconfirmed=true;}
                var state=await Call("/settings/state",new{},cancellation);ConfirmLegacyStartup(operation,state);return;
            }catch(OperationCanceledException)when(cancellation.IsCancellationRequested){throw;}
            catch(LegacyMigrationException){throw;}
            catch(Exception attachError){
                CheckStartup(operation);
                // r5 leaves a control descriptor after shutdown. Only a refused
                // connection to that same descriptor establishes an absent listener.
                if(operation.Legacy is null&&attachError is not OperationCanceledException&&
                    attachError.GetBaseException() is not SocketException{SocketErrorCode:SocketError.ConnectionRefused})throw;
                if(native is not {} existing)throw;
                try{
                    var absent=await existing.RegisteredEndpointAbsent(cancellation);
                    CheckStartup(operation);
                    if(!absent){
                        if(!existing.Online)existing.RequestReconnect();
                        var state=await Call("/settings/state",new{},cancellation);
                        ConfirmLegacyStartup(operation,state);return;
                    }
                }catch(OperationCanceledException)when(cancellation.IsCancellationRequested){throw;}
                catch(LegacyMigrationException){throw;}
                catch(Exception)when(operation.Legacy is not null){
                    throw new LegacyMigrationException("旧版互联未通过本机接收端认证，请核对原会话和配套接收端。");
                }
                Detach();
            }
        }
        CheckStartup(operation);
        if(launcher is null){
            await Task.Run(()=>VerifyLockedInputs(AppContext.BaseDirectory,cancellation),cancellation);
            CheckStartup(operation);
        }
        var selected=operation.Legacy is {} prior
            ?InterconnectLanMonitor.SelectLegacy(adapters.Read(),prior.Host,operation.LegacySelection!.Id)
            :InterconnectLanMonitor.SelectAndRemember(Path.Combine(root,"data"),adapters,integration.UsbOnly);
        if(launcher is not null){await launcher(selected,cancellation).WaitAsync(cancellation);CheckStartup(operation);owned=true;await ui.InvokeAsync(()=>AttachStartup(operation));var state=await Call("/settings/state",new{},cancellation);ConfirmLegacyStartup(operation,state);return;}
        string installation=AppContext.BaseDirectory;
        if(!ManagedAvailable(installation))throw new IOException(PayloadMissing);
        var start=new ProcessStartInfo(BundledDotnet(installation)){
            UseShellExecute=false,CreateNoWindow=true,WorkingDirectory=ReceiverDirectory(installation),
            RedirectStandardInput=true,RedirectStandardOutput=true,RedirectStandardError=true,
            StandardInputEncoding=new UTF8Encoding(false),StandardOutputEncoding=Encoding.UTF8,StandardErrorEncoding=Encoding.UTF8
        };
        ReceiverEnvironment(start,installation);
        foreach(string argument in new[]{ManagedAssembly(installation),"start"}.Concat(NetworkArguments(selected,true,operation.Legacy?.PeerId))
            .Concat(integration.UsbOnly?new[]{"-UsbOnly","1"}:[])
            .Concat(["-CheckInterfaceId",selected.Id,"-SessionRoot",Path.GetDirectoryName(session)!,"-SessionName",Path.GetFileName(session)]))
            start.ArgumentList.Add(argument);
        CheckStartup(operation);
        using var process=Process.Start(start)??throw new IOException("接收端未启动。");
        operation.CreatedReceiver=true;
        using var capture=new CancellationTokenSource();
        var error=process.StandardError.ReadToEndAsync(capture.Token);
        try{
            await ReadStartupSignal(process.StandardOutput,"ready",cancellation);
            CheckStartup(operation);await ui.InvokeAsync(()=>AttachStartup(operation));
            var state=await Call("/settings/state",new{},cancellation);
            ConfirmLegacyStartup(operation,state);CheckStartup(operation);
            // EOF before authenticated adoption cancels only the process we created.
            process.StandardInput.WriteLine("adopt");process.StandardInput.Flush();
            operation.Automatic=false;CloseAutomatic(false);operation.Adopted=true;owned=true;
            await ReadStartupSignal(process.StandardOutput,"adopted",cancellation);
            await process.WaitForExitAsync(cancellation);
            if(process.ExitCode!=0)throw new IOException("接收端启动交接失败。");
        }catch(Exception failure){
            try{process.StandardInput.Close();}catch(IOException){}
            try{await process.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(3));}
            catch(TimeoutException){
                if(!process.HasExited&&!operation.Adopted){process.Kill(entireProcessTree:true);await process.WaitForExitAsync();}
            }
            if(operation.Adopted&&startup==operation&&!disposed&&!cancellation.IsCancellationRequested){
                try{await operation.Attached!.Call("/settings/state",new{},CancellationToken.None,TimeSpan.FromSeconds(2));return;}
                catch(Exception){operation.Adopted=false;}
            }
            if(failure is not (OperationCanceledException or LegacyMigrationException)&&process.HasExited){
                string code=(await error).Trim();
                if(code is "INTERCONNECT_PORT_BUSY" or "receiver_already_running" or "receiver_payload_missing" or
                    "network_lease_changed" or "receiver_start_failed" or "receiver_start_interrupted" or "interconnect_host_failed")
                    throw new IOException(code,failure);
            }
            throw;
        }finally{capture.Cancel();}
    }
    private void Detach()
    {
        if(!ui.CheckAccess()){ui.Invoke(Detach);return;}
        adapters.Changed-=AdapterChanged;lan?.Dispose();lan=null;legacyUnconfirmed=false;
        var source=native;native=null;SyncExplorer();if(source is not null)source.Changed-=NativeChanged;
        clipboard?.Dispose();clipboard=null;TopDrop?.Dispose();TopDrop=null;source?.Dispose();StopAdvertisement();CoordinatorChanged?.Invoke();
    }
    public void Dispose()
    {
        if(disposed)return;
        disposed=true;automaticSuppressed=true;CloseAutomatic(false);CancelStartup(false);
        if(owned&&!legacyUnconfirmed&&native is {} source){try{source.Call("/settings/action",new{action="stop",revision=remoteRevision},CancellationToken.None,TimeSpan.FromMilliseconds(500)).Wait(500);}catch{}}
        Nearby?.Dispose(); Nearby=null;
        Detach();discovery.Changed-=DiscoveryChanged;discovery.Dispose();
    }
}
