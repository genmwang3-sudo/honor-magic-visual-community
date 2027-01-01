using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Threading.Channels;
using System.Windows.Threading;

namespace MagicCommunity;
// One shared native flyout. Receipts are bounded and complete on actual close,
// selection, replacement, render timeout or adapter shutdown; no idle polling.
internal sealed class CompositionPopupSession : IDisposable
{
    internal static readonly string[] Supported = NativePopupIds.Supported;
    internal static string[] Selected(string root)
    {
        if(InstalledDesktop.IsCurrent(root))return Supported;
        string path=Path.Combine(root,"app.current.json");if(!File.Exists(path))return [];
        using var file=JsonDocument.Parse(File.ReadAllBytes(path));return NativePopupIds.ReadSelection(file.RootElement);
    }
    private enum PopupView { Default, Music, Power, Display }

    private static PopupView ViewOf(string kind, JsonElement data) => kind switch
    {
        "@magic/media-popup" when NativeSystemPanel.Flag(data, "nativeMusicView") => PopupView.Music,
        "@magic/quick-settings" when NativeSystemPanel.Flag(data, "nativePowerView") => PopupView.Power,
        "@magic/quick-settings" when NativeSystemPanel.Flag(data, "nativeDisplayView") => PopupView.Display,
        _ => PopupView.Default
    };

    private sealed class Receipt(string token, string kind)
    {
        public string Token = token, Kind = kind;
        public bool Waited;
        public PopupView View;
        public readonly Channel<JsonElement> Commands = Channel.CreateBounded<JsonElement>(new BoundedChannelOptions(8) { SingleReader = true, FullMode = BoundedChannelFullMode.DropOldest });
        public readonly TaskCompletionSource<bool> Ready = new(TaskCreationOptions.RunContinuationsAsynchronously);
        public readonly TaskCompletionSource<JsonElement> Done =
            new(TaskCreationOptions.RunContinuationsAsynchronously);
    }
    private readonly Dispatcher ui;
    private readonly Func<object, Task> send;
    private readonly Func<bool> healthy;
    private readonly string root;
    private readonly HashSet<string> selected;
    private readonly SemaphoreSlim opening = new(1, 1);
    private readonly Dictionary<string, Receipt> receipts = new(StringComparer.Ordinal);
    internal Func<DesktopItem,string?>? Icon;
    internal Func<ApplicationIconSource,(string? Uri,bool Pending)>? ApplicationIcon;
    internal Func<ApplicationIconSource,string>? ApplicationIdentity;
    internal Func<string,string?>? InlinePng;
    private readonly Dictionary<string,ApplicationIconSource> images=new(StringComparer.Ordinal);
    private void RegisterImages(JsonElement data)
    {
        images.Clear();
        if(!data.TryGetProperty("rows",out var rows)||rows.ValueKind!=JsonValueKind.Array)return;
        foreach(var row in rows.EnumerateArray().Take(192).SelectMany(row =>
            NativeSystemPanel.Array(row,"folderIcons")
                .Take(NativeSystemPanel.Text(row,"folderKind")=="category"?7:4).Prepend(row)))
            if(row.TryGetProperty("id",out var id)&&row.TryGetProperty("image",out var image)&&image.ValueKind==JsonValueKind.String)
            {
                string key=id.GetString()??"",path=image.GetString()??"";
                string umid=row.TryGetProperty("iconUmid",out var app)&&app.ValueKind==JsonValueKind.String?app.GetString()??"":"";
                string version=row.TryGetProperty("imageVersion",out var stamp)&&stamp.ValueKind==JsonValueKind.String?stamp.GetString()??"":"";
                bool application=key.StartsWith("app:",StringComparison.Ordinal)||key.StartsWith("apps-folder-icon:",StringComparison.Ordinal)||
                    key.StartsWith("search-result:",StringComparison.Ordinal)&&NativeSystemPanel.Text(row,"searchCategory")=="apps"||
                    key.StartsWith("notification:",StringComparison.Ordinal)&&umid.Length>0;
                if(key.StartsWith("notification:",StringComparison.Ordinal)&&path.Length>0&&
                    path.EndsWith(".exe",StringComparison.OrdinalIgnoreCase)){
                    images[key]=new(NotificationHintIcon.OriginKey(umid,path),path,umid,path,0,true);
                    continue;
                }
                images[key]=new(key,path,umid,path,0,application){CatalogVersion=version};
            }
    }
    // Reuse the existing bounded icon cache before sending the first apps
    // frame. A miss only queues the existing STA worker; no Shell work or wait
    // is added to the UI thread. At most 18 tiles / 64 KiB of base64 is copied.
    private JsonElement WarmApplications(JsonElement data)
    {
        return NativeStartPopupBudget.Warm(data, id =>
        {
            if(!images.TryGetValue(id,out var source)||!source.Application)return default;
            return new(ApplicationIcon?.Invoke(source).Uri,ApplicationIdentity?.Invoke(source));
        });
    }

