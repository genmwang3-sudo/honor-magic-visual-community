using System.Text.Json;
using System.Text.Json.Nodes;
namespace MagicCommunity;

// Normal constructed test shell for the linked production input coordinator.
// No product UI session/backend/window is created. Dependencies are explicit.
internal sealed partial class NativeSystemUiSession
{
    internal sealed class Hints { internal sealed record Values(bool InputMethod);internal Values Committed=new(true); }
    internal sealed class Demand { internal readonly List<bool> Applied=[];internal Func<bool,Task>? BeforeReply;internal async Task SetInputFeedbackDemand(bool value,CancellationToken token){token.ThrowIfCancellationRequested();Applied.Add(value);if(BeforeReply is { } reply)await reply(value);} }
    private readonly Hints notificationHints=new();
    private readonly Demand presentation=new();
    private readonly Task[] work=[];
    private JsonElement view=JsonSerializer.SerializeToElement(new{configurationRevision=0,flyouts=new{enabled=true}});
    private JsonElement CurrentView=>view;
    private void log(string name,object details)=>throw new InvalidOperationException("Unexpected linked coordinator error: "+name);
    internal bool Initialize(bool preference,bool master=true){notificationHints.Committed=new(preference);return InitialInputFeedbackDemand(master);}
    internal void Preference(bool value)=>notificationHints.Committed=new(value);
    internal List<bool> Applied=>presentation.Applied;
    internal void OnApply(Func<bool,Task>? action)=>presentation.BeforeReply=action;
    internal Task Reconcile(bool master,long revision){var next=new JsonObject{["configurationRevision"]=revision,["flyouts"]=new JsonObject{["enabled"]=master}};return SyncInputFeedbackDemand(CancellationToken.None,ReadInputFeedbackMaster(next));}
    internal Task Malformed(){var next=new JsonObject{["configurationRevision"]="invalid",["flyouts"]=new JsonObject{["enabled"]="invalid"}};return SyncInputFeedbackDemand(CancellationToken.None,ReadInputFeedbackMaster(next));}
}
