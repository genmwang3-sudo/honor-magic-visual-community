using System.Text.Json;
using static MagicCommunity.NativeSystemPanel;
namespace MagicCommunity;

internal static partial class NativeMediaSource
{
    internal static JsonElement[] Candidates(string appId,JsonElement snapshot)=>
        Array(snapshot,"windows").Where(w=>Matches(appId,Text(w,"aumid"),Text(w,"executable"))).Take(17).ToArray();
    internal static JsonElement SelectDesktop(string appId,string title,JsonElement snapshot)
    {
        var windows=Candidates(appId,snapshot);
        if(windows.Length is 0 or >16||windows.Any(w=>Browser(Text(w,"executable"))))return default;
        var named=windows.Where(w=>SameTitle(title,Text(w,"title"))).ToArray();
        return named.Length==1?named[0]:windows.Length==1?windows[0]:default;
    }
    private static bool BrowserIdentity(string appId)=>Browser(appId)||Browser(appId+".exe")||
        appId.Equals("MicrosoftEdge",StringComparison.OrdinalIgnoreCase)||appId.StartsWith("MSEdge",StringComparison.OrdinalIgnoreCase)||appId.Equals("org.mozilla.firefox",StringComparison.OrdinalIgnoreCase);

    // User-click-only recovery. Never launch an executable/protocol or guess
    // by display name/title. Backend TrayAction revalidates the live icon owner.
    internal static async Task<bool> RestoreResident(string appId,string title,
        Func<Task> verifySession,Func<Task<JsonElement>> snapshot,Func<Task<JsonElement>> tray,
        Func<string,string,Task<bool>> gesture,Func<JsonElement,Task> activate,Func<int,Task> delay)
    {
        if(!NativeNotificationWindows.CanRestoreResident(appId,[])||BrowserIdentity(appId))return false;
        await verifySession();
        var current=await snapshot();
        var windows=Candidates(appId,current);
        if(windows.Length>0){
            var visible=SelectDesktop(appId,title,current);
            if(visible.ValueKind!=JsonValueKind.Object)return false;
            await verifySession();await activate(visible);return true;
        }
        var icons=await tray();
        var ids=NativeNotificationWindows.ResidentTrayIds(appId,icons,[]);
        if(ids.Length==0)return false;
        if(ids.Length!=1)throw new InvalidOperationException("存在多个播放器托盘实例，请从系统托盘选择正在播放的实例。");
        // Some browsers use desktop executable identities and can own a tray
        // icon; recovering the browser is not proof of the requested media tab.
        if(Array(icons,"icons").Any(i=>Text(i,"id")==ids[0]&&Browser(Text(i,"executable"))))return false;
        var restored=await NativeNotificationWindows.RestoreTrayWindow(
            async action=>{await verifySession();return await gesture(ids[0],action);},
            ()=>NativeNotificationWindows.WaitForSelectedWindow(snapshot,delay,state=>{
                var selected=SelectDesktop(appId,title,state);
                if(Candidates(appId,state).Length>0&&selected.ValueKind!=JsonValueKind.Object)
                    throw new InvalidOperationException("播放器已恢复，但无法唯一定位播放窗口。请在播放器中选择窗口。");
                return selected;
            }));
        if(restored.ValueKind!=JsonValueKind.Object)throw new InvalidOperationException("已请求播放器从托盘恢复，但未观察到对应窗口。请从系统托盘打开播放器后重试。");
        await verifySession();await activate(restored);return true;
    }
}