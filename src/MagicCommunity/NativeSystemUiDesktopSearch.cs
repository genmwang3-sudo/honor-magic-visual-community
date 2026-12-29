using System.IO;
using System.Text.Json;
using static MagicCommunity.NativeSystemPanel;
namespace MagicCommunity;

internal sealed partial class NativeSystemUiSession
{
    // One foreground card editor. Keep launch targets in the host, never accept a path from the renderer.
    private sealed record Offer(string Query,string Board,string Card,long Epoch,string Ticket,SearchEntry[] Items,long Created);
    private Offer? cardOffer;
    private string?[]? cardAppIcons;
    private CancellationTokenSource? cardFilesCancellation;
    private Task<(SearchEntry[] items,bool unavailable)>? cardFiles;

    // Resolve known folders on the existing worker so local folder redirection is honored.
    private readonly Func<string[]> cardDesktopRoots=()=>[
        Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory,Environment.SpecialFolderOption.DoNotVerify),
        Environment.GetFolderPath(Environment.SpecialFolder.CommonDesktopDirectory,Environment.SpecialFolderOption.DoNotVerify)];

    private static List<IndexedStartItem> DesktopNames(string[] roots,string query,CancellationToken token)
    {
        var hits=new List<IndexedStartItem>();
        foreach(string root in roots.Distinct(StringComparer.OrdinalIgnoreCase))
        {
            token.ThrowIfCancellationRequested();
            if(!WindowsStartSearch.IsLocalPath(root))continue;
            try
            {
                if(new DriveInfo(root).DriveType==DriveType.Network)continue;
                foreach(var entry in new DirectoryInfo(root).EnumerateFileSystemInfos("*",new EnumerationOptions
                    {RecurseSubdirectories=false,IgnoreInaccessible=true,AttributesToSkip=FileAttributes.Hidden|FileAttributes.System}))
                {
                    token.ThrowIfCancellationRequested();
                    if(!entry.Name.Contains(query,StringComparison.OrdinalIgnoreCase)||!WindowsStartSearch.IsLocalPath(entry.FullName))continue;
                    bool folder=entry is DirectoryInfo;
                    if(folder?!Directory.Exists(entry.FullName):!File.Exists(entry.FullName))continue;
                    hits.Add(new(entry.FullName,entry.Name,folder?"folders":WindowsStartSearch.Category(entry.Extension)));
                    if(hits.Count==16)return hits;
                }
            }
            catch(Exception e) when(e is IOException or UnauthorizedAccessException or ArgumentException or NotSupportedException){ }
        }
        return hits;
    }

    private async Task<(SearchEntry[],bool)> ReadCardFiles(string query,CancellationToken token)
    {
        try
        {
            await appsIndexWorker.WaitAsync(token).ConfigureAwait(false);
            try
            {
                return await Task.Run(() =>
                {
                    var desktop=DesktopNames(cardDesktopRoots(),query,token);
                    bool unavailable=false;
                    IndexedStartItem[] files=[];
                    token.ThrowIfCancellationRequested();
                    try { if(desktop.Count<16)files=readStartIndex(query,token); }
                    catch(Exception e) when(e is not (OperationCanceledException or OutOfMemoryException)){unavailable=true;}
                    token.ThrowIfCancellationRequested();
                    bool Present(IndexedStartItem f)
                    {
                        token.ThrowIfCancellationRequested();
                        return WindowsStartSearch.IsLocalPath(f.Path) && (File.Exists(f.Path)||Directory.Exists(f.Path));
                    }
                    return (desktop.Concat(files.Where(Present).OrderBy(f=>f.Category))
                        .DistinctBy(f=>f.Path,StringComparer.OrdinalIgnoreCase).Take(16)
                        .Select(f=>new SearchEntry("",f.Name,f.Category,f.Path)).ToArray(),unavailable);
                },token).ConfigureAwait(false);
            }
            finally { appsIndexWorker.Release(); }
        }
        catch (Exception ex) when(ex is not OutOfMemoryException) { return ([],true); }
    }
    private CancellationTokenSource? cardRead;
    private readonly object cardGate = new();
    private static readonly (string Name,string Page)[] CardSettings =
    [
        ("声音设置","sound"), ("显示设置","display"), ("蓝牙设置","bluetooth"), ("通知设置","notifications"),
        ("日期和时间设置","dateandtime"), ("夜间模式","nightlight"), ("电源和睡眠设置","powersleep"), ("Wi-Fi 设置","network-wifi")
    ];

    private async Task<SearchEntry[]> CardApps(string query,CancellationToken ct)
    {
        Task<WindowsStartCatalog> scan;
        lock (appScanGate)
        {
            if (appScan is null || appScan.IsCompleted && (!appScan.IsCompletedSuccessfully ||
                DateTimeOffset.UtcNow - appsRead > TimeSpan.FromMinutes(1))) BeginAppScan(0);
            scan = appScan!;
        }
        var catalog = await scan.WaitAsync(ct).ConfigureAwait(false);
        return catalog.All.Concat(catalog.SearchOnly)
            .Where(a => a.Available && a.Children is null && ApplicationSearchFiles.Matches(a.Name,a.Target,query))
            .DistinctBy(a => a.Id).OrderBy(a => !a.Name.Equals(query,StringComparison.CurrentCultureIgnoreCase))
            .ThenBy(a => !a.Name.StartsWith(query,StringComparison.CurrentCultureIgnoreCase))
            .Take(12).Select(a => new SearchEntry(a.Id,a.Name,"apps",a.Target,a)).ToArray();
    }

    internal async Task<object> CardResults(string query,string board,string card,string? phase,string? ticket,int choice)
    {
        long epoch = Interlocked.Read(ref startModeGeneration);
        bool Current() => epoch == Interlocked.Read(ref startModeGeneration) && !UsesWindowsStart &&
            Volatile.Read(ref closing) == 0 && !stop.IsCancellationRequested;
        object Refused(string message)
        {
            // The editor closes after a launch request. Use the existing foreground failure notice.
            if (phase == "open") throw new InvalidOperationException(message);
            return new { message };
        }
        if (!Current()) return Refused("请切换到社区版开始界面后搜索");
        Offer? prior;
        CancellationTokenSource pending;
        Task<(SearchEntry[] items,bool unavailable)>? index;
        string?[]? existing;
        lock (cardGate)
        {
            prior = cardOffer;
            if (phase != "suggest" && (prior is null || prior.Query != query || prior.Board != board ||
                prior.Card != card || prior.Ticket != ticket || prior.Epoch != epoch ||
                Environment.TickCount64 - prior.Created > 300000))
                return Refused("结果已过期，请重新搜索");
            if (phase == "open")
            {
                if ((uint)choice >= (uint)prior!.Items.Length) throw new InvalidDataException("请选择有效结果。");
                cardOffer = null;
            }
            else if (phase == "suggest") cardOffer = null;
            else if (phase != "files" || prior!.Items.Any(i => i.App is null && i.Category != "settings")) throw new InvalidDataException("未知搜索操作。");
            if(phase!="files")
            {
                cardFilesCancellation?.Cancel();
                cardFilesCancellation?.Dispose();
                cardFilesCancellation=null;
                cardFiles=null;
            }
            if(phase=="suggest")
            {
                cardFilesCancellation=CancellationTokenSource.CreateLinkedTokenSource(stop.Token);
                cardFiles=ReadCardFiles(query,cardFilesCancellation.Token);
            }
            if(phase!="files")cardAppIcons=null;
            index=cardFiles;existing=cardAppIcons;
            cardRead?.Cancel();
            cardRead = pending = CancellationTokenSource.CreateLinkedTokenSource(stop.Token);
        }
        try
        {
            if (phase == "open")
            {
                var item = prior!.Items[choice];
                if (!Current()) throw new InvalidOperationException("搜索入口已变化。");
                if (item.Category == "settings" && CardSettings.Any(s => "ms-settings:" + s.Page == item.Path))
                    OpenUri(item.Path);
                else LaunchSearchItem(item);
                return new { opened = true };
            }
            SearchEntry[] items;
            bool unavailable = false;
            if (phase == "suggest")
            {
                SearchEntry[] apps = [];
                try { apps = await CardApps(query,pending.Token).ConfigureAwait(false); }
                catch (Exception ex) when (ex is not (OperationCanceledException or OutOfMemoryException)) { unavailable = true; }
                var settings = CardSettings.Where(s => s.Name.Contains(query,StringComparison.CurrentCultureIgnoreCase))
                    .Select(s => new SearchEntry(s.Page,s.Name,"settings","ms-settings:" + s.Page));
                items = apps.Concat(settings).ToArray();
            }
            else
            {
                var indexed=await index!.WaitAsync(pending.Token).ConfigureAwait(false);
                unavailable=indexed.unavailable;
                items=prior!.Items.Concat(indexed.items).ToArray();
            }
            var icons=await Task.Run(() =>
            {
                var cache=new Dictionary<string,string?>(StringComparer.OrdinalIgnoreCase);
                return items.Select((i,n)=>{
                    if(existing!=null && n<existing.Length)return existing[n];
                    pending.Token.ThrowIfCancellationRequested();
                    if(i.Category=="settings")return null;
                    var path=i.App is {} entry ? NativeAppsLayout.IconPath(entry) : i.Path;
                    var key=i.Category=="folders"?"folder":i.App!=null||path.EndsWith(".lnk",StringComparison.OrdinalIgnoreCase)||path.EndsWith(".exe",StringComparison.OrdinalIgnoreCase)?path:Path.GetExtension(path);
                    if(!cache.TryGetValue(key,out var png))cache[key]=png=SmallCardIcon.Read(path,i.Category=="folders");
                    return png;
                }).ToArray();
            },pending.Token).ConfigureAwait(false);
            lock (cardGate)
            {
                if (!Current() || pending.IsCancellationRequested || cardRead != pending)
                    return new { stale = true };
                if(phase=="suggest")cardAppIcons=icons;
                cardOffer = new(query,board,card,epoch,phase == "suggest" ? Guid.NewGuid().ToString("N") : prior!.Ticket,items,Environment.TickCount64);
                return new { ticket = cardOffer.Ticket, unavailable,
                    rows = items.Select((i,n) => new { name = i.Name, icon = icons[n], group = i.Category == "settings" ? "设置" : CaptionForSearch(i.Category) }).ToArray() };
            }
        }
        catch (OperationCanceledException) { return new { stale = true }; }
        finally
        {
            lock (cardGate)
            {
                if (cardRead == pending) cardRead = null;
                pending.Dispose();
            }
        }
    }

    // The existing Open wrapper takes this same mode mutex before OpenPanel.
    // Taking it here keeps native-mode changes from opening an empty OS menu.
    internal async Task<object> OpenDesktopStartSearch(string query, JsonElement trigger)
    {
        string normalized = NativeDesktopStartSearch.RequireQuery(query);
        long epoch = Interlocked.Read(ref startModeGeneration);
        await keyboardChanges.WaitAsync(stop.Token);
        try
        {
            if (epoch != Interlocked.Read(ref startModeGeneration) || Volatile.Read(ref closing) != 0)
                throw new InvalidOperationException("开始搜索入口已变化，请重试。");
            if (UsesWindowsStart)
                throw new InvalidOperationException("Windows 原生开始实验未提供查询入口，请切换到社区版开始界面后搜索。");
            string? priorToken; lock (currentGate) priorToken = currentToken;
            double x = Number(trigger, "x"), y = Number(trigger, "y");
            var searchTrigger = JsonSerializer.SerializeToElement(new
            {
                id = NativeDesktopStartSearch.TriggerId, x, y, desktopSearchQuery = normalized
            });
            await OpenPanel("@magic/apps-menu", searchTrigger);
            lock (currentGate)
            {
                if (UsesWindowsStart || epoch != Interlocked.Read(ref startModeGeneration) ||
                    currentKind != "@magic/apps-menu" || string.IsNullOrWhiteSpace(currentToken) || currentToken == priorToken || appsSearch != normalized)
                    throw new IOException("开始搜索尚未确认打开，请重试。");
                // Do not echo or log the user's private query.
                return new { accepted = true, kind = "@magic/apps-menu", seeded = true };
            }
        }
        finally { keyboardChanges.Release(); }
    }
}