    internal object Icons(JsonElement request)
    {
        if(current?.Token!=request.GetProperty("token").GetString()||disposed)throw new InvalidDataException("Popup icons expired.");
        var keys=request.GetProperty("keys");if(keys.GetArrayLength()>16)throw new InvalidDataException("Popup icon batch bound.");
        return new{icons=keys.EnumerateArray().Select(key=>{
            string id=key.GetString()??"";string? inline=InlinePng?.Invoke(id),uri=null;bool pending=false;
            if(inline is null&&images.TryGetValue(id,out var source)){
                if(source.Application&&ApplicationIcon is { } lookup)(uri,pending)=lookup(source);
                else if(!source.Application&&Path.IsPathFullyQualified(source.Image)&&!source.Image.StartsWith(@"\\",StringComparison.Ordinal)&&File.Exists(source.Image))
                    uri=Icon?.Invoke(new DesktopItem{Name=Path.GetFileName(source.Image),Target=source.Image});
            }
            return new{key=id,pending,iconExecutable=images.TryGetValue(id,out var known)&&known.Application?ApplicationIdentity?.Invoke(known):null,
                png=inline is not null?(inline.Length<90000-22?inline:null):uri is not null&&uri.StartsWith("data:image/png;base64,",StringComparison.Ordinal)&&uri.Length<90000?uri[22..]:null};
        }).ToArray()};
    }
    private Receipt? current;
    private long window;
    private bool disposed;
    internal CompositionPopupSession(string root, IEnumerable<string> selected, Dispatcher ui, Func<object, Task> send,
                                     Func<bool> healthy)
    {
        this.root = root;
        this.selected = selected.Select(NativePopupIds.Canonical).ToHashSet(StringComparer.Ordinal);
        this.ui = ui;
        this.send = send;
        this.healthy = healthy;
    }
    internal async Task<object> Open(JsonElement body, CancellationToken cancellation)
    {
        await opening.WaitAsync(cancellation);
        try
        {
            return await OpenCore(body, cancellation);
        }
        finally
        {
            opening.Release();
        }
    }
    private async Task<object> OpenCore(JsonElement body, CancellationToken cancellation)
    {
        string kind = NativePopupIds.Canonical(body.GetProperty("widgetId").GetString() ?? "");
        var view = ViewOf(kind, body.TryGetProperty("data", out var dataView) ? dataView : default);
        string? toggle=null;
        var receipt = await ui.InvokeAsync(() =>
                                           {
                                               if (disposed || !healthy() || !selected.Contains(kind) &&
                                                   !(kind == NativePopupIds.StageDisplay && selected.Contains("@magic/quick-settings")) &&
                                                   !(kind == NativePopupIds.DockPinDisplay && selected.Count > 0))
                                                   return null;
                                               if (current?.Kind == kind && current.View == view && kind != "@magic/task-switcher")
                                                   toggle = current.Token;
                                               FinishCurrent("cancel");
                                               while (receipts.Count >= 8)
                                               {
                                                   var old = receipts.First();
                                                   old.Value.Ready.TrySetResult(false);
                                                   old.Value.Done.TrySetResult(
                                                       JsonSerializer.SerializeToElement(new { action = "cancel" }));
                                                   receipts.Remove(old.Key);
                                               }
                                               var next = new Receipt(Guid.NewGuid().ToString("N"), kind) { View = view };
                                               receipts.Add(next.Token, next);
                                               if(toggle is null)current = next;
                                               else{
                                                   // A close click owns its own completed receipt. Reusing
                                                   // the old token races its already active Wait reader.
                                                   next.Ready.TrySetResult(true);
                                                   next.Done.TrySetResult(JsonSerializer.SerializeToElement(new{action="cancel"}));
                                               }
                                               return next;
                                           });
        if (receipt is null)
            return new { accepted = false, reason = "unavailable", stage = "selection" };
        if(toggle is not null){await send(new{type="popup-hide",token=toggle});return new{accepted=true,token=receipt.Token};}
        string stage="payload";
        int dataBytes=0,warmIcons=0;
        try
        {
            var payload = body.GetProperty("payload").Clone();
            var data = body.GetProperty("data").Clone();
            dataBytes=System.Runtime.InteropServices.JsonMarshal.GetRawUtf8Value(data).Length;
            if (dataBytes > 196608)throw new InvalidDataException("弹窗数据超过上限。");
            // Enrich account state locally. Executable paths and HTTP credentials
            // are never accepted from the trigger payload or sent to the renderer.
            object account = kind is "@magic/user-menu" or "@magic/power-menu"
                                 ? (object) new { version = AppController.Version, name = Environment.UserName,
                                                  honorSignedIn = HonorPcManager.SignedIn,
                                                  accountAvailable = HonorPcManager.Find() is not null }
                                 : new {};
            stage="warm-icons";
            await ui.InvokeAsync(()=>{RegisterImages(data);if(kind=="@magic/apps-menu")data=WarmApplications(data);});
            dataBytes=System.Runtime.InteropServices.JsonMarshal.GetRawUtf8Value(data).Length;
            warmIcons=NativeSystemPanel.Array(data,"rows").Count(row=>NativeSystemPanel.Text(row,"iconPng").Length>0);
            if(dataBytes>196608)throw new InvalidDataException("原生弹窗数据超过上限。");
            stage="send";
            await send(new { type = "popup", token = receipt.Token, kind, payload, data, account });
            stage="renderer-ready";
            if (!await receipt.Ready.Task.WaitAsync(TimeSpan.FromMilliseconds(800), cancellation))
                throw new InvalidOperationException(kind=="@magic/apps-menu"?"原生开始菜单未完成显示；未创建旧版兼容菜单。":"弹窗未完成显示，转交兼容入口。");
            return new { accepted = true, token = receipt.Token, window, dataBytes, warmIcons };
        }
        catch (Exception error) when (error is not OutOfMemoryException)
        {
            await ui.InvokeAsync(() =>
                                 {
                                     if (current == receipt)
                                         FinishCurrent("cancel");
                                     receipts.Remove(receipt.Token);
                                 });
            try { await send(new { type = "popup-hide", token = receipt.Token }); }
            catch(Exception hideError) when(hideError is not OutOfMemoryException) { }
            return new { accepted = false, reason = error is OperationCanceledException ? "cancelled" : "open-failed", stage,
                failureType = error.GetType().Name, hresult = error.HResult, dataBytes, warmIcons };
        }
    }
    internal async Task<object> Wait(JsonElement body, CancellationToken cancellation)
    {
        string token = body.GetProperty("token").GetString() ?? "";
        var receipt = await ui.InvokeAsync(() =>
                                           {
                                               if (!receipts.TryGetValue(token, out var value) || value.Waited)
                                                   throw new InvalidDataException("弹窗回执已失效。");
                                               value.Waited = true;
                                               return value;
                                           });
        bool finished = false;
        using var readStop = CancellationTokenSource.CreateLinkedTokenSource(cancellation);
        try
        {
            var command = receipt.Commands.Reader.ReadAsync(readStop.Token).AsTask();
            var ready = await Task.WhenAny(receipt.Done.Task, command).WaitAsync(TimeSpan.FromMinutes(5), cancellation);
            if (!command.IsCompletedSuccessfully && ready == receipt.Done.Task) { finished = true; return await receipt.Done.Task; }
            return new { keepOpen = true, result = await command };
        }
        catch { finished = true; throw; }
        finally
        {
            readStop.Cancel();
            await ui.InvokeAsync(() => {
                receipt.Waited = false;
                if (finished) { receipts.Remove(token); if (current == receipt) FinishCurrent("cancel"); }
            });
            if (finished) await send(new { type = "popup-hide", token });
        }
    }
    internal void Command(JsonElement request)
    {
        string token = request.GetProperty("token").GetString() ?? "";
        if (current?.Token != token || disposed) return;
        var value = request.GetProperty("result");
        if (value.GetProperty("action").GetString() != "native-command" || System.Runtime.InteropServices.JsonMarshal.GetRawUtf8Value(value).Length > 8192)
            throw new InvalidDataException("原生弹窗操作超过允许范围。");
        current.Commands.Writer.TryWrite(value.Clone());
    }
    internal async Task<object> Update(JsonElement body, CancellationToken cancellation)
    {
        string token = body.GetProperty("token").GetString() ?? "";
        bool active = await ui.InvokeAsync(() => current?.Token == token && !disposed && healthy());
        if (!active) return new { accepted = false };
        if(body.TryGetProperty("close",out var close)&&close.ValueKind==JsonValueKind.True){await ui.InvokeAsync(()=>FinishCurrent("cancel"));await send(new{type="popup-hide",token});return new{accepted=true};}
        var data = body.GetProperty("data").Clone();
        if (System.Runtime.InteropServices.JsonMarshal.GetRawUtf8Value(data).Length > 196608) throw new InvalidDataException("原生弹窗数据超过上限。");
        bool prepared = await ui.InvokeAsync(() =>
        {
            var receipt = current;
            if (receipt is null || receipt.Token != token || disposed || !healthy()) return false;
            RegisterImages(data);
            if (receipt.Kind == "@magic/apps-menu") data = WarmApplications(data);
            if (System.Runtime.InteropServices.JsonMarshal.GetRawUtf8Value(data).Length > 196608)
                throw new InvalidDataException("原生弹窗数据超过上限。");
            receipt.View = ViewOf(receipt.Kind, data);
            return true;
        });
        if (!prepared) return new { accepted = false };
        await send(new { type = "popup-update", token, data });
        return new { accepted = true };
    }
    internal async Task Activate(string token)
    {
        if (await ui.InvokeAsync(() => Owns(token) && !disposed && healthy()))
            await send(new { type = "popup-activate", token });
    }

