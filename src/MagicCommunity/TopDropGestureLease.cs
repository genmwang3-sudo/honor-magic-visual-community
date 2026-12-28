namespace MagicCommunity;

// An OLE gesture can contain several revocable pretransfer attempts. Only a
// physical Drop locks the current attempt; leaving the intent zone does not
// forget the still-held gesture. No UI, file IO, clock or network in this policy.
internal sealed class TopDropGestureLease(string id,string[] paths)
{
    internal string Id {get;}=id;
    internal string[] Paths {get;}=(string[])paths.Clone();
    internal double X,Y;
    internal bool DropStarted,Ended,BlockedUntilExit;
    internal Attempt? Current {get;private set;}
    internal bool Committed=>Current?.CommitRequested==true;
    internal sealed class Attempt(long entered)
    {
        internal string Id {get;}=Guid.NewGuid().ToString("D");
        internal long Entered {get;}=entered;
        internal bool Canceled,CommitRequested;
        internal string? Job;
        internal Task? Preparing;
    }
    internal bool SamePaths(string[] other)=>Paths.SequenceEqual(other,StringComparer.OrdinalIgnoreCase);
    internal bool Owns(Attempt attempt)=>!Ended&&ReferenceEquals(Current,attempt)&&!attempt.Canceled;
    internal Attempt? EnterIntent(long now)
    {
        if(Ended||DropStarted||Committed||BlockedUntilExit)return null;
        return Current??=new Attempt(now);
    }
    internal Attempt? ExitIntent(bool failure=false)
    {
        if(Committed)return null;
        var previous=Current;Current=null;
        if(previous is not null)previous.Canceled=true;
        BlockedUntilExit=failure;
        return previous;
    }
    internal bool Prepared(Attempt attempt,string job)
    {
        // Even a stale begin needs its own returned ID for precise cancellation.
        attempt.Job=job;
        return Owns(attempt);
    }
    internal bool RequestCommit(Attempt attempt)
    {
        if(!Owns(attempt)||!DropStarted||attempt.Job is null)return false;
        if(attempt.CommitRequested)return false;
        attempt.CommitRequested=true;return true;
    }
    internal Attempt? End()
    {
        // OLE posts Leave after Drop, including while begin is still awaiting IO.
        if(DropStarted||Committed)return null;
        Ended=true;return ExitIntent();
    }
}

internal readonly record struct TopDropZone(double Left,double Top,double Right,double Scale)
{
    internal bool Intent(double x,double y)=>double.IsFinite(x)&&double.IsFinite(y)&&Scale>0
        &&x>Left+48*Scale&&x<Right-48*Scale&&y>=Top&&y<=Top+48*Scale;
    internal bool Catch(double x,double y)=>Intent(x,y)&&y<=Top+18*Scale;
    internal bool Hover(double x,double y)=>Intent(x,y)&&y<=Top+28*Scale;
}
