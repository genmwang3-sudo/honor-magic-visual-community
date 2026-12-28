using System.Text.Json;
using System.Text.Json.Nodes;
using static MagicCommunity.NativeSystemPanel;

namespace MagicCommunity;

internal sealed partial class NativeSystemUiSession
{
    // Current popup only; no queue, timer or state retained after an action.
    private string? notificationClearingToken;
    private long notificationPanelEpoch;

    private async Task<bool> BeginNotificationClear(string token)
    {
        JsonObject busy;
        lock(currentGate)
        {
            if(currentToken!=token||currentKind!="@magic/notifications"||currentPanel is null||
                notificationClearingToken is not null||Volatile.Read(ref closing)!=0||stop.IsCancellationRequested)return false;
            notificationClearingToken=token;++notificationPanelEpoch;
            busy=currentPanel.Data.DeepClone().AsObject();busy["notificationClearing"]=true;
            foreach(var row in busy["rows"]!.AsArray())
            {
                string id=row!["id"]!.GetValue<string>();
                if(id=="clear"||id.StartsWith("dismiss:",StringComparison.Ordinal))row["enabled"]=false;
                // Native buttons default to active=false/value=0. Omit only
                // those defaults so pending metadata cannot inflate a frame
                // already accepted near the unchanged 192 KiB transport cap.
                if(row["control"]?.GetValue<string>()=="button"){
                    if(row["active"] is JsonValue active&&active.TryGetValue<bool>(out var on)&&!on)row.AsObject().Remove("active");
                    if(row["value"] is JsonValue value&&value.TryGetValue<double>(out var number)&&number==0)row.AsObject().Remove("value");
                }
            }
        }
        try
        {
            var accepted=JsonSerializer.SerializeToElement(await popups.Update(JsonSerializer.SerializeToElement(new{token,data=busy}),stop.Token));
            if(Flag(accepted,"accepted"))lock(currentGate)
                if(currentToken==token&&currentKind=="@magic/notifications"&&notificationClearingToken==token&&
                    Volatile.Read(ref closing)==0&&!stop.IsCancellationRequested)return true;
            EndNotificationClear(token);return false;
        }
        catch{EndNotificationClear(token);throw;}
    }
    private void EndNotificationClear(string token)
    {
        lock(currentGate)if(notificationClearingToken==token)
        {
            notificationClearingToken=null;
            if(currentToken==token)++notificationPanelEpoch;
        }
    }
}
