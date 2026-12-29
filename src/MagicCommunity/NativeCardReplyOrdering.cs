namespace MagicCommunity;

// Hold unsolicited layout snapshots only until the matching mutation reply has
// been sent. The reply already contains the committed layout; no animation can
// delay or roll back the transaction. Data-only card events are not held.
internal sealed class NativeCardReplyOrdering
{
    private readonly object gate = new();
    private int depth;
    private bool pending;
    private readonly HashSet<FolderScope> folders=[];
    internal const int FolderBudgetMilliseconds=1800;
    internal static bool Applies(string? operation, string? kind) =>
        operation == "card-action" && kind is "create" or "remove";
    internal static bool BoundedFolder(string? operation,string? kind)=>operation=="folder-action"&&kind=="dissolve";
    internal FolderScope EnterFolder(string board,string folder,LayoutState state,Action flush)
    {
        var scope=new FolderScope(this,board,folder,flush);
        // Confirmation and file IO may be long. Only watch here; do not hold
        // unrelated layout snapshots before the actual commit removes it.
        lock(gate)if(state.Boards.Any(b=>b.Id==board&&b.Boxes.Any(f=>f.Id==folder))){scope.Phase=FolderPhase.Registered;folders.Add(scope);}
        return scope;
    }
    internal void ObserveFolders(LayoutState state)
    {
        lock(gate)foreach(var scope in folders){
            var board=state.Boards.FirstOrDefault(b=>b.Id==scope.Board);
            // A removed display is topology, not evidence of this dissolve.
            if(scope.Phase!=FolderPhase.Registered||board is null||board.Boxes.Any(f=>f.Id==scope.Folder))continue;
            scope.Phase=FolderPhase.Holding;depth++;
            try{scope.Deadline=new Timer(_=>scope.Expire(),null,FolderBudgetMilliseconds,Timeout.Infinite);}
            catch(Exception error)when(error is not OutOfMemoryException){scope.Phase=FolderPhase.Expired;depth--;}
        }
    }
    private bool FinishFolder(FolderScope scope)
    {
        lock(gate){
            if(scope.Phase is not (FolderPhase.Registered or FolderPhase.Holding))return false;
            bool motion=scope.Phase==FolderPhase.Holding;
            folders.Remove(scope);scope.Phase=FolderPhase.ReplyFinished;
            scope.Deadline?.Dispose();scope.Deadline=null;
            // Seal the permission and release the hold atomically. The reply
            // is now authoritative; a slow/broken pipe cannot extend a hold.
            // Its pending flush is posted after Send (or Send failure).
            if(motion)scope.FlushPending=Exit();
            return motion;
        }
    }
    private void ReleaseFolder(FolderScope scope,bool expired)
    {
        bool flush=false;
        lock(gate){
            if(expired&&scope.Phase!=FolderPhase.Holding||!expired&&scope.Phase==FolderPhase.Disposed)return;
            bool held=scope.Phase==FolderPhase.Holding;folders.Remove(scope);
            scope.Phase=expired?FolderPhase.Expired:FolderPhase.Disposed;
            scope.Deadline?.Dispose();scope.Deadline=null;
            if(held)flush=Exit();
            flush|=scope.FlushPending;scope.FlushPending=false;
        }
        if(flush)scope.Flush();
    }
    internal enum FolderPhase { Registered,Holding,Expired,ReplyFinished,Disposed }
    internal sealed class FolderScope(NativeCardReplyOrdering owner,string board,string folder,Action flush):IDisposable
    {
        internal readonly string Board=board,Folder=folder;
        internal FolderPhase Phase=FolderPhase.Disposed;
        internal bool FlushPending;
        internal Timer? Deadline;
        internal void Flush()=>flush();
        internal void Expire()=>owner.ReleaseFolder(this,true);
        internal bool FinishReply()=>owner.FinishFolder(this);
        public void Dispose()=>owner.ReleaseFolder(this,false);
    }
    internal void Enter() { lock (gate) depth++; }
    internal bool DeferSnapshot()
    {
        lock (gate) { if (depth == 0) return false; pending = true; return true; }
    }
    internal bool Exit()
    {
        lock (gate)
        {
            if (depth == 0) throw new InvalidOperationException("Card reply lease already released.");
            if (--depth != 0 || !pending) return false;
            pending = false; return true;
        }
    }
}
