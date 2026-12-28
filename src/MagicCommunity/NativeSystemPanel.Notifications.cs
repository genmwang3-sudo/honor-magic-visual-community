using System.Linq;
namespace MagicCommunity;
internal sealed partial class NativeSystemPanel
{
    // Provider already established local ownership. Never resolve names, scan or open files here.
    internal static string NotificationOrigin(System.Text.Json.JsonElement item)
    {
        var path=Text(item,"originIconPath");
        return path.Length is >= 7 and <= 32767 && char.IsAsciiLetter(path[0]) && path[1]==':' &&
            path[2] is '\\' or '/' && !path.AsSpan(2).Contains(':') && !path.Any(char.IsControl) &&
            path.EndsWith(".exe",StringComparison.OrdinalIgnoreCase) ? path : "";
    }

    internal static NativeSystemPanel Notifications(NativeSystemPresentationSession.Published state,NativeNotificationQuiet options,bool expanded,bool system,bool scheduled,bool game)
    {
        var panel=new NativeSystemPanel();panel.Data["title"]="通知中心";panel.Data["nativeNotificationPanel"]=true;
        panel.AddNotificationQuiet(options,expanded,system,scheduled,game);
        var notifications=state.Providers.GetValueOrDefault("notifications");
        if(Array(notifications,"notifications").Length>0&&Flag(notifications,"available")&&Flag(notifications,"canClearAll")&&Text(notifications,"access")=="allowed")
            panel.Add("clear","清除全部",command:Backend("notifications-clear",new{confirmed=true}));
        if(Text(notifications,"access")!="allowed")panel.Add("authorize","允许 Magic 视界读取通知","确认后使用 Windows 通知读取权限",Local("notifications-authorize"));
        foreach(var item in Array(notifications,"notifications").OrderByDescending(item=>long.TryParse(Text(item,"createdFileTime"),out var stamp)?stamp:0)){
            if(panel.Rows.Count>188)break;
            string id=Text(item,"id"),appId=Text(item,"appId");var text=Array(item,"text").Select(x=>x.GetString()??"");
            panel.Add("notification:"+id,Text(item,"appName"),string.Join("\n",text),Local("notification-open",new{notificationId=id,appId}),image:Text(notifications,"access")=="allowed"?NotificationOrigin(item):"");
            var notice=panel.Rows.Last()!.AsObject();notice["iconUmid"]=appId;notice["createdFileTime"]=Text(item,"createdFileTime");
            panel.Add("dismiss:"+id,"清除此通知",command:Backend("notifications-remove",new{notificationId=id}));
        }
        panel.Add("windows-notifications","Windows 通知中心",command:Local("windows-notifications"));
        panel.Add("notification-settings","通知设置",command:Local("settings-uri",new{uri="ms-settings:notifications"}));return panel;
    }
    private void AddNotificationQuiet(NativeNotificationQuiet options,bool expanded,bool system,bool scheduled,bool game)
    {
        Data["quietExpanded"]=expanded;Data["quietSchedule"]=options.Schedule;Data["quietStart"]=options.Start;Data["quietEnd"]=options.End;
        Data["quietSystemProtected"]=system;Data["quietGameActive"]=game;Data["quietScheduleActive"]=scheduled;
        foreach(var row in NativeNotificationControls.Rows(options,expanded,system,scheduled,game)){
            Add(row.Id,row.Label,row.Detail,new Command("",row.Args,row.Action),row.Control,row.Active,row.Value);
        }
    }
}
