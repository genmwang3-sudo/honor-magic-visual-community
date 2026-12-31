using System.Text.Json;
using static MagicCommunity.NativeSystemPanel;

namespace MagicCommunity;

// Reuses window/media/system publications. Two one-shot callbacks per attempt:
// sample an eligible process, then verify two seconds of CPU/I/O quiet. No sweep.
// Soft-frozen processes (EcoQoS + very-low memory priority) are restored the
// moment they leave the minimized background set, are disabled, or on exit.
internal sealed class ExternalAppMemoryScheduler : IDisposable
{
    private const int MaxSoftFrozen = 512;
    private readonly object gate=new();
    private readonly ExternalAppMemoryPolicy policy=new();
    private readonly ExternalAppMemoryPlatform platform;
    private readonly Func<bool> saver;
    private readonly Action<string,object> log;
    private readonly System.Threading.Timer timer;
    private readonly Dictionary<(int Pid,long Created),ExternalMemoryTarget> softFrozen=[];
    private bool closed,pressure,paused=true;
    private string pauseReason="awaiting-system-state",lastState="";
    private double? memoryLoad;
    private long nextBatch,probeDue;
    private (ExternalMemoryTarget Target,ExternalMemorySample Sample)? pending;
    internal ExternalAppMemoryScheduler(string installation,Func<bool> saver,Action<string,object> log)
    {
        platform=new(installation);this.saver=saver;this.log=log;
        timer=new(_=>Tick(),null,Timeout.Infinite,Timeout.Infinite);
    }
    internal int SoftFrozenCount { get { lock(gate) return softFrozen.Count; } }
    internal void SeedSoftFrozenForTest(ExternalMemoryTarget target)
    {
        lock(gate)
        {
            var key=(target.Pid,target.Created);
            if(softFrozen.Count<MaxSoftFrozen||softFrozen.ContainsKey(key))
                softFrozen[key]=target;
        }
    }
    internal void SetEnabled(bool enabled)
    {
        List<ExternalMemoryTarget>? toRestore=null;
        lock(gate)
        {
            if(closed)return;
            policy.SetEnabled(enabled);
            if(!enabled)
            {
                pending=null;
                if(softFrozen.Count>0){toRestore=[..softFrozen.Values];softFrozen.Clear();}
            }
            Arm();
        }
        RestoreTargets(toRestore,"disabled");
    }
    internal static string PauseReason(JsonElement snapshot,JsonElement media)=>
        Flag(snapshot,"windowsTruncated")?"incomplete-window-snapshot":Flag(snapshot,"windowMoving")?"window-moving":Flag(snapshot,"uacPending")?"uac-pending":
        !Flag(media,"available")?"media-status-unavailable":Array(media,"sessions").Any(s=>Number(s,"status")==4)?"media-playing":"";
    private void Record(string phase,object detail){try{log(phase,detail);}catch(Exception e)when(e is not OutOfMemoryException){}}
    private void RestoreTargets(List<ExternalMemoryTarget>? targets,string trigger)
    {
        if(targets is null||targets.Count==0)return;
        foreach(var target in targets)
        {
            try
            {
                if(platform.TryRestoreSoftFreeze(target,out bool ecoQosRestored,out bool memoryPriorityRestored))
                    Record("external_memory_restored",new{pid=target.Pid,trigger,ecoQosRestored,memoryPriorityRestored});
            }
            catch(Exception e)when(e is not OutOfMemoryException){}
        }
    }
    private void State(string phase,long? deadline=null)
    {
        string key=$"{phase}:{policy.Enabled}:{policy.Count}:{policy.PendingCount}:{pressure}:{softFrozen.Count}";if(key==lastState)return;lastState=key;
        Record("external_memory_state",new{enabled=policy.Enabled,phase,minimizedProcesses=policy.Count,pendingCandidates=policy.PendingCount,softFrozenCount=softFrozen.Count,pressure,systemMemoryLoadPercent=memoryLoad,waitMs=deadline is {} due?Math.Max(0,due-Environment.TickCount64):(long?)null});
    }
    internal void Observe(JsonElement snapshot,JsonElement system,JsonElement media)
    {
        List<ExternalMemoryTarget>? toRestore=null;
        lock(gate){
            if(closed||!policy.Enabled)return;
            memoryLoad=system.ValueKind==JsonValueKind.Object&&system.TryGetProperty("memoryLoadPercent",out var value)&&value.ValueKind==JsonValueKind.Number?value.GetDouble():null;
            pressure=memoryLoad>=85;
            bool truncated=Flag(snapshot,"windowsTruncated");
            // Missing media state is a conservative pause, including providers
            // disabled by the user. Do not subscribe to an extra media provider.
            pauseReason=PauseReason(snapshot,media);paused=pauseReason.Length!=0;
            var targets=new List<ExternalMemoryTarget>();
            foreach(var row in Array(snapshot,"windows").Take(512)){
                if(!long.TryParse(Text(row,"processCreated"),out long created)||!long.TryParse(Text(row,"hwnd"),out long hwnd))continue;
                var target=new ExternalMemoryTarget((int)Number(row,"pid"),created,Text(row,"executable"),hwnd,Flag(row,"minimized"),Flag(row,"focused"));
                try{if(!platform.Excluded(target))targets.Add(target);}catch(Exception e)when(e is ArgumentException or System.IO.IOException or NotSupportedException){}
            }
            policy.Observe(targets,Environment.TickCount64);
            // Always restore soft-frozen apps immediately when they return to foreground or exit,
            // even if scheduling is currently paused (e.g. dragging window or entering fullscreen).
            if(softFrozen.Count>0)
            {
                if(truncated)
                {
                    foreach(var t in targets)
                    {
                        if((!t.Minimized||t.Focused)&&softFrozen.Remove((t.Pid,t.Created),out var frozen))
                            (toRestore??=[]).Add(frozen);
                    }
                }
                else
                {
                    foreach(var kv in softFrozen.Where(kv=>!policy.Tracks(kv.Key.Pid,kv.Key.Created)).ToArray())
                    {
                        softFrozen.Remove(kv.Key);
                        (toRestore??=[]).Add(kv.Value);
                    }
                }
            }
            if(pending is {} active&&(!policy.Contains(active.Target)||paused))pending=null;
            Arm();
        }
        RestoreTargets(toRestore,"foreground-or-exited");
    }
    private void Arm()
    {
        if(closed)return;
        if(!policy.Enabled||paused){timer.Change(Timeout.Infinite,Timeout.Infinite);State(!policy.Enabled?"disabled":pauseReason);return;}
        if(PureNaturalNative.IsFullscreenBusy()){pending=null;timer.Change(Timeout.Infinite,Timeout.Infinite);State("fullscreen");return;}
        if(saver()){pending=null;timer.Change(Timeout.Infinite,Timeout.Infinite);State("power-saver");return;}
        if(pending is not null){State("sampling");return;}
        var deadline=policy.Deadline(pressure);
        if(deadline is {} due&&Math.Max(due,nextBatch)<=Environment.TickCount64&&!platform.UserIdle()){
            State("waiting-user-idle");
            timer.Change(30_000,Timeout.Infinite);
            return;
        }
        State(deadline is null?(policy.Count>0?"cycle-complete":"no-eligible-minimized-windows"):"waiting-minimized",deadline);
        timer.Change(deadline is null?Timeout.Infinite:(int)Math.Clamp(Math.Max(deadline.Value,nextBatch)-Environment.TickCount64,1,int.MaxValue),Timeout.Infinite);
    }
    private void Tick()
    {
        lock(gate){
            if(closed||!policy.Enabled||paused)return;
            long now=Environment.TickCount64;
            // Consume this event when interaction/power blocks it. A later
            // provider publication may re-arm; never poll GetLastInputInfo.
            if(saver()){pending=null;State("power-saver");return;}
            if(PureNaturalNative.IsFullscreenBusy()){pending=null;State("fullscreen");return;}
            if(!platform.UserIdle()){pending=null;State("waiting-user-idle");return;}
            try{
                if(pending is {} active){
                    if(now<probeDue){timer.Change((int)Math.Clamp(probeDue-now,1,int.MaxValue),Timeout.Infinite);return;}
                    pending=null;
                    if(policy.Contains(active.Target)){
                        policy.Consume(active.Target,now);
                        var outcome=platform.TrySoftFreezeTrim(active.Target,active.Sample);
                        if(outcome.Success&&(outcome.EcoQosApplied||outcome.MemoryPriorityApplied))
                        {
                            var key=(active.Target.Pid,active.Target.Created);
                            if(softFrozen.Count<MaxSoftFrozen||softFrozen.ContainsKey(key))
                                softFrozen[key]=active.Target;
                        }
                        Record("external_memory_attempt",new{pid=active.Target.Pid,success=outcome.Success,reason=outcome.Reason,ecoQosApplied=outcome.EcoQosApplied,memoryPriorityApplied=outcome.MemoryPriorityApplied,softFrozenCount=softFrozen.Count,workingSetBefore=active.Sample.WorkingSet,workingSetAfter=outcome.Success?outcome.After.WorkingSet:active.Sample.WorkingSet,workingSetDeltaBytes=outcome.Success?(long)active.Sample.WorkingSet-(long)outcome.After.WorkingSet:0,privateBytesBefore=active.Sample.PrivateBytes,privateBytesAfter=outcome.Success?outcome.After.PrivateBytes:active.Sample.PrivateBytes,systemMemoryLoadPercent=memoryLoad});
                    }
                    nextBatch=now+300_000;
                }else if(now>=nextBatch&&policy.Next(now,pressure) is {} target){
                    var sample=platform.Sample(target);
                    if(sample is {} value&&value.WorkingSet>=ExternalAppMemoryPolicy.MinimumWorkingSet){pending=(target,value);probeDue=now+ExternalAppMemoryPolicy.ProbeMs;State("sampling");timer.Change((int)ExternalAppMemoryPolicy.ProbeMs,Timeout.Infinite);return;}
                    Record("external_memory_skipped",new{pid=target.Pid,reason=sample.HasValue?"working-set-below-threshold":"identity-or-status-unavailable",workingSet=sample?.WorkingSet});
                    policy.Consume(target,now);nextBatch=now+300_000;
                }
            }catch(Exception e)when(e is not OutOfMemoryException){if(pending is {} value)policy.Consume(value.Target,now);pending=null;nextBatch=now+ExternalAppMemoryPolicy.BackoffMs;Record("external_memory_unavailable",new{type=e.GetType().Name});}
            Arm();
        }
    }
    public void Dispose()
    {
        List<ExternalMemoryTarget>? toRestore=null;
        lock(gate)
        {
            if(closed)return;
            closed=true;
            pending=null;
            policy.SetEnabled(false);
            if(softFrozen.Count>0){toRestore=[..softFrozen.Values];softFrozen.Clear();}
            timer.Dispose();
        }
        RestoreTargets(toRestore,"shutdown");
    }
}
