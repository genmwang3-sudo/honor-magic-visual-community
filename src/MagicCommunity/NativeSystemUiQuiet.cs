using System.Text.Json;
using System.Text.Json.Nodes;
using static MagicCommunity.NativeSystemPanel;
namespace MagicCommunity;
internal sealed partial class NativeSystemUiSession
{
    private volatile NativeNotificationQuiet? notificationQuietOptions=new();
    private NativeNotificationQuiet QuietOptions=>notificationQuietOptions??new();
    private NativeNotificationQuietClock? notificationQuietClock;
    private volatile bool notificationScheduleQuiet,notificationGameQuiet,notificationQuietExpanded;
    private sealed record NotificationProviderCache(JsonElement Value);
    private NotificationProviderCache? notificationPanelProvider;
    private readonly SemaphoreSlim notificationPreferencesGate=new(1,1);
    private NativeSystemPanel BuildNotifications(NativeSystemPresentationSession.Published state){
        Volatile.Write(ref notificationPanelProvider,new NotificationProviderCache(state.Providers.GetValueOrDefault("notifications")));
        return NativeSystemPanel.Notifications(state,QuietOptions with{Quiet=notificationQuiet},notificationQuietExpanded,windowsNotificationQuiet,notificationScheduleQuiet,notificationGameQuiet);
    }
    private Task PublishNotificationQuietPanel(string token)=>RefreshNotificationPanel(token,Volatile.Read(ref notificationPanelProvider)?.Value);
    private async Task RepublishNotificationQuiet(){
        string? token;lock(currentGate)token=currentKind=="@magic/notifications"?currentToken:null;
        if(token is not null)await PublishNotificationQuietPanel(token);
    }
    private async Task ChangeNotificationQuiet(string action,JsonElement args,JsonElement result,string token){
        await notificationPreferencesGate.WaitAsync(stop.Token);
        try{
            var next=NativeNotificationQuiet.Change(QuietOptions with{Quiet=notificationQuiet},action,args,result);
            // Only explicit interaction writes this small bounded local file;
            // schedule/game observations never save preferences or touch Windows.
            await Task.Run(()=>NativeNotificationPreferences.Save(deployment.DataDirectory,next),stop.Token);
            notificationQuietOptions=next;notificationQuiet=next.Quiet;
            await ui.InvokeAsync(()=>notificationQuietClock?.Configure(next));
            if(CurrentView.ValueKind==JsonValueKind.Object)await Publish(JsonObject.Create(CurrentView)!,stop.Token,projectionOnly:true);
            await PublishNotificationQuietPanel(token);
        }finally{notificationPreferencesGate.Release();}
    }
}
