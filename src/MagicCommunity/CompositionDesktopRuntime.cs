using System.Buffers.Binary;
using System.Diagnostics;
using System.IO;
using System.IO.Pipes;
using System.Net.Http;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Windows;
using System.Windows.Threading;

namespace MagicCommunity;
// Rendering adapter only. Installed file operations pass through the existing
// authenticated DesktopBridge, its menu epoch, durable transactions and guard.
public sealed partial class CompositionDesktopRuntime : IDisposable
{
    private static readonly JsonSerializerOptions Wire=new(){PropertyNamingPolicy=JsonNamingPolicy.CamelCase};
    private readonly DesktopLayoutUndo layoutUndo=new();
    private readonly DesktopGridEditSession gridEditor;
    private readonly SemaphoreSlim sorting=new(1,1);
    private readonly AppController controller;
    private readonly DesktopBridge? bridge;
    private readonly HttpClient? client;
    private readonly bool preview;
    private readonly string diagnostics,session=Guid.NewGuid().ToString("N");
    private readonly Dispatcher ui=Dispatcher.CurrentDispatcher;
    private readonly CancellationTokenSource stop=new();
    private readonly SemaphoreSlim sender=new(1,1);
    private readonly NamedPipeServerStream pipe;
    private readonly Dictionary<string,(long Window,double Scale)> windows=new(StringComparer.Ordinal);
    private readonly DesktopIcons? previewIcons;
    private readonly DesktopCardCatalog catalog;
    private readonly Dictionary<string,TaskCompletionSource<JsonElement>> probes=new(StringComparer.Ordinal);
    private readonly HashSet<string> visible=new(StringComparer.Ordinal);
    private bool pickerShowsStatus;
    private readonly NativeCardReplyOrdering cardReplies=new();
    private readonly CompositionCardData data;
    private readonly NativeBilibili bilibili;
    private bool bilibiliConfigured;
    private readonly EncoDeckCardSource encodeck;
    private readonly NativeTodoCards todos=new();
    private readonly NativeHonorServices honorServices;
    private readonly NativeHandoffCards handoff;
    private readonly EncoDeckIntegration encodeckApp;
    private readonly NativeWeather weather;
    private readonly NativeWeibo weibo;
    private readonly NativeClipboardImage clipboardImage;
    private readonly CompositionPopupSession? popups, aiWebPopups;
    private CompositionPopupSession? PopupFor(JsonElement request) =>
        aiWebPopups?.Owns(Text(request, "token")) == true ? aiWebPopups : popups;
    private readonly CompositionShellSession? shell;
    private readonly InterconnectServiceHost interconnectHost;
    private NativeSystemUiSession? independentSystem;
    private ElevatedWindowActions? entranceAccess;
    private InstalledDesktopTransition? entrance;
    internal Exception? StartupFailure { get; private set; }
    private CompositionDragLease? dragLease;
    private Process? child;
    private CompositionRendererIdentity? identity;
    private bool disposed,connected,queued,previewBenchmarkComplete,rendererSessionEnded;
    private readonly string pipeName="MagicCompositionTrial-"+Guid.NewGuid().ToString("N");
    private const int MaxPacket=1024*1024;
    public bool HasLostTakeover=>bridge?.HasLostTakeover??false;
    private CompositionDesktopRuntime(AppController controller,DesktopBridge? bridge,string diagnostics,bool preview)
    {
        this.controller=controller;gridEditor=new(controller,layoutUndo);this.bridge=bridge;this.preview=preview;this.diagnostics=diagnostics;honorServices=new(QueueSnapshot);handoff=new(controller,QueueSnapshot,bridge is null?null:bridge.NativeIcon);
        Directory.CreateDirectory(diagnostics);
        pipe=new(pipeName,PipeDirection.InOut,1,PipeTransmissionMode.Byte,PipeOptions.Asynchronous|PipeOptions.CurrentUserOnly);
        catalog=new(bridge?.NativeCardDefinitions??DesktopCardCatalog.Load(Path.Combine(AppContext.BaseDirectory,"desktop-widget/card-catalog.json")).Types);
        client=bridge?.NativeClient();
        if(bridge is not null){bridge.NativeIconsReady+=IconsReady;bridge.NativeIconInvalidated+=IconInvalidated;bridge.NativeImageInvalidated+=ImageInvalidated;bridge.NativeWorkspaceChanged+=QueueSnapshot;}
        else previewIcons=new(IconsReady);
        weather=new(packet=>{if(connected&&!disposed)_=Send(new{type="weather-data",data=packet});},notice:text=>{if(connected&&!disposed)_=Send(new{type="card-notice",title="天气",text});},log:controller.Log);
        weibo=new(packet=>{if(connected&&!disposed)_=Send(new{type="weibo-data",data=packet});});
        clipboardImage=new(packet=>{if(connected&&!disposed)_=Send(new{type="clipboard-image",data=packet});},bridge?.BroadcastSource);
        data=new(packet=>{if(connected&&!disposed)_=Send(new{type="card-data",data=packet});},()=>independentSystem?.LatestSystemSample??default);
        bilibili=new(controller.Root,packet=>{if(connected&&!disposed)_=Send(new{type="bilibili-data",data=packet});});
        encodeckApp=new(controller.Root, rememberDiscovered: !preview && !controller.Store.ReadOnly);
        encodeck=new(encodeckApp,packet=>connected&&!disposed?Send(new{type="encodeck-data",data=packet}):Task.CompletedTask);
        if(bridge is not null){popups=new(controller.Root,CompositionPopupSession.Selected(controller.Root),ui,Send,()=>connected&&!disposed&&bridge.NativePopupReady);popups.Icon=bridge.NativePanelIcon;popups.ApplicationIcon=bridge.NativeApplicationIconLookup;popups.ApplicationIdentity=bridge.NativeApplicationIdentity;bridge.NativePopups=popups;aiWebPopups=new(controller.Root,[NativeAiWebLauncher.PopupId],ui,Send,()=>connected&&!disposed&&bridge.NativePopupReady);shell=new(controller.Root,ui,Send,controller.Log){Icon=bridge.NativePanelIcon,ApplicationIcon=bridge.NativeApplicationIcon,ApplicationIdentity=bridge.NativeApplicationIdentity,InvalidateApplicationIcon=bridge.NativeInvalidateApplicationIcon,OpenSettings=bridge.NativeOpenSettings,StaticWorkspace=bridge.NativeShellWorkspace,PowerMode=mode=>{if(controller.PowerMode!=mode){controller.PowerMode=mode;controller.SetStatus("电源状态已更新。");}}};bridge.NativeShell=shell;bridge.NativeProbe=Probe;}
        controller.Changed+=QueueSnapshot;
        controller.MonitorLayoutNotice+=MonitorLayoutNotice;
        interconnectHost=preview?InterconnectServiceHost.ForRoot(controller.Root):InterconnectExplorer.ForController(controller);
        InterconnectServiceHost.IntegrationChanged+=InterconnectIntegrationChanged;
        if(!preview&&InterconnectTopDrop.SessionDirectory is {} topdropSession)interconnectHost.Attach(topdropSession);
        if(!preview)interconnectHost.AutoStartIfEnabled();
        CommunityPreferences.TranslucencyChanged+=AppearancePreferencesChanged;
        ClipboardCapturePillWindow.DynamicPillYieldChanged+=OnDynamicPillYieldChanged;
        controller.DynamicPillFocus = (action, minutes) =>
        {
            if (disposed || !connected) return;
            _ = Send(new { type = "dynamic-pill-focus", action, minutes });
        };
    }
    private void OnDynamicPillYieldChanged(bool active)
    {
        if (disposed || !connected) return;
        _ = Send(new { type = "dynamic-pill-yield", active });
    }
    private void InterconnectIntegrationChanged(string root){if(string.Equals(root,controller.Root,StringComparison.OrdinalIgnoreCase))ui.BeginInvoke(new Action(QueueSnapshot));}
    private CommunityPreferences InterconnectPreferences(){var preferences=CommunityPreferences.Load(controller.Root);preferences.InterconnectContextMenu=interconnectHost.ContextMenuEnabled;return preferences;}
    private void MonitorLayoutNotice(string text)
    {
        if(connected&&!disposed)_=Send(new{type="card-notice",title="副屏内容已收回",text});
    }
    internal async Task OpenDesktopIconSettings(nint settingsWindow)
    {
        if (settingsWindow==0 || preview || disposed || !connected || visible.Count==0 || child is not { HasExited: false } renderer)
            throw new InvalidOperationException("桌面收纳尚未就绪。");
        await ShowDesktopCommand.Reveal();
        if (disposed || !connected || renderer.HasExited) throw new InvalidOperationException("桌面收纳会话已关闭。");
        AllowSetForegroundWindow((uint)renderer.Id);
        string nonce = Guid.NewGuid().ToString("N");
        var reply = new TaskCompletionSource<JsonElement>(TaskCreationOptions.RunContinuationsAsynchronously);
        probes.Add(nonce, reply);
        try
        {
            await Send(new { type = "grid-settings-open", window = settingsWindow.ToInt64(), nonce });
            var result = await reply.Task.WaitAsync(TimeSpan.FromSeconds(2), stop.Token);
            if (!NativeSystemPanel.Flag(result, "opened")) throw new InvalidOperationException("当前屏幕的桌面图标设置暂不可用。");
        }
        catch (TimeoutException) { throw new InvalidOperationException("桌面图标设置暂未响应。"); }
        finally { probes.Remove(nonce); }
    }

