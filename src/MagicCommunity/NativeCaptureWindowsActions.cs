using System.Text.Json;
using static MagicCommunity.NativeSystemPanel;
namespace MagicCommunity;

internal static class NativeCaptureWindowsActions
{
    internal sealed class ClearRejectedException(JsonElement reply):InvalidOperationException(
        $"Windows 尚未移除 {Number(reply,"remaining")} 条通知，记录已保留并刷新。")
    {internal int? ErrorCode{get;}=reply.TryGetProperty("errorCode",out var code)&&code.TryGetInt32(out int error)?error:null;}
    // Presence is deliberately more conservative than deletion eligibility.
    // Unknown source metadata cannot prove that the same id/creation vanished.
    private static bool ProvesSourceAbsent(JsonElement current,string id,string appId)=>
        Flag(current,"available")&&Text(current,"access")=="allowed"&&
        id.Length is >0 and <=128&&appId.Length<=512&&
        !Flag(current,"notificationsIncomplete")&&!Flag(current,"truncated")&&
        Number(current,"unreadableNotificationIdentities")==0&&Number(current,"unreadableNotificationDetails")==0&&
        current.TryGetProperty("notifications",out var rows)&&rows.ValueKind==JsonValueKind.Array&&
        !rows.EnumerateArray().Any(row=>{
            string sourceApp=Text(row,"appId");
            return Text(row,"id")==id&&(appId.Length==0||sourceApp.Length==0||sourceApp==appId);
        });
    internal static async Task<JsonElement?> Dismiss(NativeCaptureNotices notices,string id,Func<string,object,Task<JsonElement>> request)
    {
        if(notices.WindowsSources(id) is not {} sources)return null;
        if(sources.AppId==NativeCaptureNotices.SnipApp){notices.Remove(id);return null;}
        var provider=await request("notifications-read",new{});
        bool Allowed(JsonElement current)=>Flag(current,"available")&&Text(current,"access")=="allowed";
        foreach(string source in sources.Ids){
            if(!Allowed(provider))continue; // Existing explicit private-history policy after access revocation.
            if(!NativeNotificationWindows.HasSource(provider,source,sources.AppId)){
                if(ProvesSourceAbsent(provider,source,sources.AppId))continue;
                throw new InvalidOperationException("Windows 通知列表不完整或来源未能核验，记录已保留。");
            }
            try{
                var reply=await request("notifications-remove",new{notificationId=source});
                if(reply.TryGetProperty("accepted",out var accepted)&&accepted.ValueKind==JsonValueKind.False)throw new InvalidOperationException("Windows 尚未完成通知清理，记录已保留。");
            }catch(Exception error)when(error is not (OperationCanceledException or OutOfMemoryException)){
                // A source can disappear between the read and delete. Only a
                // fresh, complete snapshot may prove that race successful.
                provider=await request("notifications-read",new{});
                if(!ProvesSourceAbsent(provider,source,sources.AppId))throw;
            }
        }
        if(Allowed(provider))provider=await request("notifications-read",new{});
        notices.Remove(id);return provider;
    }
    internal static async Task<JsonElement> Clear(Func<string,object,Task<JsonElement>> request)
    {
        var reply=await request("notifications-clear",new{confirmed=true});
        if(reply.TryGetProperty("accepted",out var accepted)&&accepted.ValueKind==JsonValueKind.False)
            throw new ClearRejectedException(reply);
        return await request("notifications-read",new{});
    }
}