    internal async Task Close(CancellationToken cancellation){
        string? token=await ui.InvokeAsync(()=>{string? token=current?.Token;FinishCurrent("cancel");return token;});
        if(token is not null)await send(new{type="popup-hide",token});
    }
    internal bool Owns(string token) => current?.Token == token;
    internal async Task<bool> CloseOffered(string token, CancellationToken cancellation)
    {
        cancellation.ThrowIfCancellationRequested();
        bool closed = await ui.InvokeAsync(() =>
        {
            cancellation.ThrowIfCancellationRequested();
            if (disposed || !healthy() || !Owns(token)) return false;
            FinishCurrent("cancel");
            return true;
        });
        if (closed) await send(new { type = "popup-hide", token });
        return closed;
    }
    internal static bool ShouldClosePopupForScreenSnip(string? explicitToken, string? currentKind) =>
        explicitToken is not null || string.Equals(currentKind, "@magic/quick-settings", StringComparison.Ordinal);

    internal async Task<bool> CloseForScreenSnip(string? token,CancellationToken cancellation)
    {
        // A shortcut or toolbar screenshot can arrive while the user is inspecting
        // a popup (such as @magic/notifications). Keep non-quick-settings popups
        // visible so they are captured as shown on screen.
        if(token is null)
        {
            var open=await ui.InvokeAsync(()=>current is null?(Token:(string?)null,Kind:(string?)null):(current.Token,current.Kind));
            if(open.Token is null)
                return await NativeScreenSnip.WaitHidden(async()=>await ui.InvokeAsync(()=>
                    (Current:!disposed&&healthy()&&current is null,
                     Visible:window!=0&&ScreenSnipWindowVisible(new(window)))),cancellation);
            if(!ShouldClosePopupForScreenSnip(null,open.Kind))
                return true;
            token=open.Token;
        }
        long offered=await ui.InvokeAsync(()=>
        {
            cancellation.ThrowIfCancellationRequested();
            return !disposed&&healthy()&&current?.Token==token&&current.Ready.Task.IsCompletedSuccessfully&&current.Ready.Task.Result&&
                window!=0&&CompositionRendererIdentity.Verify(window,root)?window:0;
        });
        if(offered==0||!await CloseOffered(token,cancellation))return false;
        return await NativeScreenSnip.WaitHidden(async()=>await ui.InvokeAsync(()=>
            (Current:!disposed&&healthy()&&current is null,Visible:ScreenSnipWindowVisible(new(offered)))),cancellation);
    }
    [DllImport("user32.dll",EntryPoint="IsWindowVisible")]
    private static extern bool ScreenSnipWindowVisible(nint hwnd);
    internal void Shown(JsonElement request)
    {
        string token = request.GetProperty("token").GetString() ?? "";
        long handle = request.GetProperty("window").GetInt64();
        if (current?.Token != token || disposed)
            throw new InvalidDataException("弹窗显示请求已过期。");
        if (request.TryGetProperty("shown", out var shown) && !shown.GetBoolean())
        {
            FinishCurrent("cancel");
            return;
        }
        if (!CompositionRendererIdentity.Verify(handle, root))
            throw new InvalidDataException("弹窗窗口身份不匹配。");
        window = handle;
        current.Ready.TrySetResult(true);
    }
    internal void Result(JsonElement request)
    {
        string token = request.GetProperty("token").GetString() ?? "";
        if (current?.Token != token)
            return;
        var result = request.GetProperty("result");
        string action = result.GetProperty("action").GetString() ?? "";
        bool valid = action == "cancel" || (current.Kind switch { "@magic/keyboard-selector" => action is
                                                                  "keyboard-select" or "keyboard-settings",
                                                                  "@magic/calendar-popup" => action == "date-settings",
                                                                  "@magic/user-menu" => action is
                                                                  "settings" or "update" or "about" or "account" or "feedback" or "exit" or
                                                                  "sleep" or "lock" or "restart" or "shutdown",
                                                                  "@magic/power-menu" => action is
                                                                  "settings" or "exit" or "sleep" or "lock" or "restart" or "shutdown",
                                                                  _ => false });
        if (!valid || System.Runtime.InteropServices.JsonMarshal.GetRawUtf8Value(result).Length > 4096)
            throw new InvalidDataException("弹窗操作无效。");
        NativePowerConfirmation.RequirePanelAction(current.Kind,action,result);
        current.Ready.TrySetResult(true);
        current.Done.TrySetResult(result.Clone());
        current = null;images.Clear();
    }
    private void FinishCurrent(string action)
    {
        if (current is null)
            return;
        current.Ready.TrySetResult(false);
        current.Done.TrySetResult(JsonSerializer.SerializeToElement(new { action }));
        current = null;images.Clear();
    }
    public void Dispose()
    {
        if (disposed)
            return;
        disposed = true;
        FinishCurrent("cancel");
        foreach (var value in receipts.Values)
        {
            value.Ready.TrySetResult(false);
            value.Done.TrySetResult(JsonSerializer.SerializeToElement(new { action = "cancel" }));
        }
        receipts.Clear();
        try
        {
            if (window != 0 && CompositionRendererIdentity.Verify(window, root))
                ShowWindowAsync(new(window), 0);
        }
        catch (ArgumentException)
        {
        }
        catch (InvalidOperationException)
        {
        }
    }
    [DllImport("user32.dll")]
    private static extern bool ShowWindowAsync(IntPtr hwnd, int command);
}