    internal Task? PrepareSettingsClose(nint window)
    {
        if (preview || disposed || !connected || stop.IsCancellationRequested || window == 0) return null;
        return AwaitSettingsClose(window.ToInt64());
    }
    private async Task AwaitSettingsClose(long window)
    {
        const int budget = 128;
        var nonce = Guid.NewGuid().ToString("N");
        var reply = new TaskCompletionSource<JsonElement>(TaskCreationOptions.RunContinuationsAsynchronously);
        probes.Add(nonce, reply);
        try
        {
            var send = Send(new { type = "settings-close-motion", window, nonce, deadline = Environment.TickCount64 + budget });
            await Task.WhenAll(send, reply.Task).WaitAsync(TimeSpan.FromMilliseconds(budget), stop.Token);
        }
        catch (Exception error) when (error is TimeoutException or OperationCanceledException or ObjectDisposedException or IOException) { }
        finally { probes.Remove(nonce); }
    }
    private async Task<object> Probe(JsonElement body,CancellationToken cancellation){
        string action=body.TryGetProperty("action",out var a)?a.GetString()??"snapshot":"snapshot";
        if(action=="close-popup"){if(popups is not null)await popups.Close(cancellation);action="snapshot";}
        if(action=="open-popup"){
            string widget=NativePopupIds.Canonical(body.GetProperty("widget").GetString()??"");
            if(!CompositionPopupSession.Selected(controller.Root).Contains(widget))throw new InvalidDataException("该原生弹窗未启用。");
            shell?.Enqueue(JsonSerializer.SerializeToElement(new{id="__measure-popup",widget}));action="snapshot";
        }
        if(action is not ("snapshot" or "open-folder" or "close-folder" or "show-dock-preview" or "hide-dock-preview" or "show-flyout"))throw new InvalidDataException("不支持的测量动作。");
        string? board=Optional(body,"board"),folder=Optional(body,"folder");
        if(action is "open-folder" or "close-folder")await ui.InvokeAsync(()=>{var b=Board(board??throw new InvalidDataException());if(action=="open-folder"&&!b.Boxes.Any(f=>f.Id==folder))throw new InvalidDataException("文件夹已变化。");});
        string nonce=Guid.NewGuid().ToString("N");var result=new TaskCompletionSource<JsonElement>(TaskCreationOptions.RunContinuationsAsynchronously);
        await ui.InvokeAsync(()=>{if(probes.Count>=4)throw new InvalidDataException("测量请求过多。");probes.Add(nonce,result);});
        try{long? epoch=body.TryGetProperty("expectedInputEpoch",out var epochValue)&&epochValue.ValueKind==JsonValueKind.Number?epochValue.GetInt64():null;await Send(new{type="resource-probe",nonce,action,board,folder,expectedInputEpoch=epoch});var received=await result.Task.WaitAsync(TimeSpan.FromSeconds(5),cancellation);var report=System.Text.Json.Nodes.JsonNode.Parse(received.GetRawText())!.AsObject();if(independentSystem is not null)report["independentSystem"]=JsonSerializer.SerializeToNode(independentSystem.Diagnostics);return JsonSerializer.SerializeToElement(report);}
        finally{await ui.InvokeAsync(()=>probes.Remove(nonce));}
    }
    private object Snapshot()
    {
        var definitions=bridge?.NativeCardDefinitions??catalog.Types;
        bool honorSignedIn=HonorPcManager.ServicesVisible;
        var boards=controller.State.Boards.Where(b=>controller.Screens.Any(s=>s.Id==b.Id)).Select(gridEditor.View).ToArray();
        if(boards.Length==0)throw new InvalidDataException("没有可显示的桌面。");
        var visibleCards=boards.Where(b=>visible.Contains(b.Id)).SelectMany(b=>DesktopCards.Items(b).Where(c=>b.Grid?.Placements.ContainsKey(DesktopCards.Key(c))==true))
            .Concat(recoveryVisible?DesktopDisplayRecovery.Offline(controller.State,controller.Screens).Where(b=>b.Id==recoveryBoard).SelectMany(DesktopCards.Items).Where(c=>recoveryCardIds.Contains(DesktopCards.Key(c))):[]).ToArray();
        var visibleTypes=visibleCards.Select(c=>c.Type).ToArray();
        DemandTools(visibleTypes);
        if(!preview){weather.Demand(visibleCards);clipboardImage.Demand(visibleCards.Any(c=>c.Type=="system.clipboard-image"));encodeck.Demand(visibleTypes.Contains("system.encodeck",StringComparer.Ordinal));}
        bool showBilibili=!preview&&visibleTypes.Contains("system.bilibili",StringComparer.Ordinal);
        bilibili.Demand(showBilibili);
        if(showBilibili)bilibiliConfigured=true;
        else if(bilibiliConfigured && !controller.State.Boards.Any(b=>b.Cards?.Exists(c=>c.Type=="system.bilibili")==true))
        {
            bilibiliConfigured=false;
            _=bilibili.ReleaseRemoved();
        }
        var bilibiliView=bilibili.Projection;
        independentSystem?.MediaCardDemand(!preview&&(visibleTypes.Contains("system.media",StringComparer.Ordinal)||CommunityPreferences.Load(controller.Root).EffectiveDynamicCenterPill));independentSystem?.EncoCardDemand(!preview&&visibleTypes.Contains("system.encodeck",StringComparer.Ordinal));weibo.Demand(!preview&&visibleTypes.Contains("system.weibo",StringComparer.Ordinal));data.Demand(pickerShowsStatus?visibleTypes.Append("system.status"):visibleTypes);handoff.Demand(visibleCards);honorServices.Demand(honorSignedIn&&!preview&&visibleTypes.Contains("system.honor-service",StringComparer.Ordinal));
        return new{session,desktopDirectory=preview?"":Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory),iconIdentityVersion=bridge?.NativeIconIdentityVersion??previewIcons?.IdentityVersion??0,revision=controller.State.Revision,recoveryCount=DesktopDisplayRecovery.Offline(controller.State,controller.Screens).Sum(b=>DesktopGridActions.Expected(b).Count),components=true,desktopRuntime=!preview,fileDropAllowed=!preview&&!controller.Store.ReadOnly&&!controller.FilesBusy,syntheticIcons=false,workspaceVersion=bridge?.NativeWorkspaceVersion??0,
            batteryPower=batteryShown?battery!.Projection:new{},recorderData=recorderShown?recorder!.Projection:new{},screenUsage=usageShown&&usage!=null?usage.Projection:new{},
            bilibiliData=bilibiliView.ValueKind==JsonValueKind.Undefined?(object)new{}:bilibiliView,handoffData=handoff.Projection(visibleCards),honorData=honorServices.Projection(bridge is null?null:bridge.NativeIcon),todoData=visibleTypes.Any(NativeTodoCards.IsTodo)?todos.Projection(controller.State):new{},preferences=InterconnectPreferences(),recycleBinFull=RecycleBinWatch.CurrentFull,frontendVersion=AppController.Version,fixtureRoot=diagnostics,honorSignedIn,cardDefinitions=definitions.Where(d=>honorSignedIn||d.Type!="system.honor-service").ToArray(),cardCatalogVersion=bridge?.NativeCardCatalogVersion??0,boards=boards.Select(board=>{
                var screen=controller.Screens.Single(s=>s.Id==board.Id);double scale=windows.GetValueOrDefault(board.Id).Scale;if(scale==0)scale=1;
                var projection=bridge?.Projection(board,screen,scale)??DesktopGridLayout.Project(board,screen,scale);var placements=board.Grid?.Placements??new Dictionary<string,GridRect>();
                var allTiles=NativeDesktopTrial.DesktopTiles(board).ToArray();var names=allTiles.ToDictionary(t=>t.Key,t=>t.Name);
                foreach(var c in DesktopCards.Items(board))names[DesktopCards.Key(c)]=definitions.FirstOrDefault(d=>d.Type==c.Type)?.Title??"卡片";
                var tiles=allTiles.Where(t=>placements.ContainsKey(t.Key)).Select(t=>{
                    var folderView=t.Folder is {} folder?FolderSort.Project(folder):null;var sort=t.Folder?.SortSettings;
                    return (object)new{t.Key,t.Name,target=t.Item?.Target,iconExecutable=t.Item is null?"":bridge?.NativeDesktopIdentity(t.Item)??previewIcons?.DesktopIdentity(t.Item)??"",isVirtual=t.Item?.IsVirtual??false,isFolder=t.Item?.IsFolder??false,folderId=t.Folder?.Id,sourceDirectory=t.Folder?.SourceDirectory,hasSourceShortcut=t.Folder?.SourceShortcut is not null,hasDirectoryLink=t.Folder?.DirectoryLink is not null,showItemCount=t.Folder?.ShowItemCount??true,showFolderName=t.Folder?.ShowFolderName??true,coverLayout=t.Folder?.CoverLayout,
                        folderSort=new{mode=sort?.Mode??"custom",lastMode=sort?.LastMode??"name",descending=sort?.Descending??false,groupBy=sort?.GroupBy??"none"},folderGroups=folderView?.Groups.Select(g=>new{key=g.Key,label=g.Label,start=g.Start,count=g.Count}),
                        items=folderView?.Items.Select(i=>new{key=DesktopGridActions.ItemKey(i),i.Name,i.Target,iconExecutable=bridge?.NativeDesktopIdentity(i)??previewIcons?.DesktopIdentity(i)??"",isVirtual=i.IsVirtual,isFolder=i.IsFolder})};
                }).ToList();
                foreach(var card in DesktopCards.Items(board).Where(c=>placements.ContainsKey(DesktopCards.Key(c)))){
                    var definition=definitions.FirstOrDefault(d=>d.Type==card.Type);
                    int stackCount=1+(card.StackedCards?.Count??0);
                    int stackIndex=stackCount>1?Math.Clamp(card.StackIndex,0,stackCount-1):0;
                    string[]? stackTitles=stackCount>1
                        ?new[]{definition?.Title??"卡片"}.Concat(card.StackedCards!.Select(m=>definitions.FirstOrDefault(d=>d.Type==m.Type)?.Title??"卡片")).ToArray()
                        :null;
                    tiles.Add(new{key=DesktopCards.Key(card),name=definition?.Title??"卡片",card=new{card.Id,card.Type,card.Columns,card.Rows,Settings=card.Type=="system.handoff"?JsonSerializer.SerializeToElement(new{version=1}):card.Settings,custom=definition?.Custom,stackCount,stackIndex,stackTitles}});
                }
                return new{board.Id,board.Name,screen=bridge?.DesktopSurface(screen)??screen,
                    projection=preview?new{originX=14d,originY=76d,stepX=96d,stepY=96d,scale=scale}:new{originX=projection.OriginX/scale,originY=projection.OriginY/scale,stepX=projection.StepX/scale,stepY=projection.StepY/scale,scale=scale},
                    sortMode=board.SortSettings?.Mode??"custom",sortDescending=board.SortSettings?.Descending??false,gridNotice=projection.Notice,pageId=board.ActivePageId,pages=board.Pages?.Select(p=>p.Id).ToArray(),paged=board.Paged,pageLimit=DesktopPages.MaximumPages,gridColumns=board.Grid?.Columns??0,gridRows=board.Grid?.Rows??0,
                    pageCounts=board.Pages?.ToDictionary(p=>p.Id,p=>p.Grid.Placements.Count),unplaced=board.Unplaced.Keys.Take(1024).Select(key=>new{key,name=names.GetValueOrDefault(key,"未命名项目")}),
                    placements=placements.Select(p=>new{key=p.Key,p.Value.X,p.Value.Y,p.Value.W,p.Value.H}),tiles};
            })};
    }
    private void QueueSnapshot()
    {
        if(disposed||!connected)return;
        if(ui.CheckAccess())cardReplies.ObserveFolders(controller.State);
        if(queued)return;
        if(cardReplies.DeferSnapshot())return;queued=true;
        ui.BeginInvoke(DispatcherPriority.Background,new Action(async()=>{
            queued=false;if(disposed)return;cardReplies.ObserveFolders(controller.State);if(cardReplies.DeferSnapshot())return;
            try{await Send(new{type="state",snapshot=Snapshot()});if(recoveryVisible)await Send(new{type="recovery-view",data=RecoveryView(recoveryBoard,recoveryFolder,recoveryOffset)});}catch(Exception e){controller.Log("composition_snapshot_error",new{error=e.Message});}
        }));
    }
    private void ImageInvalidated(string path)
    {
        if(disposed||!connected)return;
        _=Send(new{type="images-invalidated",path});
        if(DesktopIcons.FileThumbnail(path))IconInvalidated(DesktopGridActions.ItemKey(new DesktopItem{Target=path}));
    }
    private void IconInvalidated(string key){if(!disposed&&connected){_=Send(new{type="icons-invalidated",keys=new[]{key}});if(key==DesktopGridActions.ItemKey(new DesktopItem{Target=ShellClipboardCommands.RecycleBinTarget,IsVirtual=true}))QueueSnapshot();}}
    // Each identity requires a normalized path and SHA-256. Resolve the whole
    // bounded batch on the current UI snapshot, without caching user paths
    // across page changes, renames, folder changes or display hot-plug.
    internal static DesktopItem?[] ResolveIconItems(List<DesktopItem>? members,string[] keys)
    {
        if(keys.Length>16)throw new InvalidDataException();
        foreach(string key in keys)
            if(key is null||!key.StartsWith("item:",StringComparison.Ordinal))throw new InvalidDataException("不是文件引用。");
        var result=new DesktopItem?[keys.Length];
        if(members is null||keys.Length==0)return result;
        foreach(var member in members){
            string identity=DesktopGridActions.ItemKey(member);
            // Preserve request order and duplicates. Continue through the full
            // list to reject ambiguous membership as SingleOrDefault did.
            for(int slot=0;slot<keys.Length;slot++){
                if(identity!=keys[slot])continue;
                if(result[slot] is not null)throw new InvalidOperationException("文件引用不唯一。");
                result[slot]=member;
            }
        }
        return result;
    }
    private void IconsReady(){if(!disposed&&connected){_=Send(new{type="icons-ready"});ui.BeginInvoke(new Action(()=>{if(!disposed)handoff.RefreshImages();}));QueueSnapshot();}}
    private void Record(string phase,object detail)
    {
        File.AppendAllText(Path.Combine(diagnostics,"interaction.jsonl"),JsonSerializer.Serialize(new{at=DateTimeOffset.Now,phase,detail},Wire)+Environment.NewLine);
    }
    // One spare per desktop. No strong reference to image-sized buffers while
    // idle. Each in-flight frame owns its entire memory until WriteAsync ends.
    private WeakReference<System.Buffers.ArrayBufferWriter<byte>>? sparePacket;
    private async Task Send(object value)
    {
        var slot=Interlocked.Exchange(ref sparePacket,null);
        if(slot is null || !slot.TryGetTarget(out var buffer))
        {
            buffer=new System.Buffers.ArrayBufferWriter<byte>(4096);
            slot=new(buffer);
        }
        try
        {
            // Serialize before the gate so the caller's snapshot cannot change
            // while queued. Reserve the prefix in the same byte-stream frame.
            buffer.GetSpan(sizeof(int));buffer.Advance(sizeof(int));
            using(var writer=new Utf8JsonWriter(buffer))
                JsonSerializer.Serialize(writer,value,Wire);
            int length=buffer.WrittenCount-sizeof(int);
            if(length>MaxPacket)throw new InvalidDataException("原生桌面数据超过单包上限。");
            var bytes=buffer.WrittenMemory;
            BinaryPrimitives.WriteInt32LittleEndian(MemoryMarshal.AsMemory(bytes).Span,length);
            // A screenshot STA may exit while its Dock release is in flight.
            await sender.WaitAsync(stop.Token).ConfigureAwait(false);
            try{await pipe.WriteAsync(bytes,stop.Token).ConfigureAwait(false);}
            catch(Exception e)when(e is IOException or OperationCanceledException or ObjectDisposedException){if(!disposed)stop.Cancel();}
            finally{sender.Release();}
        }
        finally
        {
            buffer.Clear();
            // Utf8JsonWriter reserves up to three bytes per UTF-16 code unit
            // even for ASCII image data. Keep a weak slot for legal large frames.
            if(buffer.Capacity<=4*MaxPacket)Interlocked.CompareExchange(ref sparePacket,slot,null);
        }
    }
    private async Task<JsonElement> Call(string path,object body,string method="POST")
    {
        if(client is null)throw new InvalidOperationException("隔离预览不调用正式桌面接口。");
        using var request=new HttpRequestMessage(new HttpMethod(method),path);
        if(method!="GET")request.Content=new StringContent(JsonSerializer.Serialize(body,Wire),Encoding.UTF8,"application/json");
        using var response=await client.SendAsync(request,stop.Token).ConfigureAwait(false);
        using var json=JsonDocument.Parse(await response.Content.ReadAsByteArrayAsync(stop.Token));var value=json.RootElement.Clone();
        if(!response.IsSuccessStatusCode)throw new LayoutEditException(value.TryGetProperty("error",out var error)?error.GetString()??"桌面操作失败":"桌面操作失败");
        return value;
    }
    internal static (string Session,string Track) MediaCommandIdentity(string kind,JsonElement request)
    {
        // Source selection works without playback. Transport commands must
        // still identify the original session and track to reject stale clicks.
        if(kind=="media-sources")return ("","");
        string session=Text(request,"sessionId");
        return (session,kind=="media-unpin-application" ? "" : Text(request,"trackId"));
    }
    private static string Text(JsonElement value,string name)=>value.GetProperty(name).GetString()??throw new InvalidDataException(name);
    private static string? Optional(JsonElement value,string name)=>value.TryGetProperty(name,out var v)&&v.ValueKind==JsonValueKind.String?v.GetString():null;
    internal static string[] ContextItemIds(JsonElement request)
    {
        var ids=request.GetProperty("keys").EnumerateArray().Select(v=>v.GetString()??"").Where(k=>k.StartsWith("item:",StringComparison.Ordinal)).Select(k=>k[5..]).ToArray();
        if(ids.Length>ShellDesktop.MaximumSelection)throw new InvalidDataException("Windows 文件菜单选择超出上限。");
        return ids;
    }
    internal static object ContextInvocation(string board,string requestId,JsonElement request)
    {
        bool permanent=request.TryGetProperty("permanentDelete",out var mode)&&mode.GetBoolean();
        if(permanent&&(!request.TryGetProperty("keys",out var keys)||keys.ValueKind!=JsonValueKind.Array||keys.GetArrayLength() is <1 or >ShellDesktop.MaximumSelection||
            keys.EnumerateArray().Any(key=>key.ValueKind!=JsonValueKind.String||key.GetString() is not {} text||!text.StartsWith("item:",StringComparison.Ordinal)||text.Length==5)))
            throw new InvalidDataException("永久删除只接受本次选中的真实文件项目。");
        return new{monitorId=board,requestId,path=request.GetProperty("path"),x=request.GetProperty("cellX").GetInt32(),y=request.GetProperty("cellY").GetInt32(),permanentDelete=permanent};
    }
    private Board Board(string id)=>controller.State.Boards.Single(b=>b.Id==id&&controller.Screens.Any(s=>s.Id==b.Id));
    private bool WindowsBackedFolder(string board,string? folder)=>
        folder is not null&&Board(board).Boxes.Single(box=>box.Id==folder).SourceDirectory is not null;
    private DesktopItem Item(string board,string? folder,string key)
    {
        if(!key.StartsWith("item:",StringComparison.Ordinal))throw new InvalidDataException("不是文件引用。");
        var b=Board(board);return (folder is null?b.RootItems:b.Boxes.Single(f=>f.Id==folder).Items).Single(i=>DesktopGridActions.ItemKey(i)==key);
    }
    private DesktopItem[] FileMembers(NativeDesktopTrial.DragPayload drag)
    {
        if(drag.Keys.Any(key=>!key.StartsWith("item:",StringComparison.Ordinal)))throw new LayoutEditException("文件夹成员只能是文件引用。");
        var board=Board(drag.Board);
        var members=drag.Folder is null?board.RootItems:board.Boxes.Single(box=>box.Id==drag.Folder).Items;
        // Resolve all keys once per action. Recomputing SHA-based ItemKey for
        // every selected member creates quadratic allocations on large desktops.
        var index=new Dictionary<string,DesktopItem>(StringComparer.Ordinal);
        foreach(var member in members)if(!index.TryAdd(DesktopGridActions.ItemKey(member),member))throw new LayoutEditException("来源文件引用重复，请刷新后重试。");
        return drag.Keys.Select(key=>index.TryGetValue(key,out var item)?item:throw new LayoutEditException("拖动成员已离开来源位置。")).ToArray();
    }
    private static List<DesktopItem>? ReferenceItems(Board board,string? folder)
        =>string.IsNullOrEmpty(folder)?board.RootItems:board.Boxes.SingleOrDefault(box=>box.Id==folder&&box.SourceDirectory is null)?.Items;
    private string? ReferenceTarget(string board,string? folder,string key)
        =>ReferenceItems(Board(board),folder)?.SingleOrDefault(item=>!item.IsVirtual&&DesktopGridActions.ItemKey(item)==key)?.Target;
    private NativeDesktopTrial.DragPayload Drag(JsonElement request)
    {
        var drag=request.GetProperty("drag").Deserialize<NativeDesktopTrial.DragPayload>(new JsonSerializerOptions{PropertyNameCaseInsensitive=true})??throw new InvalidDataException();
        if(drag.Session!=session||!(drag.Revision==controller.State.Revision&&drag.Lease is null||dragLease?.Accept(drag,controller.State.Revision)==true)||drag.Keys.Length is <1 or >256||!drag.Keys.Contains(drag.Anchor)||drag.Keys.Distinct().Count()!=drag.Keys.Length)throw new LayoutEditException("拖放来源或布局版本已变化。");
        if(drag.Folder is null)
        {
            string? sourcePage=dragLease?.Accept(drag,controller.State.Revision)==true?dragLease.SourcePage:Board(drag.Board).ActivePageId;
            DesktopRootGroupOperations.Validate(controller.State,drag.Board,sourcePage,drag.Keys,drag.Anchor);
        }
        else _=FileMembers(drag);
        return drag with {Revision=controller.State.Revision};
    }
    private Task<object> Execute(JsonElement request)=>ExecuteCore(request,null);
    private async Task<object> ExecuteCore(JsonElement request,NativeCardReplyOrdering.FolderScope? folderOrdering)
    {
        string op=Text(request,"op");long id=request.GetProperty("id").GetInt64(),beforeRevision=controller.State.Revision;object? result=null;
        try{
            if(Text(request,"session")!=session)throw new InvalidDataException("原生会话已变化。");
            if(op=="topdrop-native"){
                result=await(await ui.InvokeAsync(()=>interconnectHost.TopDrop?.Handle(request)??Task.FromResult<object>(new{ready=false,accepted=false})));
                return new{id,ok=true,result};
            }
            bool undo=op=="clipboard"&&Optional(request,"action")=="undo";
            if(!undo&&op is not ("handoff-info" or "file-info" or "recovery-open" or "recovery-icons" or "snapshot" or "icons" or "telemetry" or "finishOutbound" or "register" or "visibility" or "picker-status-visibility" or "popup-shown" or "popup-result" or "popup-command" or "popup-icons" or "card-manage" or "context-menu" or "shell-ready" or "shell-command" or "shell-icons" or "stage-window-activate" or "dock-media-action" or "dock-media-artwork" or "dock-pin-files" or "resource-report" or "grid-settings" or "flyout-adjust" or "user-avatar-refresh")&&request.GetProperty("revision").GetInt64()!=controller.State.Revision)throw new LayoutEditException("布局已变化，请重试。");
            switch(op){
                case "user-avatar-refresh":independentSystem?.RefreshUserAvatar();break;
                case "handoff-info":result=await HandoffInfo(request);break;
                case "file-info":result=await FileHoverInfo(request);break;
                case "recovery-open":result=await ui.InvokeAsync(()=>RecoveryOpen(request));break;
                case "recovery-action":result=await ui.InvokeAsync(()=>RecoveryAction(request));break;
                case "recovery-icons":result=await ui.InvokeAsync(()=>RecoveryIcons(request));break;
                case "snapshot":break;
                case "flyout-adjust":{
                    if(preview||independentSystem is null)throw new InvalidOperationException("系统调节服务尚未就绪。");
                    if(!CompositionRendererIdentity.Verify(request.GetProperty("window").GetInt64(),controller.Root))throw new InvalidDataException("通知窗口已变化。");
                    result=await independentSystem.AdjustFlyout(request);break;
                }
                case "grid-settings":{
                    result=await ui.InvokeAsync(()=>{string board=Text(request,"board");_ = Board(board);var display=controller.Screens.Single(s=>s.Id==board);double scale=windows.GetValueOrDefault(board).Scale;if(scale==0)scale=1;
                        return gridEditor.Handle(board,display,scale,bridge?.NativeDock(board)??DesktopDockFootprint.None,request,bridge?.Projection(controller.State.Boards.Single(row=>row.Id==board),display,scale),bridge?.InitialBarSizing);});break;
                }
                case "desktop-sort":{
                    if(!await sorting.WaitAsync(0,stop.Token))throw new LayoutEditException("正在读取排序信息，请稍候。");
                    try{
                        string board=Text(request,"board"),mode=Text(request,"mode");bool descending=request.GetProperty("descending").GetBoolean();
                        var before=await ui.InvokeAsync(()=>{if(controller.Store.ReadOnly||controller.Collections.IsBusy)throw new LayoutEditException("当前布局暂时不可编辑。");return DesktopGridLayout.Copy(Board(board));});
                        var properties=await DesktopSort.Metadata(controller.Root,before,mode,stop.Token);
                        var sorted=await Task.Run(()=>DesktopSort.Arrange(before,mode,descending,properties),stop.Token);
                        await ui.InvokeAsync(()=>{
                            layoutUndo.CheckSize(before,sorted);
                            controller.Commit(state=>{var index=state.Boards.FindIndex(b=>b.Id==board);if(index<0||DesktopGridLayout.Stamp(state.Boards[index])!=DesktopGridLayout.Stamp(before))throw new LayoutEditException("读取排序信息期间桌面已变化，原位置已保留，请重试。");state.Boards[index]=sorted;state.SchemaVersion=Math.Max(7,state.SchemaVersion);},"桌面排序已完成，卡片与大文件夹位置保留。");
                            layoutUndo.Push(before,Board(board));
                        });
                    }finally{sorting.Release();}break;
                }
                case "desktop-organize":{
                    if(!await sorting.WaitAsync(0,stop.Token))throw new LayoutEditException("正在整理桌面，请稍候。");
                    try{
                        string board=Text(request,"board");
                        var source=await ui.InvokeAsync(()=>{
                            if(controller.Store.ReadOnly||controller.Collections.IsBusy)throw new LayoutEditException("当前布局暂时不可编辑。");
                            var current=Board(board);var display=controller.Screens.Single(s=>s.Id==board);double scale=windows.GetValueOrDefault(board).Scale;if(scale==0)scale=1;
                            return(Original:DesktopGridLayout.Copy(current),Projection:bridge?.Projection(current,display,scale)??DesktopGridLayout.Project(current,display,scale,bridge?.NativeDock(board)??DesktopDockFootprint.None));
                        });
                        var organized=await Task.Run(()=>DesktopOrganizer.Organize(source.Original,source.Projection),stop.Token);
                        await ui.InvokeAsync(()=>{
                            if(organized.MovedCount==0){controller.SetStatus("当前桌面没有需要整理的零散项目。");return;}
                            layoutUndo.CheckSize(source.Original,organized.Board);
                            controller.Commit(state=>{var index=state.Boards.FindIndex(b=>b.Id==board);if(index<0||DesktopGridLayout.Stamp(state.Boards[index])!=DesktopGridLayout.Stamp(source.Original))throw new LayoutEditException("整理期间桌面已变化，原布局保留，请重试。");state.Boards[index]=organized.Board;},$"一键整理已完成（整理 {organized.MovedCount} 项），按 Ctrl+Z 可撤销。");
                            layoutUndo.Push(source.Original,Board(board));
                        });
                        int away=organized.MovedCount==0?0:organized.Board.Boxes.Count(box=>source.Original.Boxes.All(prior=>prior.Id!=box.Id)&&organized.Board.Grid?.Placements.ContainsKey(DesktopGridActions.FolderKey(box))!=true);
                        if(connected&&!disposed)await Send(new{type="card-notice",title="桌面整理",text=organized.MovedCount==0?"当前桌面没有需要整理的零散项目。":$"一键整理已完成（整理 {organized.MovedCount} 项{(away>0?$"，其中 {away} 个大文件夹放不下当前页":"")}），按 Ctrl+Z 可撤销。"});
                    }finally{sorting.Release();}break;
                }
                case "folder-sort":{
                    if(!await sorting.WaitAsync(0,stop.Token))throw new LayoutEditException("正在读取排序信息，请稍候。");
                    try{
                        var command=FolderSort.ReadCommand(request);string board=command.Board,folder=command.Folder,mode=command.Mode,groupBy=command.GroupBy;bool descending=command.Descending;
                        var before=await ui.InvokeAsync(()=>{_=Board(board);return FolderSort.Snapshot(controller.State,command,controller.Store.ReadOnly,controller.FilesBusy);});
                        var properties=await FolderSort.Metadata(controller.Root,before,mode,groupBy,stop.Token);
                        var sorted=await Task.Run(()=>FolderSort.Arrange(before,mode,descending,groupBy,properties),stop.Token);
                        await ui.InvokeAsync(()=>{
                            if(controller.FilesBusy)throw new LayoutEditException("文件操作尚未完成，请稍后重试。");
                            var original=DesktopGridLayout.Copy(Board(board));var after=DesktopGridLayout.Copy(original);int at=after.Boxes.FindIndex(b=>b.Id==folder);if(at<0||FolderSort.Stamp(after.Boxes[at])!=FolderSort.Stamp(before))throw new LayoutEditException("读取排序信息期间文件夹已变化，原顺序已保留，请重试。");after.Boxes[at]=sorted;layoutUndo.CheckSize(original,after);
                            controller.Commit(state=>FolderSort.Apply(state,board,before,sorted),"大文件夹排序已更新，桌面位置保留。");
                            layoutUndo.Push(original,Board(board));
                        });
                    }finally{sorting.Release();}break;
                }
                case "popup-shown":await ui.InvokeAsync(()=>PopupFor(request)?.Shown(request));break;
                case "popup-result":await ui.InvokeAsync(()=>PopupFor(request)?.Result(request));break;
                case "popup-command":await ui.InvokeAsync(()=>PopupFor(request)?.Command(request));break;
                case "resource-report":await ui.InvokeAsync(()=>{if(probes.TryGetValue(Text(request,"nonce"),out var probe))probe.TrySetResult(request.GetProperty("data").Clone());});break;
                case "shell-ready":await ui.InvokeAsync(()=>shell?.Ready(request));break;
                case "shell-command":await ui.InvokeAsync(()=>shell?.Command(request));break;
                case "popup-icons":result=await ui.InvokeAsync(()=>PopupFor(request)?.Icons(request));break;
                case "shell-icons":result=await ui.InvokeAsync(()=>shell?.Icons(request));break;
                case "stage-window-activate":
                    if(preview||independentSystem is not {} stageSystem)throw new InvalidOperationException("台前调度暂不可用。");
                    await stageSystem.ActivateStageWindow(Text(request,"windowId"),request.GetProperty("target").GetUInt64());
                    break;
                case "dock-media-artwork":
                    if(independentSystem is { } coverProvider)
                        result=await coverProvider.DockMediaArtwork(Text(request,"itemId"),Text(request,"sessionId"),Text(request,"trackId"));
                    break;
                case "dock-media-action":
                    if(independentSystem is { } mediaControls)
                        await mediaControls.DockMediaAction(Text(request,"kind"),Text(request,"itemId"),Text(request,"sessionId"),Text(request,"trackId"));
                    break;
                case "register":{
                    string board=Text(request,"board");
                    long hwnd=request.GetProperty("window").GetInt64();double scale=request.GetProperty("dpi").GetDouble()/96;
                    if(!double.IsFinite(scale)||scale is <.5 or >8)throw new InvalidDataException();
                    // A late DPI/work-area message can race removal of the old monitor.
                    // Resolve the surface and publish its handle in the same UI turn.
                    var screen=await ui.InvokeAsync(()=>{
                        var display=controller.Screens.SingleOrDefault(s=>s.Id==board);
                        if(display is null){
                            windows.Remove(board);visible.Remove(board);
                            return null;
                        }
                        if(!preview)NativeRegion.Verify(hwnd,controller.Root);
                        var surface=bridge?.DesktopSurface(display)??display;
                        windows[board]=(hwnd,scale);
                        return surface;
                    });
                    if(screen is null)return new{id,ok=false,background=true,detached=true,snapshot=await ui.InvokeAsync(Snapshot)};
                    if(!preview){
                        if(PureNaturalNative.IsFullscreenBusy()&&await ui.InvokeAsync(()=>windows.ContainsKey(board)))break;
                        var registration=await Call("/register",new{monitorId=board,rect=new{left=screen.X,top=screen.Y,right=screen.X+screen.Width,bottom=screen.Y+screen.Height},scale});
                        if(registration.TryGetProperty("stable",out var stable)&&stable.ValueKind==JsonValueKind.True&&
                            await ui.InvokeAsync(()=>bridge!.CanReuseRegistration(board,hwnd,scale,screen,registration.GetProperty("workspaceRevision").GetInt64())))break;
                        await Call("/prepare-window",new{monitorId=board,widgetId=DesktopBridge.WidgetId,windowId=hwnd});
                        await Call("/ready",new{monitorId=board,widgetId=DesktopBridge.WidgetId,windowId=hwnd,frontendVersion=AppController.Version,origin="native-composition",sdkVersion="native-1",viewport=new{width=screen.Width/scale,height=screen.Height/scale},regions=new[]{new{left=0,top=0,right=screen.Width/scale,bottom=screen.Height/scale}}});
                    }
                    if(preview)QueueSnapshot();
                    // The registration reply already includes a fresh snapshot for all
                    // windows. Independent workspace, icon and visibility signals still queue.
                    break;
                }
                case "picker-status-visibility":{
                    bool shown=request.GetProperty("visible").GetBoolean();
                    await ui.InvokeAsync(()=>{if(pickerShowsStatus!=shown){pickerShowsStatus=shown;QueueSnapshot();}});
                    break;
                }
                case "visibility":{
                    bool changed=await ui.InvokeAsync(()=>{string board=Text(request,"board");return request.GetProperty("visible").GetBoolean()&&controller.Screens.Any(s=>s.Id==board)?visible.Add(board):visible.Remove(board);});
                    if(changed)QueueSnapshot();break;
                }
                case "icons":{
                    if(Optional(request,"countdownCard") is {} countdownId){
                        string? asset=await ui.InvokeAsync(()=>{
                            var view=controller.State.Boards.SingleOrDefault(b=>b.Id==Text(request,"board"));
                            var item=view?.Cards?.FirstOrDefault(c=>c.Id==countdownId&&c.Type=="system.countdown");
                            return item!=null&&view!.Grid?.Placements.ContainsKey(DesktopCards.Key(item))==true
                                ?CardCountdown.Background(item.Settings):null;
                        });
                        result=new{asset,image=asset==null?null:await Task.Run(()=>CountdownArtwork.Read(controller.Root,asset),stop.Token)};
                        break;
                    }
                    result=await ui.InvokeAsync(()=>{
                        string board=Text(request,"board");string? folder=Optional(request,"folder");var keys=request.GetProperty("keys").EnumerateArray().Select(v=>v.GetString()!).ToArray();if(keys.Length>16)throw new InvalidDataException();
                        // Read current membership: hotplug, page changes or file moves can
                        // legitimately invalidate an outstanding, read-only icon batch.
                        var current=controller.State.Boards.SingleOrDefault(b=>b.Id==board&&controller.Screens.Any(s=>s.Id==b.Id));
                        var members=folder is null?current?.RootItems:current?.Boxes.SingleOrDefault(f=>f.Id==folder)?.Items;
                        var batch=ResolveIconItems(members,keys);
                        return new{icons=keys.Select((key,index)=>{
                            var item=batch[index];
                            string? uri=item is null?null:bridge?.NativeIcon(item)??previewIcons?.Get(item);
                            return new{key,png=uri is not null&&uri.StartsWith("data:image/png;base64,",StringComparison.Ordinal)&&uri.Length<90000?uri[22..]:null};
                        }).ToArray()};
                    });break;
                }
                case "telemetry":{
                    string phase=Text(request,"phase");if(phase.Length>80)throw new InvalidDataException();
                    var detail=request.TryGetProperty("detail",out var value)?value:JsonSerializer.SerializeToElement(new{});
                    if(detail.GetRawText().Length>32768)throw new InvalidDataException();Record("composition-"+phase,detail);
                    // Keep a critical receipt with the main log even if the
                    // renderer closes its transport immediately after failure.
                    if(phase is "fatal" or "fatal-std" or "render-failure")controller.Log("composition_renderer_failure",new{phase,detail});
                    if(preview&&phase=="benchmark-complete")previewBenchmarkComplete=true;
                    if(phase.StartsWith("benchmark-",StringComparison.Ordinal))StateStore.AtomicWrite(Path.Combine(diagnostics,"phase.json"),JsonSerializer.Serialize(new{phase,at=DateTimeOffset.Now},Wire),null);
                    break;
                }
                case "prepareOutbound":{
                    var drag=await ui.InvokeAsync(()=>Drag(request));
                    var lease=await ui.InvokeAsync(()=>dragLease=new CompositionDragLease(drag,Board(drag.Board).ActivePageId));
                    var intents=JsonSerializer.SerializeToElement(Array.Empty<string>());
                    if(!preview&&drag.Keys.All(k=>k.StartsWith("item:",StringComparison.Ordinal))&&await ui.InvokeAsync(()=>FileMembers(drag).All(item=>!item.IsVirtual&&!string.IsNullOrWhiteSpace(item.Target)))){
                        var response=await Call("/desktop-native-drag-source",new{monitorId=drag.Board,windowId=windows[drag.Board].Window,revision=drag.Revision,itemIds=drag.Keys.Select(k=>k[5..]).ToArray()});intents=response.GetProperty("dragIds").Clone();
                    }
                    result=new{intents,lease=lease.Token,page=lease.SourcePage};break;
                }
                case "finishOutbound":{
                    await ui.InvokeAsync(()=>{if(dragLease?.Token==Optional(request,"lease"))dragLease=null;});
                    if(!preview&&request.GetProperty("intents").GetArrayLength()>0){string board=Text(request,"board");await Call("/desktop-native-drag-finish",new{monitorId=board,windowId=windows[board].Window,dragIds=request.GetProperty("intents")});}break;
                }
                case "drag-page":{
                    var drag=await ui.InvokeAsync(()=>Drag(request));string board=Text(request,"board"),page=Text(request,"page");
                    await ui.InvokeAsync(()=>{var b=Board(board);int from=b.Pages?.FindIndex(p=>p.Id==b.ActivePageId)??-1,to=b.Pages?.FindIndex(p=>p.Id==page)??-1;if(drag.Lease is null||dragLease is null||!b.Paged||from<0||Math.Abs(to-from)!=1)throw new LayoutEditException("拖动只能切换相邻的现有页面。");});
                    long before=controller.State.Revision;
                    if(preview)await ui.InvokeAsync(()=>controller.Commit(state=>DesktopPages.Select(state.Boards.Single(b=>b.Id==board),page),"拖动已切换预览页。"));
                    else await Call("/desktop-page-action",new{monitorId=board,revision=before,kind="select",pageId=page});
                    await ui.InvokeAsync(()=>dragLease!.Advance(before,controller.State.Revision));break;
                }
                case "move":case "moveAuto":{
                    var drag=await ui.InvokeAsync(()=>Drag(request));string destination=Text(request,"destination");string? folder=Optional(request,"destinationFolder");
                    bool rootObjects=drag.Keys.Any(key=>!key.StartsWith("item:",StringComparison.Ordinal));
                    if(rootObjects&&(drag.Folder is not null||folder is not null))throw new LayoutEditException("包含大文件夹或卡片的选择只能整组移动到桌面。");
                    if(!preview&&op=="move"&&folder is not null&&
                        await ui.InvokeAsync(()=>!WindowsBackedFolder(destination,folder)))
                    {
                        bool copy=request.TryGetProperty("control",out var key)&&key.ValueKind==JsonValueKind.True;
                        bool move=request.TryGetProperty("shift",out var shiftKey)&&shiftKey.ValueKind==JsonValueKind.True;
                        int offered=request.TryGetProperty("allowedEffects",out var offeredValue)?offeredValue.GetInt32():3;
                        var target=new WindowsFolderDropTarget(destination,folder,copy,move,AllowedEffects:offered);
                        result=await (bridge??throw new InvalidOperationException()).NativeVirtualFolderDrop(target,drag,null,stop.Token);
                        break;
                    }
                    bool windowsFolder=!preview&&op=="move"&&(folder is not null||drag.Folder is not null)&&
                        await ui.InvokeAsync(()=>WindowsBackedFolder(drag.Board,drag.Folder)||WindowsBackedFolder(destination,folder));
                    if(windowsFolder)
                    {
                        bool control=request.TryGetProperty("control",out var ctrl)&&ctrl.ValueKind==JsonValueKind.True;
                        bool shift=request.TryGetProperty("shift",out var shiftKey)&&shiftKey.ValueKind==JsonValueKind.True;
                        int offered=request.TryGetProperty("allowedEffects",out var offeredValue)?offeredValue.GetInt32():3;
                        var target=new WindowsFolderDropTarget(destination,folder,control,shift,DesktopCreation.Position(request),offered);
                        result=await (bridge??throw new InvalidOperationException()).NativeWindowsFolderDrop(target,drag,null,stop.Token);
                        break;
                    }
                    int x=request.TryGetProperty("x",out var px)?px.GetInt32():0,y=request.TryGetProperty("y",out var py)?py.GetInt32():0;
                    string? sourcePage=await ui.InvokeAsync(()=>drag.Lease is not null?dragLease?.SourcePage:null);
                    if(rootObjects)
                    {
                        string? fromPage=await ui.InvokeAsync(()=>sourcePage??Board(drag.Board).ActivePageId);
                        string? destinationPage=await ui.InvokeAsync(()=>Board(destination).ActivePageId);
                        if(preview)await ui.InvokeAsync(()=>controller.Commit(state=>{
                            if(op=="moveAuto")DesktopRootGroupOperations.MoveAuto(state,drag.Board,fromPage,destination,destinationPage,drag.Keys,drag.Anchor);
                            else DesktopRootGroupOperations.Move(state,drag.Board,fromPage,destination,destinationPage,drag.Keys,drag.Anchor,x,y);
                        },"整组选中项目的位置已保存。"));
                        else await Call("/grid-action",new{monitorId=drag.Board,revision=drag.Revision,kind="move-group",sourcePageId=fromPage,boardId=destination,destinationPageId=destinationPage,tileIds=drag.Keys,tileId=drag.Anchor,automatic=op=="moveAuto",x,y});
                        break;
                    }
                    if(destination==drag.Board&&sourcePage is not null&&await ui.InvokeAsync(()=>Board(drag.Board).ActivePageId!=sourcePage)){
                        string destinationPage=await ui.InvokeAsync(()=>Board(destination).ActivePageId!);
                        if(preview)await ui.InvokeAsync(()=>controller.Commit(state=>DesktopPages.Drop(state,state.Boards.Single(b=>b.Id==destination),sourcePage,destinationPage,drag.Keys,drag.Anchor,drag.Folder,folder,x,y),"跨页位置已保存。"));
                        else await Call("/grid-action",new{monitorId=destination,revision=drag.Revision,kind="page-drop",sourcePageId=sourcePage,destinationPageId=destinationPage,tileIds=drag.Keys,tileId=drag.Anchor,sourceFolder=drag.Folder,destinationFolder=folder,x,y});
                        break;
                    }
                    if(op=="moveAuto"){
                        var slot=await ui.InvokeAsync(()=>{var source=Board(drag.Board);var rect=source.Grid!.Placements.GetValueOrDefault(drag.Anchor)??new GridRect(0,0,1,1);return DesktopGridActions.ReserveSpace(Board(destination),rect.W,rect.H);});x=slot.X;y=slot.Y;
                    }
                    if(preview)await ui.InvokeAsync(()=>controller.Commit(state=>{
                        var source=state.Boards.Single(b=>b.Id==drag.Board);var target=state.Boards.Single(b=>b.Id==destination);
                        DesktopPages.OnSourcePage(source,sourcePage,()=>{
                        if(drag.Anchor.StartsWith("card:",StringComparison.Ordinal)){if(folder is not null)throw new LayoutEditException("卡片不能放入文件夹。");if(source.Id==target.Id)DesktopGridActions.Place(source,drag.Anchor,x,y);else DesktopCards.Transfer(source,target,drag.Anchor[5..],x,y);}
                        else if(drag.Anchor.StartsWith("folder:",StringComparison.Ordinal)){if(folder is not null)throw new LayoutEditException("文件夹不能嵌套。");if(source.Id==target.Id)DesktopGridActions.Place(source,drag.Anchor,x,y);else UnifiedDesktopGrid.Transfer(state,source,target,drag.Anchor,null,x,y);}
                        else DesktopGroupBridgeActions.Reference(state,source,target,drag.Keys,drag.Anchor,drag.Folder,folder,x,y);
                        });
                    },"原生预览布局已更新。"));
                    else if(drag.Anchor.StartsWith("item:",StringComparison.Ordinal))await Call("/composition-reference",new{monitorId=drag.Board,revision=drag.Revision,destination,keys=drag.Keys,anchor=drag.Anchor,sourceFolder=drag.Folder,destinationFolder=folder,sourcePageId=sourcePage,x,y});
                    else if(destination!=drag.Board)await Call("/grid-action",new{monitorId=drag.Board,revision=drag.Revision,kind="move-screen",tileId=drag.Anchor,boardId=destination,sourcePageId=sourcePage,x,y});
                    else await Call("/grid-action",new{monitorId=drag.Board,revision=drag.Revision,kind="place",tileId=drag.Anchor,x,y});
                    break;
                }
                case "reorder":{
                    int? insertionIndex=request.TryGetProperty("insertionIndex",out var insertion)&&insertion.ValueKind==JsonValueKind.Number?insertion.GetInt32():null;
                    var drag=await ui.InvokeAsync(()=>Drag(request));string target=Text(request,"target");
                    if(preview)await ui.InvokeAsync(()=>controller.Commit(state=>DesktopFolderOrder.Reorder(state.Boards.Single(b=>b.Id==drag.Board),drag.Folder??throw new InvalidDataException(),drag.Keys,drag.Anchor,target,insertionIndex),"预览文件夹顺序已更新。"));
                    else await Call("/composition-folder-order",new{monitorId=drag.Board,revision=drag.Revision,folder=drag.Folder,keys=drag.Keys,anchor=drag.Anchor,target,insertionIndex});break;
                }
                case "open":{
                    if(preview)throw new LayoutEditException("此性能预览不打开真实文件。");
                    string board=Text(request,"board"),key=Text(request,"key");
                    if(!key.StartsWith("item:",StringComparison.Ordinal))throw new InvalidDataException("不是文件引用。");
                    await Call("/grid-action",new{monitorId=board,revision=beforeRevision,kind="open",itemId=key[5..]});break;
                }
                case "quicklook":{
                    if(preview)break;
                    string board=Text(request,"board"),key=Text(request,"key");
                    string? folder=Optional(request,"folder");
                    var (targetPath, siblings) = await ui.InvokeAsync(() =>
                    {
                        var foundTarget = ReferenceTarget(board, folder, key);
                        if (string.IsNullOrWhiteSpace(foundTarget)) return ((string?)null, new List<string>());
                        var list = (ReferenceItems(Board(board), folder) ?? [])
                            .Where(i => !string.IsNullOrWhiteSpace(i.Target) && (File.Exists(i.Target) || Directory.Exists(i.Target)))
                            .Select(i => i.Target)
                            .ToList();
                        return ((string?)foundTarget, list);
                    });
                    if (!string.IsNullOrWhiteSpace(targetPath))
                    {
                        await ui.InvokeAsync(() => QuickLookWindow.ShowFor(controller.Root, targetPath, siblings));
                    }
                    break;
                }
                case "card-fuse":{
                    string destBoardId=Text(request,"board"),sourceBoardId=Optional(request,"sourceBoard")??destBoardId;
                    string sourceKey=Text(request,"sourceKey"),targetKey=Text(request,"targetKey");
                    if(!sourceKey.StartsWith("card:",StringComparison.Ordinal)||!targetKey.StartsWith("card:",StringComparison.Ordinal))
                        throw new InvalidDataException("只能融合桌面小组件。");
                    await ui.InvokeAsync(()=>controller.Commit(state=>
                    {
                        var sb=state.Boards.Single(b=>b.Id==sourceBoardId);
                        var tb=state.Boards.Single(b=>b.Id==destBoardId);
                        DesktopCards.Fuse(state,sb,sourceKey[5..],tb,targetKey[5..]);
                    },"已将小组件融合为卡片组。"));
                    break;
                }
                case "card-stack-switch":{
                    string board=Text(request,"board"),cardId=Text(request,"cardId");
                    bool abs=request.TryGetProperty("absolute",out var a)&&a.ValueKind==JsonValueKind.True;
                    int delta=request.TryGetProperty("delta",out var d)?d.GetInt32():1;
                    await ui.InvokeAsync(()=>controller.Commit(state=>DesktopCards.SwitchStack(state.Boards.Single(b=>b.Id==board),cardId,delta,abs),"已切换卡片组内容。"));
                    break;
                }
                case "card-stack-unfuse":{
                    string board=Text(request,"board"),cardId=Text(request,"cardId");
                    await ui.InvokeAsync(()=>controller.Commit(state=>DesktopCards.UnfuseActive(state.Boards.Single(b=>b.Id==board),cardId),"已拆出当前小组件。"));
                    break;
                }
                case "card-stack-dissolve":{
                    string board=Text(request,"board"),cardId=Text(request,"cardId");
                    await ui.InvokeAsync(()=>controller.Commit(state=>DesktopCards.DissolveStack(state.Boards.Single(b=>b.Id==board),cardId),"已解散卡片组。"));
                    break;
                }
                case "remove-missing-reference":{
                    if(preview)throw new LayoutEditException("隔离预览不修改真实引用。");
                    string board=Text(request,"board"),key=Text(request,"key");
                    string? folder=Optional(request,"folder");
                    var target=await ui.InvokeAsync(()=>ReferenceTarget(board,folder,key));
                    if(target is null||!DesktopEnumerationGuard.IsMissingLocalReference(target))throw new LayoutEditException("当前无法确认此引用失效，请刷新后重试。");
                    await ui.InvokeAsync(()=>{
                        if(request.GetProperty("menuRevision").GetInt64()!=controller.State.Revision||ReferenceTarget(board,folder,key)!=target)
                            throw new LayoutEditException("布局已变化，请重试。");
                        if(!DesktopEnumerationGuard.IsMissingLocalReference(target))throw new LayoutEditException("当前无法确认此引用失效，请刷新后重试。");
                        controller.Commit(state=>ReferenceItems(state.Boards.Single(b=>b.Id==board),folder)!
                            .RemoveAll(item=>DesktopGridActions.ItemKey(item)==key),"已移除失效引用。");
                    });
                    break;
                }
                case "rename":{
                    if(preview)throw new LayoutEditException("性能预览不执行文件重命名。");
                    string board=Text(request,"board"),key=Text(request,"key");string name=Text(request,"name");
                    if(key.StartsWith("folder:",StringComparison.Ordinal))await Call("/composition-folder-rename",new{monitorId=board,revision=controller.State.Revision,folder=key[7..],name});
                    else{var renamed=await Call("/desktop-file-operation",new{monitorId=board,revision=controller.State.Revision,itemId=key[5..],action="rename",name});if(renamed.TryGetProperty("itemKey",out var returned)&&returned.ValueKind==JsonValueKind.String)key=returned.GetString()!;}
                    result=new{key};break;
                }
                case "card-manage":{
                    if(preview)throw new LayoutEditException("隔离预览不管理真实卡片包。");
                    string board=Text(request,"board"),kind=Text(request,"kind");
                    if(kind is "list" or "open-directory")result=await Call("/desktop-cards/manage",new{monitorId=board,kind});
                    else if(kind=="open-dependency")result=await Call("/desktop-cards/manage",new{monitorId=board,kind,type=Text(request,"type")});
                    else if(kind=="uninstall")result=await Call("/desktop-cards/manage",new{monitorId=board,kind,type=Text(request,"type"),fingerprint=Text(request,"fingerprint"),instances=request.GetProperty("instances").GetInt32(),revision=request.GetProperty("catalogRevision").GetInt64()});
                    else throw new InvalidDataException("未知卡片管理操作。");break;
                }
                case "page-add":{
                    string board=Text(request,"board");bool before=request.GetProperty("before").GetBoolean(),edge=request.TryGetProperty("edge",out var pageEdge)&&pageEdge.GetBoolean();
                    if(preview)await ui.InvokeAsync(()=>controller.Commit(state=>DesktopPages.Add(state.Boards.Single(b=>b.Id==board),before,edge),"已新建预览页。"));
                    else await Call("/desktop-page-action",new{monitorId=board,revision=controller.State.Revision,kind="add",before,edge});break;
                }
                case "page":{
                    string board=Text(request,"board"),page=Text(request,"page");
                    if(preview)await ui.InvokeAsync(()=>controller.Commit(state=>DesktopPages.Select(state.Boards.Single(b=>b.Id==board),page),"已切换预览页。"));
                    else await Call("/desktop-page-action",new{monitorId=board,revision=controller.State.Revision,kind="select",pageId=page});break;
                }
                case "context-menu":{
                    if(preview)throw new LayoutEditException("隔离预览不调用真实 Windows Shell 菜单。");
                    string board=Text(request,"board"),action=Text(request,"action"),requestId=Text(request,"requestId");
                    if(requestId.Length!=32||!requestId.All(Uri.IsHexDigit))throw new InvalidDataException("菜单会话无效。");
                    var ids=ContextItemIds(request);
                    string? recycleKey=Optional(request,"recycleDockKey");
                    if(recycleKey is not null){
                        if(string.IsNullOrEmpty(recycleKey)||ids.Length!=0||!string.IsNullOrEmpty(Optional(request,"folder"))||independentSystem is null||shell is null)throw new InvalidDataException("回收站菜单入口无效。");
                        if(action!="dismiss")await ui.InvokeAsync(()=>{shell.VerifyWindow(request.GetProperty("window").GetInt64());independentSystem.VerifyRecycleDrop(Text(request,"monitor"),recycleKey);});
                    }
                    Task<JsonElement> ContextCall(string route,object body){
                        object forwarded=DesktopFolderContext.Forward(body,request,ids.Length==0);
                        if(recycleKey is not null){
                            var scoped=JsonSerializer.SerializeToNode(forwarded)!.AsObject();
                            scoped["recycleDockKey"]=recycleKey;scoped["recycleMonitor"]=Text(request,"monitor");forwarded=scoped;
                        }
                        return Call(route,forwarded);
                    }
                    object OpenBody(bool full)=>ids.Length==0?(object)new{monitorId=board,requestId,fullFileMenu=full}:new{monitorId=board,requestId,fullFileMenu=full,itemIds=ids};
                    bool selectedFiles = ids.Length > 0 && ids.Length == request.GetProperty("keys").GetArrayLength() && recycleKey == null;
                    if(action.StartsWith(DesktopDeviceMenu.Prefix,StringComparison.Ordinal)){
                        await ContextCall("/menu-dismiss",new{monitorId=board,requestId});
                        if(!selectedFiles)throw new InvalidDataException("请重新选择文件。");
                        await ui.InvokeAsync(()=>SendDeviceFiles(requestId,action,board,Optional(request,"folder"),ids)).Task.Unwrap();
                        break;
                    }
                    if(action=="open"){
                        if(ids.Length==1&&!controller.Store.ReadOnly&&
                           await ui.InvokeAsync(()=>ReferenceTarget(board,Optional(request,"folder"),"item:"+ids[0])) is { } target&&
                           DesktopEnumerationGuard.IsMissingLocalReference(target)){
                            result=new{compact=Array.Empty<object>(),more=Array.Empty<object>(),missingReference=true,requestId};
                            break;
                        }
                        var data=await ContextCall("/desktop-context-open",OpenBody(false));
                        bool cancelled=data.TryGetProperty("cancelled",out var flag)&&flag.ValueKind==JsonValueKind.True;
                        var sendToDevice=selectedFiles&&!cancelled&&interconnectHost.ContextMenuEnabled
                            ? await ui.InvokeAsync(()=>OfferDeviceMenu(requestId,board,Optional(request,"folder"),ids)) : null;
                        result=new{compact=data.GetProperty("compact"),more=data.GetProperty("more"),optimizedFile=data.TryGetProperty("optimizedFile",out var optimized)&&optimized.ValueKind==JsonValueKind.True,cancelled,requestId,sendToDevice};
                    }else if(action is "prefetch" or "full"){
                        string route=action=="prefetch"?"/desktop-context-prefetch":"/desktop-context-open";
                        var data=await ContextCall(route,OpenBody(true));
                        result=new{compact=data.GetProperty("compact"),more=data.GetProperty("more"),requestId};
                    }else if(action=="items")result=await ContextCall("/desktop-context-items",new{monitorId=board,requestId,path=request.GetProperty("path")});
                    else if(action=="dismiss"){
                        if(selectedFiles)await ui.InvokeAsync(()=>deviceMenu.Dismiss(requestId));
                        result=await ContextCall("/menu-dismiss",new{monitorId=board,requestId});
                    }
                    else if(action=="invoke"){
                        try{result=await ContextCall("/desktop-context-invoke",ContextInvocation(board,requestId,request));}
                        finally{await ContextCall("/menu-dismiss",new{monitorId=board,requestId});}
                    }else if(action=="native-query"){
                        result=await ContextCall("/desktop-context-native-open",ids.Length==0?(object)new{monitorId=board,requestId,extended=request.TryGetProperty("extended",out var shift)&&shift.GetBoolean()}:new{monitorId=board,requestId,itemIds=ids,extended=request.TryGetProperty("extended",out var shifted)&&shifted.GetBoolean()});
                    }else if(action=="native-track"){
                        try{result=await ContextCall("/desktop-context-native-track",new{monitorId=board,requestId,x=request.GetProperty("x").GetInt32(),y=request.GetProperty("y").GetInt32(),cellX=request.GetProperty("cellX").GetInt32(),cellY=request.GetProperty("cellY").GetInt32()});}
                        finally{await ContextCall("/menu-dismiss",new{monitorId=board,requestId});}
                    }else if(action=="locate"){
                        try{result=await ContextCall("/desktop-context-locate",ids.Length==0?(object)new{monitorId=board,requestId}:new{monitorId=board,requestId,itemIds=ids});}
                        finally{await ContextCall("/menu-dismiss",new{monitorId=board,requestId});}
                    }else if(action=="native"){
                        try{await ContextCall("/desktop-context-native-open",OpenBody(true));
                            result=await ContextCall("/desktop-context-native-track",new{monitorId=board,requestId,x=request.GetProperty("x").GetInt32(),y=request.GetProperty("y").GetInt32(),cellX=request.GetProperty("cellX").GetInt32(),cellY=request.GetProperty("cellY").GetInt32()});}
                        finally{await ContextCall("/menu-dismiss",new{monitorId=board,requestId});}
                    }else throw new InvalidDataException("未知菜单操作。");
                    await CompleteDesktopStartPin(result);break;
                }
                case "desktop-action":{
                    string kind=Text(request,"kind");
                    if(kind=="interconnect"){if(!preview&&interconnectHost.ContextMenuEnabled)await ui.InvokeAsync(()=>interconnectHost.ShowSettings(controller));break;}
                    if(kind is "display" or "personalize"){
                        if(!preview){_ = await ui.InvokeAsync(()=>Board(Text(request,"board")).Id);Process.Start(new ProcessStartInfo(kind=="display"?"ms-settings:display":"ms-settings:personalization"){UseShellExecute=true})?.Dispose();}
                        break;
                    }
                    if(kind is not ("settings" or "feedback" or "refresh" or "exit"))throw new InvalidDataException();
                    if(!preview)await Call("/action",new{monitorId=Text(request,"board"),kind});break;
                }
                case "unplaced-action":{
                    string board=Text(request,"board"),key=Text(request,"key"),kind=Text(request,"kind");
                    if(kind is not ("restore" or "move-screen"))throw new InvalidDataException();
                    if(preview){if(kind!="restore")throw new LayoutEditException("隔离预览只恢复本页待放置项目。");
                        await ui.InvokeAsync(()=>controller.Commit(state=>{var b=state.Boards.Single(b=>b.Id==board);var old=b.Unplaced.GetValueOrDefault(key)??throw new LayoutEditException("待放置项目已变化。");var rect=DesktopGridActions.ReserveSpace(b,old.W,old.H);b.Unplaced.Remove(key);b.Grid!.Placements.Add(key,rect);},"待放置项目已恢复。"));
                    }else await Call("/grid-action",new{monitorId=board,revision=controller.State.Revision,kind=kind=="restore"?"restore-unplaced":"move-screen",tileId=key,boardId=kind=="restore"?board:Text(request,"destination")});break;
                }
                case "page-delete":{
                    string board=Text(request,"board"),page=Text(request,"page");
                    if(preview)await ui.InvokeAsync(()=>controller.Commit(state=>DesktopPages.Delete(state.Boards.Single(b=>b.Id==board),page),"预览空页已删除。"));
                    else await Call("/desktop-page-action",new{monitorId=board,revision=controller.State.Revision,kind="delete",pageId=page});break;
                }
                case "menu":case "clipboard":{
                    string board=Text(request,"board");
                    if(op=="clipboard"&&Text(request,"action")=="undo"&&await ui.InvokeAsync(()=>layoutUndo.Undo(controller,board)))break;
                    if(preview)break;
                    if(op=="clipboard"){
                        var selected=request.GetProperty("keys").EnumerateArray().Where(v=>v.GetString()!.StartsWith("item:",StringComparison.Ordinal)).Select(v=>v.GetString()![5..]).ToArray();
                        try{result=await Call("/desktop-clipboard-command",DesktopFolderContext.Forward(new{monitorId=board,action=Text(request,"action"),x=request.TryGetProperty("x",out var pasteX)?pasteX.GetInt32():(int?)null,y=request.TryGetProperty("y",out var pasteY)?pasteY.GetInt32():(int?)null,itemIds=selected},request,selected.Length==0));}
                        finally{if(selected.Length==0&&Optional(request,"folder") is not null)await Call("/menu-dismiss",DesktopFolderContext.Forward(new{monitorId=board},request));}
                    }
                    else{
                        string requestId=Guid.NewGuid().ToString("N");var selected=request.GetProperty("keys").EnumerateArray().Where(v=>v.GetString()!.StartsWith("item:",StringComparison.Ordinal)).Select(v=>v.GetString()![5..]).ToArray();
                        if(selected.Length==0)await Call("/desktop-context-native-open",new{monitorId=board,requestId,fullFileMenu=true});
                        else await Call("/desktop-context-native-open",new{monitorId=board,requestId,fullFileMenu=true,itemIds=selected});
                        result=await Call("/desktop-context-native-track",new{monitorId=board,requestId,x=request.GetProperty("x").GetInt32(),y=request.GetProperty("y").GetInt32()});
                    }break;
                }
                case "dock-pin-files":{
                    if(preview||independentSystem is null||shell is null)throw new LayoutEditException("隔离预览不会修改 Dock 固定项。");
                    await ui.InvokeAsync(()=>shell.VerifyWindow(request.GetProperty("window").GetInt64()));
                    var paths=request.GetProperty("paths").EnumerateArray().Take(101).Select(v=>v.GetString()??"").ToArray();
                    await independentSystem.PinDockFiles(Text(request,"monitor"),paths);
                    break;
                }
                case "dock-recycle":{
                    if(preview||independentSystem is null||shell is null)throw new LayoutEditException("隔离预览不回收真实文件。");
                    await ui.InvokeAsync(()=>{shell.VerifyWindow(request.GetProperty("window").GetInt64());independentSystem.VerifyRecycleDrop(Text(request,"monitor"),Text(request,"target"));});
                    var paths=DockRecycleDrop.Paths(request.GetProperty("paths").EnumerateArray().Select(v=>v.GetString()??""));
                    result=await (bridge??throw new InvalidOperationException()).NativeRecycleDrop(Text(request,"board"),request.GetProperty("revision").GetInt64(),paths,stop.Token);break;
                }
                case "shortcut-drop-validate":{
                    if(preview)throw new LayoutEditException("隔离预览不执行真实快捷方式拖放。");
                    var drag=request.TryGetProperty("drag",out _)?await ui.InvokeAsync(()=>Drag(request)):null;
                    result=await (bridge??throw new InvalidOperationException()).NativeAuthorizeShortcutDrop(
                        Text(request,"board"),request.GetProperty("window").GetInt64(),request.GetProperty("revision").GetInt64(),
                        Text(request,"target"),Optional(request,"folder"),Text(request,"targetPath"),
                        request.GetProperty("paths").EnumerateArray().Take(101).Select(v=>v.GetString()??"").ToArray(),drag,stop.Token);
                    break;
                }
                case "shell-drop-validate":{
                    if(preview)throw new LayoutEditException("隔离预览不执行应用拖放。");
                    var drag=request.TryGetProperty("drag",out _)?await ui.InvokeAsync(()=>Drag(request)):null;
                    result=await (bridge??throw new InvalidOperationException()).NativeAuthorizeShellFileDrop(
                        Text(request,"board"),request.GetProperty("window").GetInt64(),request.GetProperty("revision").GetInt64(),
                        Text(request,"target"),Optional(request,"folder"),Text(request,"targetPath"),
                        request.GetProperty("paths").EnumerateArray().Take(101).Select(v=>v.GetString()??"").ToArray(),drag,stop.Token);break;
                }
                case "physical-drop":{
                    if(preview)throw new LayoutEditException("性能预览不移动真实文件。");
                    if(request.TryGetProperty("preferredEffect",out var negotiated)){
                        var source=request.TryGetProperty("drag",out _)?await ui.InvokeAsync(()=>Drag(request)):null;
                        result=await (bridge??throw new InvalidOperationException()).NativeShellFolderDrop(
                            Text(request,"board"),request.GetProperty("window").GetInt64(),request.GetProperty("revision").GetInt64(),
                            Text(request,"scope"),Optional(request,"target"),Optional(request,"folder"),Text(request,"targetPath"),
                            request.GetProperty("paths").EnumerateArray().Take(101).Select(v=>v.GetString()??"").ToArray(),source,
                            negotiated.GetUInt32(),request.GetProperty("allowedEffects").GetInt32(),DesktopCreation.Position(request),stop.Token);break;
                    }
                    var drag=await ui.InvokeAsync(()=>Drag(request));
                    await Call("/desktop-group-drop",new{monitorId=Text(request,"board"),revision=drag.Revision,itemIds=drag.Keys.Select(k=>k.StartsWith("item:",StringComparison.Ordinal)?k[5..]:throw new InvalidDataException()).ToArray(),targetId=Text(request,"target")[5..],control=request.GetProperty("control").GetBoolean(),shift=request.GetProperty("shift").GetBoolean()});break;
                }
                case "import":{
                    if(preview)throw new LayoutEditException("性能预览不导入真实文件。");
                    string board=Text(request,"board");string? folder=Optional(request,"folder");var paths=request.GetProperty("paths").EnumerateArray().Select(v=>v.GetString()??"").ToArray();
                    if(paths.Length is <1 or >100)throw new InvalidDataException();
                    int allowed=request.GetProperty("allowedEffects").GetInt32();if(allowed is <1 or >3)throw new InvalidDataException();
                    bool control=request.GetProperty("control").GetBoolean(),shift=request.GetProperty("shift").GetBoolean();
                    if(folder is not null&&await ui.InvokeAsync(()=>WindowsBackedFolder(board,folder)))
                    {
                        var target=new WindowsFolderDropTarget(board,folder,control,shift,AllowedEffects:allowed);
                        result=await (bridge??throw new InvalidOperationException()).NativeWindowsFolderDrop(target,null,paths,stop.Token);
                        break;
                    }
                    if(folder is not null)
                    {
                        var target=new WindowsFolderDropTarget(board,folder,control,shift,AllowedEffects:allowed);
                        result=await (bridge??throw new InvalidOperationException()).NativeVirtualFolderDrop(target,null,paths,stop.Token);
                        break;
                    }
                    if(allowed==1&&!shift)control=true;else if(allowed==2&&!control)shift=true;
                    uint effect=folder is not null?1:ShellClipboardCommands.SelectionEffect(paths,Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory),control,shift);
                    if((allowed&effect)==0)throw new LayoutEditException("来源不允许此次复制或移动，原位置已保留。");
                    if(folder is not null)await Call("/grid-action",new{monitorId=board,revision=controller.State.Revision,kind="drop-files",folderId=folder,paths});
                    else await Call("/desktop-import-files",new{monitorId=board,paths,control,shift});result=new{effect};break;
                }
                case "expand-windows-folder":{
                    if(preview)throw new LayoutEditException("隔离预览不转换真实 Windows 文件夹。");
                    await Call("/grid-action",new{monitorId=Text(request,"board"),revision=request.GetProperty("menuRevision").GetInt64(),kind="expand-windows-folder",itemId=Text(request,"itemId"),sourceFolder=Optional(request,"sourceFolder")});break;
                }
                case "folder-action":{
                    string board=Text(request,"board"),kind=Text(request,"kind"),folder=Text(request,"folderId");
                    if(VirtualFolderDirectory.IsCommand("folder-action",kind)){
                        long revision=request.GetProperty("menuRevision").GetInt64();
                        if(preview)result=await VirtualFolderDirectoryCommand.Execute(controller,ui,board,folder,revision,kind=="folder-address-clear",()=>!disposed,stop.Token);
                        else result=await Call("/grid-action",new{monitorId=board,revision,kind,folderId=folder});
                        break;
                    }
                    if(kind=="restore-windows-folder"){
                        long revision=request.GetProperty("menuRevision").GetInt64();
                        if(preview)await ui.InvokeAsync(()=>controller.RestoreWindowsSmallFolder(revision,board,folder));
                        else await Call("/grid-action",new{monitorId=board,revision,kind,folderId=folder});
                        break;
                    }
                    if(preview)await ui.InvokeAsync(()=>controller.Commit(state=>{var b=state.Boards.Single(b=>b.Id==board);if(kind=="folder-count")DesktopGridActions.SetFolderCount(b,folder,request.GetProperty("show").GetBoolean());else if(kind=="folder-names")DesktopGridActions.SetFolderNameVisible(b,folder,request.GetProperty("show").GetBoolean());else if(kind=="dissolve"){result=NativeFolderDissolveMotionData.Virtual(b.Boxes.Single(box=>box.Id==folder),state.Revision+1);DesktopGridActions.Dissolve(b,folder);}else if(kind=="resize")DesktopGridActions.Resize(b,folder,request.GetProperty("columns").GetInt32(),request.GetProperty("rows").GetInt32(),Optional(request,"coverLayout"));else throw new InvalidDataException();},"预览文件夹已更新。"));
                    else if(kind is "folder-count" or "folder-names")await Call("/grid-action",new{monitorId=board,revision=controller.State.Revision,kind,folderId=folder,show=request.GetProperty("show").GetBoolean()});
                    else if(kind=="dissolve"){var dissolved=await Call("/grid-action",new{monitorId=board,revision=request.GetProperty("menuRevision").GetInt64(),kind,folderId=folder});result=dissolved;if(dissolved.TryGetProperty("warning",out var warning)&&warning.ValueKind==JsonValueKind.String)await Send(new{type="card-notice",title="Windows 文件夹",text=warning.GetString()});}
                    else if(kind=="resize")await Call("/grid-action",new{monitorId=board,revision=request.GetProperty("menuRevision").GetInt64(),kind,folderId=folder,columns=request.GetProperty("columns").GetInt32(),rows=request.GetProperty("rows").GetInt32(),coverLayout=Optional(request,"coverLayout")});
                    else throw new InvalidDataException();break;
                }
                case "desktop-create":{
                    string action=Text(request,"action");
                    if(action is not ("folder" or "text"))throw new InvalidDataException("未知的新建类型。");
                    if(!preview)try{result=await Call("/desktop-create-item",DesktopFolderContext.Forward(new{monitorId=Text(request,"board"),action,x=request.GetProperty("x").GetInt32(),y=request.GetProperty("y").GetInt32()},request));}
                    finally{if(Optional(request,"folder") is not null)await Call("/menu-dismiss",DesktopFolderContext.Forward(new{monitorId=Text(request,"board")},request));}
                    break;
                }
                case "new-folder":{
                    if(!preview)await Call("/grid-action",new{monitorId=Text(request,"board"),revision=controller.State.Revision,kind="new-folder",x=request.GetProperty("x").GetInt32(),y=request.GetProperty("y").GetInt32()});break;
                }
                case "card-action":{
                    string board=Text(request,"board"),kind=Text(request,"kind");
                    if(ToolType(kind)!=null){await ToolAction(board,kind,request);break;}
                    if(kind=="start-search"){result=await DesktopStartSearch(request);break;}
                    // A grip drag is anchored to the grid at pointer-down. Preserve
                    // that revision through dispatch even if an update races mouse-up.
                    long? resizeRevision=kind=="resize"&&request.TryGetProperty("menuRevision",out var gripRevision)
                        ?gripRevision.GetInt64():null;
                    string clockNotice="";
                    if(kind=="resize"&&request.GetProperty("columns").GetInt32()==2&&request.GetProperty("rows").GetInt32()==1){clockNotice=await ui.InvokeAsync(()=>{var card=DesktopCards.Require(Board(board),Text(request,"cardId"));return card.Type=="system.clock"&&(!card.Settings.TryGetProperty("fontSize",out var font)||!font.TryGetInt32(out int size)||size>56)?"「1 行 × 2 列」只放得下 56 号时间，已降到 56 号。":"";});}
                    if(kind.StartsWith("bili-",StringComparison.Ordinal)){
                        if(preview)throw new LayoutEditException("隔离预览不连接真实 B 站账号。");
                        await ui.InvokeAsync(()=>{var card=DesktopCards.Require(Board(board),Text(request,"cardId"));if(card.Type!="system.bilibili"||!visible.Contains(board)||Board(board).Grid?.Placements.ContainsKey(DesktopCards.Key(card))!=true)throw new InvalidDataException("动态卡片当前不可见。");});
                        if(kind is "bili-open" or "bili-profile"){
                            string uri=kind=="bili-profile"?bilibili.OpenProfile():bilibili.Open(Text(request,"view"),request.GetProperty("index").GetInt32(),Text(request,"rowId"));if(uri.Length==0)throw new InvalidDataException("这条内容暂时没有可打开的地址。");
                            await ui.InvokeAsync(()=>Process.Start(new ProcessStartInfo(uri){UseShellExecute=true})?.Dispose());
                        }else if(kind=="bili-logout"){
                            if(!request.TryGetProperty("confirmed",out var confirmed)||confirmed.ValueKind!=JsonValueKind.True)
                                throw new LayoutEditException("请在确认面板中确认退出 B 站账号。");
                            await bilibili.Action(kind,stop.Token);
                        }else await bilibili.Action(kind,stop.Token);break;
                    }
                    if(IsEncoDeckAction(kind)){
                        if(preview)throw new LayoutEditException("隔离预览不连接外部耳机应用。");
                        await ui.InvokeAsync(()=>{var card=DesktopCards.Require(Board(board),Text(request,"cardId"));if(card.Type!="system.encodeck"||!visible.Contains(board)||Board(board).Grid?.Placements.ContainsKey(DesktopCards.Key(card))!=true)throw new InvalidDataException("耳机卡片当前不可见。");});
                        if(kind is "encodeck-volume" or "encodeck-mute"){
                            if(independentSystem is null)throw new InvalidOperationException("音频服务尚未就绪。");
                            await independentSystem.EncoAudioAction(kind,encodeck.Latest,Text(request,"deviceId"),request.TryGetProperty("value",out var volume)?volume.GetDouble():0);break;
                        }
                        if(kind=="encodeck-location"){
                            var saved=encodeckApp.PickerPath();
                            string? executable=await ui.InvokeAsync(()=>{
                                var picker=new Microsoft.Win32.OpenFileDialog{Title="指定 EncoDeck 安装位置",Filter="EncoDeck 程序|EncoDeck.exe",CheckFileExists=true,Multiselect=false};
                                if(saved is not null){picker.InitialDirectory=Path.GetDirectoryName(saved)!;picker.FileName=Path.GetFileName(saved);}
                                return picker.ShowDialog()==true?picker.FileName:null;
                            });
                            if(executable is not null){
                                encodeckApp.Configure(executable);
                                encodeck.SelectionChanged();
                                await Send(new{type="card-notice",title="EncoDeck",text="已保存安装位置。程序未运行时，点击卡片即可启动并连接。"});
                            }
                            break;
                        }
                        if(kind is "encodeck-restart" or "encodeck-open"){
                            string encoResult=await encodeckApp.Perform(kind=="encodeck-restart",stop.Token);
                            await Send(new{type="card-notice",title="EncoDeck",text=encoResult});
                            encodeck.Retry();break;
                        }
                        if(kind is "encodeck-connect" or "encodeck-refresh"){
                            // Both are explicit user actions. Never launch on visibility, snapshots or reconnect events.
                            if(!encodeck.IsProgramRunning || !await encodeck.SendActionAsync("refresh",null,stop.Token)){
                                string connectionNotice=await encodeckApp.StartForConnection(stop.Token);
                                encodeck.Retry();
                                await Send(new{type="card-notice",title="EncoDeck",text=connectionNotice});
                            }
                            break;
                        }
                        int choice=request.GetProperty("index").GetInt32();
                        string action=kind=="encodeck-mode"?"setNoiseMode":"setNoiseOption";
                        if(!await encodeck.SendActionAsync(action,choice,stop.Token))_ = Send(new{type="card-notice",title="耳机卡片",text="操作未完成；请确认 EncoDeck 已连接耳机后重试。"});
                        break;
                    }
                    if(kind.StartsWith("weibo-",StringComparison.Ordinal)){
                        if(preview)throw new LayoutEditException("隔离预览不读取实时热搜或打开浏览器。");
                        await ui.InvokeAsync(()=>{var card=DesktopCards.Require(Board(board),Text(request,"cardId"));bool shown=visible.Contains(board)&&Board(board).Grid?.Placements.ContainsKey(DesktopCards.Key(card))==true||recoveryVisible&&recoveryBoard==board&&recoveryCardIds.Contains(DesktopCards.Key(card));if(card.Type!="system.weibo"||!shown)throw new InvalidDataException("热搜卡片当前不可见。");
                            if(kind=="weibo-refresh")_=Send(new{type="card-notice",title="微博热搜",text=weibo.Refresh()});
                            else if(kind is "weibo-open" or "weibo-more"){var url=kind=="weibo-more"?"https://s.weibo.com/top/summary?cate=realtimehot":weibo.Open(Text(request,"entryId"));Process.Start(new ProcessStartInfo(url){UseShellExecute=true})?.Dispose();}
                            else throw new InvalidDataException();});break;
                    }
                    if(kind is "image-copy" or "image-clear" or "image-save" or "weather-refresh" or "weather-city" or "weather-info"){
                        if(preview)throw new LayoutEditException("隔离预览不读取剪贴板或联网。");
                        await ui.InvokeAsync(()=>{var card=DesktopCards.Require(Board(board),Text(request,"cardId"));if(!visible.Contains(board)||Board(board).Grid?.Placements.ContainsKey(DesktopCards.Key(card))!=true)throw new LayoutEditException("卡片当前不可见。");
                            if(kind.StartsWith("image-",StringComparison.Ordinal)){if(card.Type!="system.clipboard-image")throw new InvalidDataException();if(kind=="image-save")ui.BeginInvoke(new Action(async()=>{try{await clipboardImage.Save();}catch(Exception ex){MessageBox.Show(ex.Message,"图片剪贴板");}}));else{bool copied=clipboardImage.Action(kind);if(kind=="image-copy"&&copied)_=Send(new{type="card-notice",title="图片剪贴板",text="已复制图片"});}}
                            else{if(card.Type is not ("system.weather" or "system.time-weather"))throw new InvalidDataException();if(kind=="weather-refresh")_=Send(new{type="card-notice",title="天气",text=weather.Refresh(card)});else if(kind=="weather-city")ui.BeginInvoke(new Action(()=>weather.Choose(controller,board,card.Id)));else ui.BeginInvoke(new Action(()=>weather.ShowInformation(card,controller.Root)));}});break;
                    }
                    if(kind.StartsWith("handoff-",StringComparison.Ordinal)){
                        if(preview)throw new LayoutEditException("隔离预览不编辑真实交接数据或剪贴板。");
                        string handoffId=Text(request,"cardId");await ui.InvokeAsync(()=>{var card=DesktopCards.Require(Board(board),handoffId);if(card.Type!="system.handoff"||!visible.Contains(board)||Board(board).Grid?.Placements.ContainsKey(DesktopCards.Key(card))!=true)throw new InvalidDataException("交接卡片当前不可见。");});
                        if(kind=="handoff-edit"){
                            await ui.InvokeAsync(()=>{
                                var owner=windows.GetValueOrDefault(board);if(owner.Window==0)throw new InvalidDataException("交接卡片宿主已关闭。");
                                NativeRegion.Verify(owner.Window,controller.Root);
                                return handoff.Show(board,handoffId,new NativeHandoffInputHost.Origin(new IntPtr(owner.Window)));
                            }).Task.Unwrap();
                        }
                        else if(kind=="handoff-attach"){
                            if(!request.TryGetProperty("allowedEffects",out var effects)||(effects.GetInt32()&1)==0)throw new InvalidDataException("交接附件仅接受复制引用。");
                            var paths=request.GetProperty("paths");if(paths.ValueKind!=JsonValueKind.Array||paths.GetArrayLength() is 0 or >100)throw new InvalidDataException("一次最多拖入 100 个文件。");
                            string[] files=paths.EnumerateArray().Select(value=>value.GetString()??throw new InvalidDataException()).ToArray();
                            await ui.InvokeAsync(()=>handoff.AppendFiles(board,handoffId,files)).Task.Unwrap();result=new{effect=1};
                        }
                        else if(kind is "handoff-copy" or "handoff-text"){string notice=await ui.InvokeAsync(()=>handoff.Copy(board,handoffId,kind=="handoff-text")).Task.Unwrap();await Send(new{type="card-notice",title="文本交接台",text=notice});}
                        else throw new InvalidDataException();break;
                    }
                    if(kind.StartsWith("media-",StringComparison.Ordinal)){
                        if(preview||independentSystem is null)throw new LayoutEditException("媒体服务尚未就绪。");
                        await ui.InvokeAsync(()=>{var card=DesktopCards.Require(Board(board),Text(request,"cardId"));if(card.Type!="system.media"||!visible.Contains(board)||Board(board).Grid?.Placements.ContainsKey(DesktopCards.Key(card))!=true)throw new InvalidDataException("音乐卡片当前不可见。");});
                        var (sessionId,trackId)=MediaCommandIdentity(kind,request);
                        await independentSystem.MediaCardAction(kind,sessionId,trackId,request.TryGetProperty("positionMs",out var mediaPosition)?mediaPosition.GetDouble():0);break;
                    }
                    if(kind.StartsWith("honor-",StringComparison.Ordinal)){
                        HonorPcManager.RequireSignedIn();
                        if(preview)throw new LayoutEditException("隔离预览不读取或启动荣耀服务。");
                        string honorCardId=Text(request,"cardId");await ui.InvokeAsync(()=>{var card=DesktopCards.Require(Board(board),honorCardId);if(card.Type!="system.honor-service"||!visible.Contains(board)||Board(board).Grid?.Placements.ContainsKey(DesktopCards.Key(card))!=true)throw new InvalidDataException("卡片当前不可见。");});
                        int index=request.TryGetProperty("index",out var choice)?choice.GetInt32():0;
                        if(kind=="honor-refresh")honorServices.Refresh();
                        else if(kind is "honor-hide" or "honor-restore")await ui.InvokeAsync(()=>NativeHonorServices.Hide(controller,board,honorCardId,index,kind=="honor-restore"));
                        else if(kind=="honor-open"){string notice=await Task.Run(()=>NativeHonorServices.Launch(index),stop.Token);await Send(new{type="card-notice",title="荣耀服务",text=notice});}
                        else throw new InvalidDataException();break;
                    }
                    if(kind.StartsWith("todo-",StringComparison.Ordinal)){
                        await ui.InvokeAsync(()=>{string id=Text(request,"cardId");
                            if(kind=="todo-toggle")todos.Toggle(controller,board,id,Text(request,"itemId"),request.GetProperty("done").GetBoolean());
                            else if(kind=="todo-clear")todos.Clear(controller,board,id);
                            else if(kind=="todo-undo")todos.Undo(controller,board,id);
                            else if(kind is "todo-add" or "todo-edit" or "todo-completed")todos.Show(controller,board,id,kind=="todo-completed",Optional(request,"itemId")??"",Optional(request,"date")??"");
                            else throw new InvalidDataException();});break;
                    }
                    if(kind=="memory-clean"){
                        if(preview)throw new LayoutEditException("隔离预览不执行内存清理。");
                        if(!MemoryServiceClient.Installed()){
                            await Send(new{type="card-notice",title="内存清理",text="后台内存服务未启动，请打开「设置 → 省电 → 内存治理与调度」点击「安装并启动」"});
                            break;
                        }
                        controller.Log("pure_natural_clean_requested",new{trigger="desktop-card"});
                        var outcome=await Task.Run(()=>PureNaturalScheduler.CleanNow((name,value)=>controller.Log(name,value)),stop.Token);
                        await Send(new{type="card-notice",title="内存清理",text=outcome?.Summary??"清理未完成，请稍后重试"});
                        break;
                    }
                    if(kind=="transfer"){if(preview)throw new LayoutEditException("预览不转移真实卡片。");await Call("/grid-action",new{monitorId=board,revision=controller.State.Revision,kind="move-screen",tileId="card:"+Text(request,"cardId"),boardId=Text(request,"destination")});break;}
                    if(preview){
                        if(kind is "cleanup" or "shortcut")throw new LayoutEditException("隔离性能预览不启动外部程序。");
                        string? addedCardId=null;
                        await ui.InvokeAsync(()=>controller.Commit(state=>{var b=state.Boards.Single(b=>b.Id==board);
                            if(resizeRevision.HasValue&&resizeRevision.Value!=state.Revision)throw new LayoutEditException("桌面已更新，请重试。");
                            if(kind=="create"){var card=DesktopCards.Add(state,b,catalog,Text(request,"type"),request.GetProperty("columns").GetInt32(),request.GetProperty("rows").GetInt32(),request.GetProperty("settings"));DesktopCreation.TryPlace(b,DesktopCards.Key(card),DesktopCreation.Position(request));addedCardId=card.Id;}
                            else if(kind=="remove")DesktopCards.Remove(b,Text(request,"cardId"));
                            else if(kind=="configure")DesktopCards.Configure(b,Text(request,"cardId"),request.GetProperty("settings"));
                            else if(kind=="resize")DesktopCards.Resize(b,catalog,Text(request,"cardId"),request.GetProperty("columns").GetInt32(),request.GetProperty("rows").GetInt32());
                            else throw new InvalidDataException();},"预览卡片已更新。"));if(addedCardId is not null)result=new{ok=true,id=addedCardId,revision=controller.State.Revision};if(clockNotice.Length>0)await Send(new{type="card-notice",title="时钟",text=clockNotice});break;
                    }
                    string path=kind=="cleanup"?"/desktop-card-cleanup":kind=="shortcut"?"/desktop-card-shortcut":"/desktop-card-action";
                    var payload=request.Deserialize<Dictionary<string,JsonElement>>()!;payload["monitorId"]=JsonSerializer.SerializeToElement(board);if(request.TryGetProperty("cardId",out var cardId))payload["id"]=cardId;payload["revision"]=JsonSerializer.SerializeToElement(resizeRevision??controller.State.Revision);
                    if(kind=="create"&&DesktopCreation.Position(request) is { } position){
                        bool fits=await ui.InvokeAsync(()=>Board(board).Grid is {} grid&&DesktopGridActions.CanFit(grid,new GridRect(position.X,position.Y,request.GetProperty("columns").GetInt32(),request.GetProperty("rows").GetInt32())));
                        if(!fits){payload.Remove("x");payload.Remove("y");}
                    }
                    if(kind=="remove"&&recorder?.Recording==true)await ui.InvokeAsync(()=>{
                        var target=DesktopCards.Require(Board(board),Text(request,"cardId"));
                        if(target.Type=="system.recorder"&&!controller.Store.ReadOnly&&!controller.FilesBusy&&
                           controller.State.Revision==beforeRevision&&!HasTool(controller.State,target.Type,target.Id))StopRemovedRecorder();
                    });
                    string? removedHandoff=kind=="remove"?await ui.InvokeAsync(()=>{var old=DesktopCards.Require(Board(board),Text(request,"cardId"));return old.Type=="system.handoff"?old.Id:null;}):null;
                    result=await Call(path,payload);if(removedHandoff is not null)await ui.InvokeAsync(()=>handoff.Removed(removedHandoff));if(clockNotice.Length>0)await Send(new{type="card-notice",title="时钟",text=clockNotice});break;
                }
                default:throw new InvalidDataException("不支持的原生桌面操作。");
            }
            // Grid editing returns its own draft projection. Publish the full
            // desktop only when committed state changed or a caller requested it.
            object? snapshot=op!="context-menu"&&(op is "snapshot" or "register"||controller.State.Revision!=beforeRevision)?await ui.InvokeAsync(Snapshot):null;
            if(folderOrdering is null)return new{id,ok=true,result,snapshot};
            return new{id,ok=true,result,snapshot,folderMotion=folderOrdering.FinishReply()};
        }catch(Exception error)when(error is not OutOfMemoryException){
            bool background=op is "topdrop-native" or "handoff-info" or "file-info" or "flyout-adjust" or "register" or "icons" or "popup-icons" or "shell-icons" or "dock-media-artwork"||op=="context-menu"&&Optional(request,"action") is not ("invoke" or "native" or "locate");
            controller.Log("composition_operation_error",new{op,error=error.Message});
            // Background reads/cancelled menus do not invalidate layout or own
            // a modal error. Their callbacks decide whether the UI is current.
            var snapshot=background||op=="open"?null:await ui.InvokeAsync(Snapshot);
            if(folderOrdering is null)return new{id,ok=false,error=error.Message,background,snapshot};
            _=folderOrdering.FinishReply();return new{id,ok=false,error=error.Message,background,snapshot,folderMotion=false};
        }
    }
    internal static bool IsEncoDeckAction(string? kind)=>kind is "encodeck-volume" or "encodeck-mute" or "encodeck-connect" or "encodeck-refresh" or "encodeck-mode" or "encodeck-level" or "encodeck-location" or "encodeck-restart" or "encodeck-open";
    internal static bool IsDeferredCardAction(string? operation,string? kind)=>operation=="card-action"&&(kind is "memory-clean" or "start-search" or "handoff-edit" or "handoff-copy" or "handoff-text" or "handoff-attach"||ToolType(kind)!=null||IsEncoDeckAction(kind)||kind?.StartsWith("bili-",StringComparison.Ordinal)==true);
    private static bool FollowsFolderMutation(string? operation,string? action)=>operation is
        "grid-settings" or "desktop-sort" or "folder-sort" or "recovery-action" or
        "prepareOutbound" or "finishOutbound" or "drag-page" or "move" or "moveAuto" or
        "reorder" or "remove-missing-reference" or "rename" or "page-add" or "page" or
        "page-delete" or "unplaced-action" or "clipboard" or "menu" or "dock-recycle" or
        "physical-drop" or "import" or "expand-windows-folder" or "folder-action" or
        "desktop-create" or "new-folder" or "card-action"||
        operation=="card-manage"&&action=="uninstall"||
        operation=="context-menu"&&action is "invoke" or "native" or "native-track" or "locate";
    private async Task Serve()
    {
        var menuWork=new List<Task>();var commandWork=new List<Task>();bool completedPreview=false;
        Task? openWork=null,folderWork=null;
        async Task ReplyOperation(JsonElement request){
            bool ordered=NativeCardReplyOrdering.Applies(Optional(request,"op"),Optional(request,"kind"));
            if(ordered)cardReplies.Enter();
            using var folderOrdering=NativeCardReplyOrdering.BoundedFolder(Optional(request,"op"),Optional(request,"kind"))
                ?cardReplies.EnterFolder(Optional(request,"board")??"",Optional(request,"folderId")??"",controller.State,()=>{try{if(!disposed&&!ui.HasShutdownStarted)_=ui.BeginInvoke(new Action(QueueSnapshot));}catch(InvalidOperationException){}}):null;
            try{await Send(await ExecuteCore(request,folderOrdering));}
            catch(Exception error)when(error is not OutOfMemoryException){if(!disposed&&!stop.IsCancellationRequested)controller.Log("composition_operation_reply_error",new{op=Optional(request,"op"),error=error.Message});}
            finally{if(ordered&&cardReplies.Exit()&&!disposed&&!ui.HasShutdownStarted)_=ui.BeginInvoke(new Action(QueueSnapshot));}
        }
        async Task ReplyAfterCommands(JsonElement request,Task[] pending){await Task.WhenAll(pending);await ReplyOperation(request);}
        async Task ReplyFolderAfterCommands(JsonElement request,Task[] pending){await Task.Yield();await ReplyAfterCommands(request,pending);}
        try{
            using var startup=CancellationTokenSource.CreateLinkedTokenSource(stop.Token);startup.CancelAfter(TimeSpan.FromSeconds(30));
            await pipe.WaitForConnectionAsync(startup.Token);
            if(child is null||!GetNamedPipeClientProcessId(pipe.SafePipeHandle.DangerousGetHandle(),out uint peer)||peer!=child.Id)throw new InvalidDataException("原生通信进程不匹配。");
            controller.Boot?.Mark("rendererConnected");
            connected=true;await Send(new{type="initial",snapshot=await ui.InvokeAsync(Snapshot)});
            controller.Boot?.Mark("initialSent");
            if(NativeSystemDeployment.Selected(controller.Root) is {} deployment){
                // Keep the renderer transport serving while readiness callbacks
                // arrive. Waiting here would deadlock shell-ready behind Start.
                _=StartIndependent(deployment);
            }
            while(!stop.IsCancellationRequested){
                byte[] h=new byte[4];await pipe.ReadExactlyAsync(h,stop.Token);int length=BinaryPrimitives.ReadInt32LittleEndian(h);if(length is <2 or >MaxPacket)throw new InvalidDataException();
                JsonElement request;
                using(var frame=new NativeFrame(length)){
                    await pipe.ReadExactlyAsync(frame.Data,stop.Token);
                    using var document=JsonDocument.Parse(frame.Data);
                    request=document.RootElement.Clone();
                }
                menuWork.RemoveAll(task=>task.IsCompleted);commandWork.RemoveAll(task=>task.IsCompleted);
                string? operation=Optional(request,"op"),action=Optional(request,"action");
                if(operation=="open"){
                    // A Shell handler can wait for an unavailable folder or
                    // another process. Keep the renderer's pipe serviceable.
                    if(openWork is {IsCompleted:false})
                        await Send(new{id=request.GetProperty("id").GetInt64(),ok=false,error="上一个打开操作仍在进行，请稍候再试。"});
                    else openWork=ReplyOperation(request);
                    continue;
                }
                bool folderTransfer=operation=="import"&&Optional(request,"folder") is not null||
                    operation=="move"&&(Optional(request,"destinationFolder") is not null||
                        request.TryGetProperty("drag",out var drag)&&drag.ValueKind==JsonValueKind.Object&&Optional(drag,"folder") is not null);
                bool folderDirectory=VirtualFolderDirectory.IsCommand(operation,Optional(request,"kind"));
                bool folderDissolve=NativeCardReplyOrdering.BoundedFolder(operation,Optional(request,"kind"));
                bool afterFolder=folderWork is {IsCompleted:false}&&FollowsFolderMutation(operation,operation=="card-manage"?Optional(request,"kind"):action);
                if(folderDirectory||folderDissolve||afterFolder||folderTransfer||IsDeferredCardAction(operation,Optional(request,"kind"))||operation is "topdrop-native" or "handoff-info" or "file-info" or "desktop-sort" or "desktop-organize" or "flyout-adjust" or "physical-drop" or "dock-recycle" or "dock-pin-files" or "dock-media-artwork" or "dock-media-action" or "stage-window-activate"||operation=="context-menu"&&action!="dismiss"||operation is "clipboard" or "finishOutbound"&&commandWork.Count>0){
                    // Keep reading the pipe while Shell queries or a wizard are
                    // awaited. Otherwise Dismiss sits behind the query it must
                    // cancel, and every subsequent right click pays that delay.
                    // Journal completion is cleanup, not a new optional job.
                    // Under backpressure it waits rather than losing the lease.
                    if(menuWork.Count>=16&&operation=="finishOutbound")await ReplyAfterCommands(request,commandWork.ToArray());
                    else if(menuWork.Count>=16)await Send(new{id=request.GetProperty("id").GetInt64(),ok=false,background=operation=="dock-media-artwork"||operation=="context-menu"&&action!="locate",error=folderTransfer||operation is "physical-drop" or "dock-recycle"?"正在完成之前的文件操作，请完成后重试。":"菜单请求过多，请关闭当前菜单后重试。"});
                    else{
                        // File drops and their drag-journal completion stay in
                        // command order while icons/panel replies keep flowing.
                        // Ctrl+Z must also follow a preceding file move/delete.
                        var reply=folderDirectory||folderDissolve||afterFolder?ReplyFolderAfterCommands(request,commandWork.ToArray()):folderTransfer||operation is "clipboard" or "physical-drop" or "dock-recycle" or "finishOutbound"?ReplyAfterCommands(request,commandWork.ToArray()):ReplyOperation(request);
                        menuWork.Add(reply);if(folderDirectory||folderDissolve||afterFolder||folderTransfer||operation is "clipboard" or "desktop-sort" or "desktop-organize" or "physical-drop" or "dock-recycle" or "finishOutbound"||action is "invoke" or "native" or "native-track" or "locate")commandWork.Add(reply);
                        if(folderDirectory||folderDissolve||afterFolder)folderWork=reply;
                    }
                }else await ReplyOperation(request);
            }
        }catch(EndOfStreamException)when(preview&&previewBenchmarkComplete&&child is not null){
            try{await child.WaitForExitAsync(stop.Token).WaitAsync(TimeSpan.FromSeconds(2));completedPreview=child.ExitCode==0;}catch(Exception e)when(e is not OutOfMemoryException){Record("runtime-end",new{error=e.Message});}
        }catch(Exception e)when(e is not OutOfMemoryException){if(!disposed)Record("runtime-end",new{error=e.Message});}
        finally
        {
            connected=false;
            if(!disposed)
            {
                controller.Log("composition_transport_ended",new{backendPid=Environment.ProcessId,rendererPid=child?.Id,rendererExited=child?.HasExited,rendererExitCode=child is {HasExited:true}?child.ExitCode:(int?)null});
                EndRendererSession(completedPreview?0:1);
            }
        }
    }
    private void EndRendererSession(int exitCode)
    {
        if(ui.HasShutdownStarted)return;
        if(!ui.CheckAccess()){
            ui.BeginInvoke(new Action(()=>EndRendererSession(exitCode)));
            return;
        }
        if(disposed||rendererSessionEnded||Application.Current is not { } application)return;
        rendererSessionEnded=true;
        stop.Cancel();
        peripherals?.Dispose();
        independentSystem?.Dispose();
        bridge?.Dispose();
        application.Shutdown(exitCode);
    }
    private PeripheralEvents? peripherals;
    private async Task StartIndependent(NativeSystemDeployment deployment)
    {
        try{independentSystem=await NativeSystemUiSession.Start(controller,deployment,shell??throw new InvalidOperationException(),popups??throw new InvalidOperationException(),aiWebPopups??throw new InvalidOperationException(),child!.Id,ui,async action=>{await Call("/community-menu",new{kind=action});},Send,controller.Log,stop.Token,entranceAccess);if(disposed||stop.IsCancellationRequested)independentSystem.Dispose();else{entrance?.Complete(true);
            if(!preview)await ui.InvokeAsync(()=>{
                if(disposed||stop.IsCancellationRequested)return;
                independentSystem.StartAdministratorAccess(controller, entranceAccess is not null);
                ReplayRecordingNotice();
                peripherals=PeripheralEvents.Attach(bridge?.BroadcastSource,Send);
                controller.Log("peripheral_subscription",new{attached=peripherals!=null,disk=peripherals?.DiskRegistered==true,power=peripherals?.PowerRegistered==true});
            });
            independentSystem.MediaCardChanged=value=>{if(connected&&!disposed)_=Send(new{type="media-data",data=value});};independentSystem.EncoAudioChanged=value=>{if(connected&&!disposed)_=Send(new{type="encodeck-audio-data",data=value});};QueueSnapshot();}}
        catch(Exception error)when(error is not OutOfMemoryException){if(!disposed&&!stop.IsCancellationRequested){StartupFailure=error;entrance?.Complete(false);controller.Log("independent_native_start_failed",new{error=error.ToString()});EndRendererSession(1);}}
    }
    public static bool Selected(string root)
    {
        if(InstalledDesktop.IsCurrent(root))return true;
        string path=Path.Combine(root,"app.current.json");if(!File.Exists(path))return false;
        using var value=JsonDocument.Parse(File.ReadAllBytes(path));
        return value.RootElement.TryGetProperty("desktopRenderer",out var renderer)&&renderer.GetString()=="composition";
    }
    public static CompositionDesktopRuntime Start(AppController controller,DesktopBridge bridge,bool logon=false)
    {
        string root=controller.Root;
        if(!InstalledDesktop.IsCurrent(root)&&(!File.Exists(Path.Combine(root,".git","HEAD"))||File.ReadAllText(Path.Combine(root,".git","HEAD")).Trim()!="ref: refs/heads/main"))throw new InvalidOperationException("正式原生桌面仅从主目录 main 加载。");
        NativeHostSelection.RequireNativePopupSupport(root);
        controller.Boot?.Mark("deploymentVerified");
        var runtime=new CompositionDesktopRuntime(controller,bridge,Path.Combine(root,"runtime/desktop/composition"),false);
        try
        {
            controller.Boot?.Mark("runtime");
            // Manual entry must not cover Windows consent. Logon has no cover
            // and keeps the existing post-handoff, nonblocking startup policy.
            if(!logon && Environment.UserInteractive && !controller.Store.ReadOnly &&
               InstalledDesktop.IsCurrent(root) &&
               NativeSystemDeployment.Selected(root) is { Installed:true, Continuous:true } deployment)
            {
                runtime.entranceAccess=new(deployment,controller.Log);
                _=runtime.AuthorizeThenLaunch(deployment,runtime.entranceAccess);
            }
            else runtime.LaunchWithTransition(logon);
            return runtime;
        }
        catch { runtime.Dispose(); throw; }
    }
    private async Task AuthorizeThenLaunch(NativeSystemDeployment deployment,ElevatedWindowActions access)
    {
        try
        {
            controller.Boot?.Mark("authorizationStart");
            await NativeSystemUiSession.RequestStartupAccess(controller,deployment,access,stop.Token).ConfigureAwait(false);
            if(stop.IsCancellationRequested||ui.HasShutdownStarted)return;
            await ui.InvokeAsync(()=>
            {
                if(disposed||stop.IsCancellationRequested)return;
                controller.Boot?.Mark("authorizationEnd");
                LaunchWithTransition(false);
            });
        }
        catch(Exception error) when(error is not OutOfMemoryException)
        {
            if(stop.IsCancellationRequested||ui.HasShutdownStarted)return;
            StartupFailure=error;
            EndRendererSession(1);
        }
    }
    private void LaunchWithTransition(bool logon)
    {
        entrance=InstalledDesktopTransition.Start(controller,logon);
        Launch(0);
    }
    private void Launch(int cycles,bool popupBenchmark=false)
    {
        string exe=CompositionRendererIdentity.Resolve();var start=new ProcessStartInfo(exe){UseShellExecute=false,WorkingDirectory=AppContext.BaseDirectory};
        if(!preview && InstalledDesktop.IsCurrent(controller.Root))NativeSystemDeployment.Selected(controller.Root)?.ConfigureMotion(start);
        long created;
        using(var parent=Process.GetCurrentProcess())created=parent.StartTime.ToFileTimeUtc();
        if(controller.Boot is {} boot)boot.ProcessCreatedFileTimeUtc=created;
        foreach(string arg in new[]{"--pipe",pipeName,"--parent",Environment.ProcessId.ToString(),"--parent-created",created.ToString(),"--cycles",(popupBenchmark?0:cycles).ToString(),"--popup-cycles",(popupBenchmark?cycles:0).ToString()})start.ArgumentList.Add(arg);
        start.ArgumentList.Add("--interconnect-topdrop");
        controller.Boot?.Mark("rendererPrepared");
        child=Process.Start(start)??throw new IOException("原生桌面宿主未启动。");
        if(!preview){identity=new(controller.Root,child,exe);bridge?.NativeRendererStarted(child.Id);}
        var renderer=child;
        renderer.Exited+=(_,_)=>ui.BeginInvoke(new Action(() =>
        {
            if(disposed||rendererSessionEnded)return;
            controller.Log("composition_renderer_exited",new{rendererPid=renderer.Id,exitCode=renderer.ExitCode});
            EndRendererSession(renderer.ExitCode);
        }));
        renderer.EnableRaisingEvents=true;
        controller.Boot?.Mark("rendererStarted");
        Record("session",new{backendPid=Environment.ProcessId,rendererPid=child.Id,renderer=exe,preview,desktopTakeover=!preview});_=Serve();
    }
    public static int Preview(string root,string directory,int cycles,bool popupBenchmark=false)
    {
        directory=Path.GetFullPath(directory);root=Path.GetFullPath(root);
        if(!File.Exists(Path.Combine(root,".git"))||!directory.StartsWith(Path.GetFullPath(Path.Combine(root,"artifacts","native-desktop-trial"))+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase)||Directory.Exists(directory))throw new InvalidOperationException("请使用工作树内新的隔离预览目录。");
        if(cycles!=0&&cycles is <2 or >100)throw new ArgumentException("开合次数无效。");
        var app=new Application{ShutdownMode=ShutdownMode.OnExplicitShutdown};
        using(var seed=new NativeDesktopTrial(root,directory,"Composition components preview",40)){}
        var controller=new AppController(directory);var catalog=DesktopCardCatalog.Load(Path.Combine(AppContext.BaseDirectory,"desktop-widget/card-catalog.json"));
        controller.Commit(state=>{foreach(var board in state.Boards){DesktopPages.Initialize(state,board,new AccessoryProjection(14,76,96,96,1,12,7),true);foreach(var type in catalog.Types){var size=type.Sizes[0];DesktopCards.Add(state,board,catalog,type.Type,size.Columns,size.Rows,JsonSerializer.SerializeToElement(new{}));}}},"已加入隔离系统卡片。");
        using var runtime=new CompositionDesktopRuntime(controller,null,directory,true);runtime.Launch(cycles,popupBenchmark);return app.Run();
    }
    internal async Task StopForExit()
    {
        // Keep the actual owned process handle until it has ended. The regular
        // Dispose path stays synchronous for failures and OS shutdown.
        var renderer = child; child = null;
        var system = independentSystem;
        try {
            Dispose();
            Task rendererEnded = renderer is null ? Task.CompletedTask : renderer.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(5));
            Task systemEnded = system?.Released.WaitAsync(TimeSpan.FromSeconds(10)) ?? Task.CompletedTask;
            Task notificationsEnded = shell?.NotificationRouteReleased.WaitAsync(TimeSpan.FromSeconds(5)) ?? Task.CompletedTask;
            await Task.WhenAll(rendererEnded, systemEnded, notificationsEnded);
        } finally { renderer?.Dispose(); }
    }
    public void Dispose()
    {
        InterconnectServiceHost.IntegrationChanged-=InterconnectIntegrationChanged;
        if(disposed)return;disposed=true;
        // Once connected the system session owns orderly window restoration.
        if(independentSystem is null)entranceAccess?.Dispose();
        DisposeTools();peripherals?.Dispose();CommunityPreferences.TranslucencyChanged-=AppearancePreferencesChanged;ClipboardCapturePillWindow.DynamicPillYieldChanged-=OnDynamicPillYieldChanged;interconnectHost.Dispose();entrance?.Complete(false);gridEditor.Clear();independentSystem?.Dispose();popups?.Dispose();aiWebPopups?.Dispose();shell?.Dispose();if(bridge is not null){bridge.NativePopups=null;bridge.NativeShell=null;bridge.NativeProbe=null;}bridge?.Dispose();controller.Changed-=QueueSnapshot;controller.MonitorLayoutNotice-=MonitorLayoutNotice;
        if(bridge is not null){bridge.NativeIconsReady-=IconsReady;bridge.NativeIconInvalidated-=IconInvalidated;bridge.NativeImageInvalidated-=ImageInvalidated;bridge.NativeWorkspaceChanged-=QueueSnapshot;}
        controller.ApplyKeyboardPreferences=null;controller.AuthorizeDesktopWindows=null;handoff.Dispose();honorServices.Dispose();todos.Dispose();bilibili.Dispose();encodeck.Dispose();weather.Dispose();weibo.Dispose();clipboardImage.Dispose();data.Dispose();previewIcons?.Dispose();stop.Cancel();pipe.Dispose();client?.Dispose();identity?.Dispose();child?.Dispose();
    }
    [DllImport("user32.dll")] private static extern bool AllowSetForegroundWindow(uint processId);
    [DllImport("kernel32.dll",SetLastError=true)]private static extern bool GetNamedPipeClientProcessId(IntPtr pipe,out uint pid);
}
