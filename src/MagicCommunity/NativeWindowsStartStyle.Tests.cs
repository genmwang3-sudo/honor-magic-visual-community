using System.IO;
using System.Text.Json;

namespace MagicCommunity;

// Explicit review entry point; never discovers, opens or injects Start.
internal static partial class NativeWindowsStartStyleTests
{
    private const string Epoch = "0123456789abcdef0123456789abcdef";
    private static readonly NativeStartStyleTarget OwnedTarget = new(1234, 5678);
    private static JsonElement Brushes(double opacity) => JsonSerializer.SerializeToElement(new[] {
        new { slot="main-background", property="Background", brushType="Windows.UI.Xaml.Media.AcrylicBrush", valueSource="owned", effectiveOpacity=opacity, owned=true, verified=true }
    });
    private static NativeStartStyleReply Reply(NativeStartStyleRequest r) => new(r.Id,r.Seq,r.SessionEpoch,r.DesiredRevision,
        r.Operation=="apply"?r.DesiredRevision:0,r.Operation switch{"apply"=>"applied","clear"=>"cleared","stop"=>"stopped",_=>"attached"},
        r.Operation=="apply","owned",0,r.Operation=="query"?OwnedTarget:r.Target,10,r.Operation=="apply"?1:0,r.Operation=="apply"?1:0,
        Brushes(r.BackgroundOpacity),r.Operation is "clear" or "stop"?new(1,1,0,0,0):default);
    internal static async Task<object> Run()
    {
        var results=new List<object>();
        void Check(string name,bool pass){results.Add(new{name,pass});if(!pass)throw new InvalidOperationException(name);}
        var request=new NativeStartStyleRequest(Guid.NewGuid().ToString("N"),7,Epoch,9,"apply",OwnedTarget,"medium",.8);
        var valid=Reply(request);
        Check("exact identity and actual readback verify apply",NativeStartStyleStatus.Matches(request,valid,10));
        foreach(var bad in new[]{valid with{Id="other"},valid with{Seq=6},valid with{SessionEpoch=new('f',32)},
            valid with{DesiredRevision=8},valid with{AppliedRevision=8},valid with{Target=new(1234,5679)},valid with{RootGeneration=9},
            valid with{Applied=false},valid with{HResult=-1},valid with{MatchedCount=2},valid with{VerifiedCount=0},valid with{Phase="attached"},
            valid with{EffectiveBrushValues=Brushes(.4)},valid with{EffectiveBrushValues=JsonSerializer.SerializeToElement(new{echo=.8})},
            valid with{EffectiveBrushValues=JsonSerializer.SerializeToElement(new[]{new{owned=false,verified=true,effectiveOpacity=.8}})}})
            Check("reject stale or unverified apply "+results.Count,!NativeStartStyleStatus.Matches(request,bad,10));
        var query=request with{Operation="query",DesiredRevision=10,Target=default};
        Check("query accepts its own older applied revision",NativeStartStyleStatus.Matches(query,valid,10));
        Check("query rejects inconsistent applied revision",!NativeStartStyleStatus.Matches(query,valid with{DesiredRevision=8},10));
        foreach(string op in new[]{"clear","stop"})
        {
            var command=request with{Operation=op};var restored=Reply(command);
            Check(op+" requires matching successful terminal",NativeStartStyleStatus.Restored(command,restored,10));
            foreach(var bad in new[]{restored with{Target=new(999,5678)},restored with{HResult=-1},restored with{Phase="attached"},
                restored with{Phase="applied"},restored with{Applied=true},restored with{DesiredRevision=8},restored with{Seq=6},
                restored with{SessionEpoch=new('f',32)},restored with{RestoreOutcome=new(1,0,0,1,0)},restored with{RestoreOutcome=new(1,0,0,0,1)},
                restored with{RestoreOutcome=new(2,1,0,0,0)},restored with{RestoreOutcome=new(3,3,0,0,0)},restored with{RootGeneration=9}})
                Check(op+" rejects invalid restoration "+results.Count,!NativeStartStyleStatus.Restored(command,bad,10));
        }
        foreach(bool dark in new[]{false,true})foreach(var level in Enum.GetValues<SurfaceTranslucency>())
        {
            var palette=(System.Windows.Media.SolidColorBrush)new NativeWpfTheme(dark).MaterialBackground(level);
            var projected=NativeStartStyleProfile.For(level,dark);
            Check("same actual WPF material "+level+dark,projected.BackgroundOpacity==palette.Color.A/255d*palette.Opacity);
            Check("low explicitly yields to system policy "+level+dark,projected.SystemOriginal==(level==SurfaceTranslucency.Low));
        }
        var peer=new Peer();int connects=0;
        var model=new NativeWindowsStartStyleCoordinator(_=>{connects++;return Task.FromResult<INativeWindowsStartStyleTransport>(peer);},()=>OwnedTarget,_=>{});
        model.Configure(false,new("medium",.8));await model.Idle;Check("disabled creates no helper",connects==0);
        model.Configure(true,new("medium",.8));await model.Idle;
        Check("query before verified apply",model.State.Verified&&connects==1&&peer.Commands.Select(c=>c.Operation).SequenceEqual(new[]{"query","apply"}));
        int count=peer.Commands.Count;model.Configure(true,new("medium",.8));await model.Idle;
        Check("same preferences schedule nothing",peer.Commands.Count==count);
        model.Visible();await model.Idle;Check("already visible sample revalidates without initialize",peer.Commands.Count==count+2&&connects==1);
        ulong medium=model.State.AppliedRevision;model.Configure(true,new("high",.6));await model.Idle;
        Check("old medium applied query permits new high apply",peer.QueryAppliedRevisions.Last()==medium&&model.State.Verified&&peer.Commands.Last().Level=="high");
        model.Configure(false,new("high",.6));await model.Idle;
        Check("clear retains exactly one idle peer",model.State.Phase=="cleared"&&peer.Disposals==0&&peer.Commands.Last().Operation=="clear");
        count=peer.Commands.Count;model.Configure(false,new("medium",.7));await model.Idle;
        Check("inactive appearance does not repeat clear",peer.Commands.Count==count);
        model.Configure(true,new("medium",.8));await model.Idle;
        Check("reenable reuses same peer",connects==1&&model.State.Verified&&peer.Disposals==0);
        model.Configure(true,new("medium",1,true));await model.Idle;
        Check("solid policy clears overlay",model.State.Phase=="cleared"&&peer.Commands.Last().Operation=="clear");
        await model.DisposeAsync();await model.DisposeAsync();
        Check("final shutdown stop and dispose only once",model.State.Phase=="stopped"&&peer.Commands.Count(r=>r.Operation=="stop")==1&&peer.Disposals==1);

        var held=new TaskCompletionSource<NativeStartStyleReply>(TaskCreationOptions.RunContinuationsAsynchronously);NativeStartStyleRequest? first=null;
        peer=new Peer(r=>{if(r.Operation=="apply"&&first is null){first=r;return held.Task;}return Task.FromResult(Reply(r));});
        model=new(_=>Task.FromResult<INativeWindowsStartStyleTransport>(peer),()=>OwnedTarget,_=>{});
        model.Configure(true,new("medium",.8));await Wait(()=>first is not null);model.Configure(true,new("high",.6));
        Check("new desired revokes prior verification immediately",!model.State.Verified&&model.State.Phase=="pending");
        held.SetResult(Reply(first!));await model.Idle;
        Check("late apply cannot overwrite high",model.State.Verified&&peer.Commands.Last().Level=="high"&&model.State.DesiredRevision==2);await model.DisposeAsync();
        held=new(TaskCreationOptions.RunContinuationsAsynchronously);first=null;
        peer=new Peer(r=>{if(r.Operation=="apply"){first=r;return held.Task;}return Task.FromResult(Reply(r));});
        model=new(_=>Task.FromResult<INativeWindowsStartStyleTransport>(peer),()=>OwnedTarget,_=>{});
        model.Configure(true,new("medium",.8));await Wait(()=>first is not null);model.Configure(false,new("medium",.8));held.SetResult(Reply(first!));await model.Idle;
        peer.Emit(Reply(first!));Check("disable rejects late applied state",!model.State.Verified&&model.State.Phase=="cleared");
        await model.DisposeAsync();peer.Emit(Reply(first!));Check("late state cannot revive stopped",model.State.Phase=="stopped");

        peer=new Peer();var lostPeer=peer;
        peer.Respond=r=>{if(r.Operation=="apply"){lostPeer.Lose();throw new IOException("Owned disconnected after send");}return Task.FromResult(Reply(r));};
        model=new(_=>Task.FromResult<INativeWindowsStartStyleTransport>(peer),()=>OwnedTarget,_=>{});model.Configure(true,new("medium",.8));await model.Idle;
        Check("lost possible write explicitly leaves restore unconfirmed",model.State.Phase=="restore-unconfirmed"&&peer.Disposals==1);
        await model.DisposeAsync();Check("lost possible write never claims restored",model.State.Phase=="restore-unconfirmed");
        peer=new Peer();model=new(_=>Task.FromResult<INativeWindowsStartStyleTransport>(peer),()=>OwnedTarget,_=>{});
        model.Configure(true,new("medium",.8));await model.Idle;peer.Lose();
        Check("idle EOF revokes applied without poll",model.State.Phase=="restore-unconfirmed"&&!model.State.Verified);
        peer.Emit(Reply(peer.Commands.Last(r=>r.Operation=="apply")));
        Check("late applied event cannot revive a lost channel",model.State.Phase=="restore-unconfirmed"&&!model.State.Verified);
        await model.DisposeAsync();Check("EOF has no synthetic restore ack",model.State.Phase=="restore-unconfirmed");
        peer=new Peer(r=>Task.FromResult(Reply(r) with{Phase="attached"}));
        model=new(_=>Task.FromResult<INativeWindowsStartStyleTransport>(peer),()=>OwnedTarget,_=>{});model.Configure(true,new("medium",.8));await model.Idle;await model.DisposeAsync();
        Check("restore counters alone do not confirm stop",model.State.Phase=="restore-unconfirmed");
        peer=new Peer();model=new(_=>Task.FromResult<INativeWindowsStartStyleTransport>(peer),()=>null,_=>{});
        model.Configure(true,new("medium",.8));await model.Idle;Check("unconfirmed local identity never applies",model.State.Phase=="unavailable"&&peer.Commands.All(c=>c.Operation=="query"));await model.DisposeAsync();
        peer=new Peer(r=>Task.FromResult(Reply(r) with{Target=r.Operation=="query"?default:r.Target}));
        model=new(_=>Task.FromResult<INativeWindowsStartStyleTransport>(peer),()=>null,_=>{});model.Configure(true,new("medium",.8));await model.Idle;
        Check("no target waits for real event without poll",model.State.Phase=="no-target"&&peer.Commands.Count==1);await model.DisposeAsync();
        peer=new Peer(r=>Task.FromResult(r.Operation=="apply"&&r.Level=="high"?Reply(r) with{Applied=false,Phase="unsupported",AppliedRevision=r.DesiredRevision-1,MatchedCount=0,VerifiedCount=0}:Reply(r)));
        model=new(_=>Task.FromResult<INativeWindowsStartStyleTransport>(peer),()=>OwnedTarget,_=>{});model.Configure(true,new("medium",.8));await model.Idle;model.Configure(true,new("high",.6));await model.Idle;
        Check("old applied cannot mask unsupported new desired",!model.State.Verified&&model.State.Phase=="unsupported"&&model.State.DesiredRevision==2&&model.State.AppliedRevision==1);await model.DisposeAsync();
        peer=new Peer();var asyncPeer=peer;
        peer.Respond=r=>{if(r.Operation!="apply")return Task.FromResult(Reply(r));asyncPeer.Emit(Reply(r) with{RootGeneration=12});return Task.FromResult(Reply(r) with{Applied=false,Phase="attached",RootGeneration=11});};
        model=new(_=>Task.FromResult<INativeWindowsStartStyleTransport>(peer),()=>OwnedTarget,_=>{});model.Configure(true,new("medium",.8));await model.Idle;
        Check("new async readback wins over stale attached reply",model.State.Verified&&model.State.RootGeneration==12);
        peer.Respond=r=>Task.FromResult(Reply(r) with{RootGeneration=12});await model.DisposeAsync();
        return new{allPass=true,checks=results.Count,results,scope="Production coordinator and palette; in-memory owned peers only",actualStartOpened=false,targetInjected=false};
    }
    private static async Task Wait(Func<bool> ready){using var deadline=new CancellationTokenSource(TimeSpan.FromSeconds(3));while(!ready())await Task.Delay(5,deadline.Token);}
    private sealed class Peer:INativeWindowsStartStyleTransport
    {
        internal Func<NativeStartStyleRequest,Task<NativeStartStyleReply>>? Respond;private NativeStartStyleReply? applied;private bool lost;
        internal readonly List<NativeStartStyleRequest> Commands=[];internal readonly List<ulong> QueryAppliedRevisions=[];internal int Disposals;
        public string SessionEpoch=>Epoch;
        public event Action<NativeStartStyleReply>? StateChanged;public event Action<Exception>? Faulted;
        internal Peer(Func<NativeStartStyleRequest,Task<NativeStartStyleReply>>? respond=null)=>Respond=respond;
        internal void Emit(NativeStartStyleReply value)=>StateChanged?.Invoke(value);
        internal void Lose(){lost=true;Faulted?.Invoke(new IOException("Owned EOF"));}
        public async Task<NativeStartStyleReply> Exchange(NativeStartStyleRequest request,CancellationToken cancellation)
        {
            if(lost)throw new IOException("Owned EOF");Commands.Add(request);
            var reply=Respond is{} custom?await custom(request).WaitAsync(cancellation):Reply(request);
            if(request.Operation=="query"&&applied is{} old)reply=old with{Id=request.Id,Seq=request.Seq,SessionEpoch=request.SessionEpoch};
            if(request.Operation=="query")QueryAppliedRevisions.Add(reply.AppliedRevision);
            if(request.Operation=="apply"&&reply.Applied)applied=reply;if(request.Operation=="clear")applied=null;return reply;
        }
        public ValueTask DisposeAsync(){Disposals++;return ValueTask.CompletedTask;}
    }
}
