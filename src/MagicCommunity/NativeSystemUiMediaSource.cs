using System.Globalization;
using System.Text.Json;
using static MagicCommunity.NativeSystemPanel;
namespace MagicCommunity;
internal sealed partial class NativeSystemUiSession
{
 private int pendingMediaOpen;
 private async Task OpenMediaSource(JsonElement offered){
  if(Interlocked.CompareExchange(ref pendingMediaOpen,1,0)!=0)return;
  bool activationHeld=false;GetCursorPos(out var sourcePoint);
  try{
   if(!await applicationActivation.WaitAsync(0,stop.Token))return;activationHeld=true;
   string sessionId=Text(offered,"nativeSessionId");var state=await backend.Request("media-read",new{},stop.Token);var session=Array(state,"sessions").SingleOrDefault(s=>Text(s,"id")==sessionId);
   string appId=Text(session,"appId"),title=Text(session,"title");if(appId.Length==0)throw new InvalidOperationException("播放来源已变化，请重试。");
   async Task<JsonElement[]> VerifySessions()
   {
    var live=await backend.Request("media-read",new{},stop.Token);
    var sessions=Array(live,"sessions");
    if(!sessions.Any(s=>Text(s,"id")==sessionId&&Text(s,"appId")==appId&&Text(s,"title")==title))
     throw new InvalidOperationException("播放来源已变化，请重试。");
    return sessions;
   }
   async Task VerifySession(){await VerifySessions();}
   Task ActivateWindow(string id,long hwnd)=>PerformWindowAction(JsonSerializer.SerializeToElement(new{nativeWindowId=id,hwnd}),"activate");
   Task Activate(JsonElement w)=>ActivateWindow(Text(w,"id"),long.Parse(Text(w,"hwnd"),CultureInfo.InvariantCulture));
   var snapshot=await backend.Request("snapshot",new{},stop.Token);
   var windows=NativeMediaSource.Candidates(appId,snapshot);
   if(windows.Length==0){
    if(await NativeMediaSource.RestoreResident(appId,title,VerifySession,
        ()=>backend.Request("snapshot",new{},stop.Token),()=>backend.Request("tray-read",new{},stop.Token),
        (id,action)=>TrayAction(id,action,sourcePoint.X,sourcePoint.Y),Activate,ms=>Task.Delay(ms,stop.Token)))return;
    throw new InvalidOperationException("未找到可验证的播放器窗口或唯一托盘图标。请从系统托盘打开播放器后重试。");
   }
   if(windows.Length>16)throw new InvalidOperationException("无法唯一定位正在播放的应用窗口。");
   if(windows.Any(w=>NativeMediaSource.Browser(Text(w,"executable"))))
   {
    var candidates=windows.Select(w=>new NativeMediaSource.Window(Text(w,"id"),long.Parse(Text(w,"hwnd"),CultureInfo.InvariantCulture),
     (int)Number(w,"pid"),long.Parse(Text(w,"processCreated"),CultureInfo.InvariantCulture),Text(w,"executable"),Text(w,"aumid"),Text(w,"title"))).ToArray();
    await NativeMediaSource.OpenBrowser(title,candidates,!Flag(snapshot,"windowsTruncated"),async ()=>
    {
     var live=await VerifySessions();
     return candidates.Length==1&&NativeMediaSource.IsOnlyPlayingSession(sessionId,candidates[0],live);
    },w=>ActivateWindow(w.Id,w.Hwnd),stop.Token);
    return;
   }
   var target=NativeMediaSource.SelectDesktop(appId,title,snapshot);
   if(target.ValueKind!=JsonValueKind.Object)throw new InvalidOperationException("存在多个播放窗口，请在应用中选择播放窗口。");
   await VerifySession();
   await Activate(target);
  }catch(Exception error)when(error is not OutOfMemoryException){await Notice(error);}finally{if(activationHeld)applicationActivation.Release();Volatile.Write(ref pendingMediaOpen,0);}
 }
}
