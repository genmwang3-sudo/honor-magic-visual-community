using System.Windows.Threading;
namespace MagicCommunity;

internal interface INativeSnipSession : IDisposable { void Show(); }

// One STA exists only while capture/visible stickers need it. Start returns
// after the overlay has opened, not after the user's entire editing session.
internal sealed class NativeSnipService : IDisposable
{
    private sealed class Worker
    {
        internal readonly TaskCompletionSource<Dispatcher> Ready=new(TaskCreationOptions.RunContinuationsAsynchronously);
        internal readonly TaskCompletionSource Exit=new(TaskCreationOptions.RunContinuationsAsynchronously);
        internal readonly HashSet<INativeSnipSession> Views=[];
        internal INativeSnipSession? Editing;
    }
    private readonly object gate=new();
    private readonly HashSet<Worker> workers=[];
    private readonly Action<Exception>? report;
    private readonly CancellationTokenSource lifetime;
    private readonly Func<NativeSnipFrame> capture;
    private readonly Func<NativeSnipFrame,Action,Action,INativeSnipSession> create;
    private readonly Func<CancellationToken,Task<IDisposable>>? hideDock;
    private Worker? worker;
    private bool pending,disposed;
    internal bool Busy {get{lock(gate)return pending;}}
    internal bool HasWorker {get{lock(gate)return worker is not null;}}
    internal NativeSnipService(CancellationToken stop,Func<NativeSnipFrame>? capture=null,
        Func<NativeSnipFrame,Action,Action,INativeSnipSession>? create=null,Action<Exception>? report=null,Action<string,string>? notice=null,Action<NativeCaptureNotices.Capture>? saved=null,Func<CancellationToken,Task<IDisposable>>? hideDock=null)
    {
        this.hideDock=hideDock;
        lifetime=CancellationTokenSource.CreateLinkedTokenSource(stop);
        this.capture=capture??NativeSnipWindows.Capture;this.report=report;
        this.create=create??((frame,editingDone,empty)=>new NativeSnipSession(frame,editingDone,empty,lifetime.Token,notice:notice,saved:saved));
    }
    internal async Task<bool> Start(CancellationToken cancellation)
    {
        Worker current;
        lock(gate)
        {
            ObjectDisposedException.ThrowIf(disposed,this);cancellation.ThrowIfCancellationRequested();lifetime.Token.ThrowIfCancellationRequested();
            if(pending)throw new InvalidOperationException("截图仍在编辑，请先确认或取消当前截图。");
            current=worker??=CreateWorker();pending=true;
        }
        IDisposable? hold=null;
        void ReleaseDock()=>Interlocked.Exchange(ref hold,null)?.Dispose();
        try
        {
            var ui=await current.Ready.Task.WaitAsync(cancellation);
            if(hideDock is not null)
            {
                using var linked=CancellationTokenSource.CreateLinkedTokenSource(cancellation,lifetime.Token);
                hold=await hideDock(linked.Token);
            }
            return await ui.InvokeAsync(()=>
            {
                NativeSnipFrame? frame=null;INativeSnipSession? view=null;
                try
                {
                    cancellation.ThrowIfCancellationRequested();lifetime.Token.ThrowIfCancellationRequested();
                    frame=capture();
                    cancellation.ThrowIfCancellationRequested();lifetime.Token.ThrowIfCancellationRequested();
                    view=create(frame,()=>{ReleaseDock();EditingDone(current,view!);},()=>{ReleaseDock();Empty(current,view!);});
                    current.Views.Add(view);current.Editing=view;frame=null;
                    view.Show();return true;
                }
                catch
                {
                    frame?.Dispose();
                    if(view is not null){current.Views.Remove(view);if(current.Editing==view)current.Editing=null;view.Dispose();}
                    throw;
                }
            },DispatcherPriority.Normal,cancellation);
        }
        catch
        {
            ReleaseDock();
            lock(gate)if(ReferenceEquals(worker,current))pending=false;
            RetireIfIdle(current);throw;
        }
    }
    private Worker CreateWorker()
    {
        var current=new Worker();workers.Add(current);
        var thread=new Thread(()=>
        {
            nint before=0;
            try
            {
                before=NativeSnipWindows.SetThreadDpiAwarenessContext(new nint(-4));
                if(before==0)throw new InvalidOperationException("当前会话不支持精确的截图坐标。");
                var ui=Dispatcher.CurrentDispatcher;
                SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext(ui));
                ui.UnhandledException+=(_,args)=>
                {
                    if(args.Exception is OutOfMemoryException)return;
                    args.Handled=true;report?.Invoke(args.Exception);
                    if(current.Editing is {} active)active.Dispose();
                    else foreach(var view in current.Views.ToArray())view.Dispose();
                    RetireIfIdle(current);
                };
                current.Ready.TrySetResult(ui);
                using var cancellation=lifetime.Token.Register(()=>ui.BeginInvoke(new Action(()=>
                {
                    foreach(var view in current.Views.ToArray())view.Dispose();
                    if(current.Views.Count==0)ui.BeginInvokeShutdown(DispatcherPriority.Background);
                })));
                Dispatcher.Run();
            }
            catch(Exception error){current.Ready.TrySetException(error);}
            finally
            {
                foreach(var view in current.Views.ToArray())try{view.Dispose();}catch{}
                lock(gate)if(ReferenceEquals(worker,current)){worker=null;pending=false;}
                if(before!=0)NativeSnipWindows.SetThreadDpiAwarenessContext(before);
                current.Exit.TrySetResult();lock(gate)workers.Remove(current);
            }
        }){IsBackground=true,Name="Magic on-demand screenshot"};
        thread.SetApartmentState(ApartmentState.STA);thread.Start();return current;
    }
    private void EditingDone(Worker current,INativeSnipSession view)
    {
        lock(gate)if(ReferenceEquals(worker,current)&&current.Editing==view){current.Editing=null;pending=false;}
        RetireIfIdle(current);
    }
    private void Empty(Worker current,INativeSnipSession view)
    {
        current.Views.Remove(view);EditingDone(current,view);RetireIfIdle(current);
    }
    private void RetireIfIdle(Worker current)
    {
        _=current.Ready.Task.ContinueWith(task=>
        {
            if(!task.IsCompletedSuccessfully)return;
            var ui=task.Result;if(ui.HasShutdownStarted)return;
            ui.BeginInvoke(new Action(()=>
            {
                lock(gate)
                {
                    if(!ReferenceEquals(worker,current)||pending||current.Views.Count!=0)return;
                    worker=null;ui.BeginInvokeShutdown(DispatcherPriority.Background);
                }
            }),DispatcherPriority.ContextIdle);
        },CancellationToken.None,TaskContinuationOptions.ExecuteSynchronously,TaskScheduler.Default);
    }
    internal Task Stop()
    {
        Task finished;
        lock(gate)
        {
            finished=Task.WhenAll(workers.Select(w=>w.Exit.Task));
            if(disposed)return finished;disposed=true;
        }
        lifetime.Cancel();
        _=finished.ContinueWith(_=>lifetime.Dispose(),CancellationToken.None,TaskContinuationOptions.ExecuteSynchronously,TaskScheduler.Default);
        return finished;
    }
    public void Dispose()=>_ = Stop();
}
