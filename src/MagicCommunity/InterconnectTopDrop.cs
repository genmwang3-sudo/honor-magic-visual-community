using System.Globalization;
using System.IO;
using System.Net.Http;
using System.Net.Http.Json;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Threading;

namespace MagicCommunity;

// Opt-in experiment. No receiver discovery, startup registration, WebView, file
// moves, global mouse hook or animation/position timer while the surface is idle.
internal sealed class InterconnectTopDrop : IDisposable
{
    internal static string? SessionDirectory;
    private readonly Dispatcher ui;
    private readonly InterconnectNativeSession connection;
    private readonly bool ownsConnection;
    private long appliedNotice;
    private string? knownInstance;
    private readonly CancellationTokenSource stop=new();
    private readonly TopDropSurface surface=new();
    private readonly DispatcherTimer intent;
    private bool ready,disposed;
    private readonly Func<long> now=()=>Environment.TickCount64;
    private event Action<bool>? ReadyChanged;
    private void SetReady(bool value){if(ready==value)return;ready=value;ReadyChanged?.Invoke(value);}
    private static Task WaitForRecovery(CancellationToken token)=>Task.Delay(TimeSpan.FromSeconds(6),token);
    private TopDropGestureLease? active;
    private CancellationTokenSource? lostResult;
    private int confirmedBeforeLoss;
    private string? lastResultJob,lastResultSignature;
    private readonly Dictionary<string,Task<object>> drops=new(StringComparer.Ordinal);
    private readonly HashSet<string> retired=new(StringComparer.Ordinal);
    private readonly Queue<string> retiredOrder=new();
    private bool CanTakeCurrent=>ready&&active is {DropStarted:false,Ended:false} gesture&&surface.IntentContains(new(gesture.X,gesture.Y));
    private void Retire(string id){if(retired.Add(id)){retiredOrder.Enqueue(id);while(retiredOrder.Count>64){string old=retiredOrder.Dequeue();retired.Remove(old);drops.Remove(old);}}}
    internal InterconnectTopDrop(string session,Dispatcher dispatcher,InterconnectNativeSession? shared=null)
    {
        ui=dispatcher;ownsConnection=shared is null;connection=shared??new InterconnectNativeSession(session);
        intent=new DispatcherTimer(TimeSpan.FromMilliseconds(60),DispatcherPriority.Input,(_,_)=>PrepareIfIntent(),ui);intent.Stop();
        connection.Changed+=ConnectionChanged;ApplyConnection(connection.Status);if(ownsConnection)connection.Start();
    }
    private Task<JsonElement> Call(string route,object payload)=>connection.Call(route,payload,stop.Token,TimeSpan.FromSeconds(8));
    private void ConnectionChanged(object? sender,InterconnectNativeSession.Notice notice)
    {
        if(disposed||ui.HasShutdownStarted)return;_=ui.InvokeAsync(()=>ApplyConnection(notice));
    }
    private void ApplyConnection(InterconnectNativeSession.Notice notice)
    {
        if(disposed||notice.Generation!=connection.Generation||notice.Sequence<appliedNotice)return;appliedNotice=notice.Sequence;
        if(knownInstance is not null&&notice.Instance is not null&&knownInstance!=notice.Instance)ReceiverChanged();
        knownInstance=notice.Instance??knownInstance;Update(notice.Snapshot);
    }
    private void Update(JsonElement state)
    {
        SetReady(state.GetProperty("ready").GetBoolean());
        if(state.TryGetProperty("job",out var job)&&job.ValueKind==JsonValueKind.Object&&active is {} gesture&&job.GetProperty("id").GetString()==gesture.Current?.Job)
        {
            string phase=job.GetProperty("state").GetString()??"";
            long size=job.GetProperty("size").GetInt64(),staged=job.GetProperty("staged").GetInt64();
            if(phase=="complete") {ShowResult(job,phase);Retire(gesture.Id);active=null;intent.Stop();}
            else if(phase is "failed" or "canceled"){
                ShowResult(job,phase);intent.Stop();
                if(gesture.DropStarted){Retire(gesture.Id);active=null;}
                else CancelIntent(gesture,true); // Still-held OLE can exit/re-enter.
            }
            else if(gesture.Committed){
                if(job.TryGetProperty("saved",out var saved)&&saved.ValueKind==JsonValueKind.Number&&saved.TryGetInt32(out int count)
                    &&count>confirmedBeforeLoss&&count<gesture.Paths.Length)confirmedBeforeLoss=count;
                surface.Progress(size==0?1:(double)staged/size);
            }
        }
        else if(active is null&&state.TryGetProperty("job",out var settled)&&settled.ValueKind==JsonValueKind.Object
            &&settled.GetProperty("id").GetString()==lastResultJob&&settled.GetProperty("state").GetString() is "complete" or "failed" or "canceled")
            ShowResult(settled,settled.GetProperty("state").GetString()!);
        // /settings/state has no job field. Only the authenticated events
        // snapshot can confirm that this batch is still being observed.
        if(active is not {Committed:true} pending)StopRecovery();
        else if(!ready)WatchResult(pending);
        else if(state.TryGetProperty("job",out var observed)){
            if(observed.ValueKind==JsonValueKind.Object&&observed.GetProperty("id").GetString()==pending.Current?.Job)
                StopRecovery();
            else WatchResult(pending);
        }
        if(active is {} held&&!held.Committed){
            if(!ready){CancelIntent(held);surface.ClosePortal();}
            else if(!held.DropStarted&&surface.IntentContains(new(held.X,held.Y))){held.EnterIntent(now());intent.Start();}
        }
    }
    private void StopRecovery()
    {
        var prior=lostResult;lostResult=null;prior?.Cancel();
    }
    private void WatchResult(TopDropGestureLease gesture)
    {
        if(lostResult is null)_=BoundMissingResult(gesture,lostResult=new CancellationTokenSource());
    }
    private async Task BoundMissingResult(TopDropGestureLease gesture,CancellationTokenSource wait)
    {
        // Only run after losing the local result channel. A live long copy
        // is governed by the broker's data and receipt deadlines.
        try{
            await WaitForRecovery(wait.Token);
            if(disposed||lostResult!=wait||active!=gesture||!gesture.Committed)return;
            lastResultJob=gesture.Current?.Job;lastResultSignature=null;
            Retire(gesture.Id);active=null;intent.Stop();
            surface.Result(confirmedBeforeLoss>0?"partial":"unknown",confirmedBeforeLoss,gesture.Paths.Length,
                "电脑接收端连接中断，请先在手机核对文件，勿重复发送。");
        }catch(OperationCanceledException)when(wait.IsCancellationRequested){}
        finally{if(lostResult==wait)lostResult=null;wait.Dispose();}
    }
    private void ShowResult(JsonElement job,string phase)
    {
        string? outcome=job.TryGetProperty("outcome",out var result)&&result.ValueKind==JsonValueKind.String?result.GetString():null;
        int Count(string name)=>job.TryGetProperty(name,out var value)&&value.TryGetInt32(out int count)&&count is >=0 and <=16?count:0;
        int confirmed=Count("confirmed"),unknown=Count("unknown"),notSaved=Count("notSaved");
        string? detail=job.TryGetProperty("message",out var text)&&text.ValueKind==JsonValueKind.String?text.GetString():null;
        if(detail?.Length>512||detail?.Any(char.IsControl)==true)detail=null;
        string signature=phase+"|"+outcome+"|"+confirmed+"|"+unknown+"|"+notSaved+"|"+detail;
        if(lastResultJob==job.GetProperty("id").GetString()&&lastResultSignature==signature)return;
        lastResultJob=job.GetProperty("id").GetString();lastResultSignature=signature;
        if(outcome is "complete" or "partial" or "unknown" or "not_saved")surface.Result(outcome,confirmed,confirmed+unknown+notSaved,detail);
        else surface.Finish(phase=="complete"); // Old receiver without outcome.
    }
    private static string[] Paths(JsonElement packet)
    {
        var paths=packet.GetProperty("paths").EnumerateArray().Select(x=>x.GetString()??"").ToArray();
        if(paths.Length is <1 or >16||paths.Any(p=>!Path.IsPathFullyQualified(p)||p.StartsWith(@"\\",StringComparison.Ordinal)))throw new InvalidDataException("仅支持最多16个普通本地文件。");
        return paths;
    }
    private object Status(string id)=>new{tracked=active?.Id==id&&!active.Ended,ready=active?.Id==id&&CanTakeCurrent,accepted=false};
    internal Task<object> Handle(JsonElement packet)
    {
        ui.VerifyAccess();
        if(disposed)return Task.FromResult<object>(new{tracked=false,ready=false,accepted=false});
        string action=packet.GetProperty("action").GetString()??"",id=packet.GetProperty("drag").GetString()??"";
        if(!Guid.TryParseExact(id,"D",out _))throw new InvalidDataException("拖拽标识无效。");
        Point point=new(packet.GetProperty("x").GetDouble(),packet.GetProperty("y").GetDouble());
        if(!double.IsFinite(point.X)||!double.IsFinite(point.Y))throw new InvalidDataException("拖拽坐标无效。");
        if(action=="drop"&&drops.TryGetValue(id,out var previousDrop))return previousDrop;
        if(retired.Contains(id))return Task.FromResult<object>(new{tracked=false,ready=false,accepted=false});
        if(action=="enter"||action=="drop"&&active?.Id!=id)
        {
            if(active is {DropStarted:true})return Task.FromResult<object>(new{tracked=false,ready=false,accepted=false});
            var paths=Paths(packet);
            if(active?.Id==id){if(!active.SamePaths(paths))return Task.FromResult<object>(new{tracked=false,ready=false,accepted=false});}
            else{Leave();lastResultJob=null;lastResultSignature=null;active=new(id,paths);surface.Position(point);}
        }
        if(active is not {} gesture||gesture.Id!=id)return Task.FromResult<object>(new{tracked=false,ready=false,accepted=false});
        if(action=="leave"){Leave();return Task.FromResult<object>(Status(id));}
        if(action=="uncertain"){if(gesture.DropStarted||gesture.Committed)surface.Pending();return Task.FromResult<object>(Status(id));}
        if(action=="enter"||action=="move"){
            Move(gesture,point);return Task.FromResult<object>(Status(id));
        }
        if(action=="drop"){
            string[] supplied=Paths(packet);
            if(!ready||gesture.DropStarted||!surface.CatchContains(point)||!gesture.SamePaths(supplied)){Leave();return Task.FromResult<object>(new{tracked=false,ready=false,accepted=false});}
            gesture.X=point.X;gesture.Y=point.Y;
            var attempt=gesture.Current??gesture.EnterIntent(now());
            if(attempt is null)return Task.FromResult<object>(new{tracked=true,ready=false,accepted=false});
            gesture.DropStarted=true;intent.Stop();
            // Release feedback belongs to the accepted physical gesture. Only the
            // broker and the phone's saved receipt can confirm its eventual result.
            surface.SetPoint(point);surface.Absorb();
            var work=Drop(gesture,attempt);drops[id]=work;return work;
        }
        throw new InvalidDataException("未知的承接操作。");
    }
    private void Move(TopDropGestureLease gesture,Point point)
    {
        if(gesture.DropStarted||gesture.Ended)return;
        gesture.X=point.X;gesture.Y=point.Y;surface.SetPoint(point);
        if(!ready||!surface.IntentContains(point)){CancelIntent(gesture);surface.ClosePortal();return;}
        var attempt=gesture.EnterIntent(now());
        if(attempt is null)return;
        intent.Start();
        if(surface.CatchContains(point)&&attempt.Preparing is not null&&now()-attempt.Entered>=220)surface.Open();
        else surface.Approach(point);
    }
    private void PrepareIfIntent()
    {
        if(active is not {DropStarted:false,Ended:false} gesture||!ready||gesture.Current is not {} attempt){intent.Stop();return;}
        if(!surface.IntentContains(new(gesture.X,gesture.Y))){CancelIntent(gesture);return;}
        long elapsed=now()-attempt.Entered;
        if(elapsed<120)return;
        attempt.Preparing??=Prepare(gesture,attempt);
        if(elapsed>=220){if(gesture.Owns(attempt)&&surface.CatchContains(new(gesture.X,gesture.Y)))surface.Open();intent.Stop();}
    }
    internal (string Channel, string Label)? MenuTarget()
    {
        if (disposed || !ready) return null;
        var state = connection.Status.Snapshot;
        if (!state.TryGetProperty("ready", out var enabled) || enabled.ValueKind != JsonValueKind.True ||
            !state.TryGetProperty("sendTarget", out var peer) || peer.ValueKind != JsonValueKind.Object ||
            !peer.TryGetProperty("channel", out var id) || id.ValueKind != JsonValueKind.String ||
            id.GetString() is not string channel || !Guid.TryParseExact(channel,"D",out _)) return null;
        return (channel, peer.TryGetProperty("name", out var name) && name.ValueKind == JsonValueKind.String
            ? name.GetString()! : "已配对手机");
    }

    internal async Task SendFromMenu(string channel, string[] paths)
    {
        ui.VerifyAccess();
        if (MenuTarget()?.Channel != channel)
            throw new InvalidOperationException("设备已断开或连接已更新，请重新选择。");
        if (active != null) throw new InvalidOperationException("当前有文件正在传输，请稍后再试。");
        if (!GetCursorPos(out var point)) throw new InvalidOperationException("暂时无法定位发送提示，请重试。");
        surface.Position(new(point.X,point.Y));
        var gesture = new TopDropGestureLease(Guid.NewGuid().ToString("D"),paths);
        var attempt = gesture.EnterIntent(now())!;
        lastResultJob=null; lastResultSignature=null;
        gesture.DropStarted=true;
        active=gesture;
        surface.Pending();
        await Drop(gesture, attempt, channel);
        if(!gesture.Committed&&MenuTarget()?.Channel!=channel)
            throw new InvalidOperationException("手机连接已中断，未提交发送。请确认手机已开启顶部接收，重新选择设备。");
    }

    private async Task Prepare(TopDropGestureLease gesture,TopDropGestureLease.Attempt attempt,string? channel=null)
    {
        try {
            var result=channel is null
                ? await Call("/begin",new{paths=gesture.Paths,drag=attempt.Id})
                : await Call("/menu-begin",new{paths=gesture.Paths,drag=attempt.Id,channel});
            if(!gesture.Prepared(attempt,result.GetProperty("job").GetProperty("id").GetString()!))await Cancel(attempt);
        }catch(Exception){if(active==gesture&&gesture.Owns(attempt)){CancelIntent(gesture,true);surface.Finish(false);}}
    }
    private async Task<object> Drop(TopDropGestureLease gesture,TopDropGestureLease.Attempt attempt,string? channel=null)
    {
        attempt.Preparing??=Prepare(gesture,attempt,channel);
        try {
            await attempt.Preparing.WaitAsync(TimeSpan.FromSeconds(8),stop.Token);
            if(active!=gesture||!gesture.RequestCommit(attempt)){if(active==gesture){CancelIntent(gesture,true);Retire(gesture.Id);active=null;surface.Finish(false);}return new{tracked=false,ready=false,accepted=false};}
            confirmedBeforeLoss=0;
            if(channel is null)await Call("/commit",new{id=attempt.Job,drag=attempt.Id});
            else await Call("/menu-commit",new{id=attempt.Job,drag=attempt.Id,channel});
            return new{tracked=true,ready=false,accepted=true};
        }catch(Exception error){
            // A transport timeout after commit is ambiguous: keep this exact job
            // locked until its authoritative event arrives; never create a copy.
            bool rejected=error is HttpRequestException request&&request.StatusCode is {} code&&(int)code is >=400 and <500;
            bool uncertain=attempt.CommitRequested&&!rejected;
            if(uncertain&&active==gesture){surface.Pending();return new{tracked=true,ready=false,accepted=true,pending=true};}
            if(active==gesture){StopRecovery();attempt.CommitRequested=false;CancelIntent(gesture,true);Retire(gesture.Id);active=null;surface.Finish(false);}
            return new{tracked=false,ready=false,accepted=false};
        }
    }
    // Called only when the trusted receiver instance/credential changed, not on
    // a recoverable stream interruption. A vanished broker cannot acknowledge an
    // old commit: unlock explicitly without replaying or claiming cancellation.
    internal void ReceiverChanged()
    {
        ui.VerifyAccess();SetReady(false);intent.Stop();StopRecovery();lastResultJob=null;lastResultSignature=null;
        if(active is not {} gesture)return;
        if(gesture.DropStarted||gesture.Committed){Retire(gesture.Id);active=null;surface.Uncertain();}
        else{CancelIntent(gesture);surface.ClosePortal();}
    }
    private void CancelIntent(TopDropGestureLease gesture,bool failure=false)
    {
        intent.Stop();var attempt=gesture.ExitIntent(failure);if(attempt is not null)_=Cancel(attempt);
    }
    private void Leave()
    {
        intent.Stop();if(active is not {} gesture||gesture.DropStarted||gesture.Committed)return;
        var attempt=gesture.End();Retire(gesture.Id);active=null;surface.ClosePortal();if(attempt is not null)_=Cancel(attempt);
    }
    private async Task Cancel(TopDropGestureLease.Attempt attempt){try{await Call("/cancel",new{id=attempt.Job,drag=attempt.Id});}catch(Exception){} }
    public void Dispose()
    {
        if(disposed)return;disposed=true;Leave();intent.Stop();StopRecovery();stop.Cancel();connection.Changed-=ConnectionChanged;if(ownsConnection)connection.Dispose();surface.Close();stop.Dispose();
    }

    // A test-only native surface, not a second Community desktop. The normal
    // integration receives OLE messages from the real native toolbar instead.
    internal static int RunTrial(string session)
    {
        var application=new Application{ShutdownMode=ShutdownMode.OnMainWindowClose};
        new NativeWpfTheme().ApplyInteractions(application.Resources);
        application.Resources.MergedDictionaries.Add(new ResourceDictionary{Source=new Uri("/MagicCommunity;component/ScrollbarStyles.xaml",UriKind.Relative)});
        var controller=new AppController(Path.Combine(Path.GetFullPath(session),"settings-ui"));
        using var host=InterconnectServiceHost.ForRoot(controller.Root);host.Attach(session);
        var control=new CommunitySettingsWindow(controller,null,host){Title="Magic 视界社区版 v0.7.9r4 · 独立互联验收"};control.Navigate("互联");
        var sensors=new List<TopDropSensor>();
        void RefreshSensors(){foreach(var sensor in sensors)sensor.Close();sensors=host.TopDrop is {} coordinator?TopDropSensor.Create(coordinator):[];}
        host.CoordinatorChanged+=RefreshSensors;RefreshSensors();
        control.Closed+=(_,_)=>{host.CoordinatorChanged-=RefreshSensors;foreach(var sensor in sensors)sensor.Close();};
        application.MainWindow=control;application.Run(control);return 0;
    }

    // Standalone acceptance entry: a 3-DIP sensor at each display top, expanded
    // only during a real file OLE drag. No all-screen input interception/hook.
    private sealed class TopDropSensor : Window
    {
        private readonly InterconnectTopDrop owner;
        private string? drag;private string[] paths=[];
        internal TopDropSensor(InterconnectTopDrop owner){this.owner=owner;Width=1;Height=3;WindowStyle=WindowStyle.None;ResizeMode=ResizeMode.NoResize;AllowsTransparency=true;Background=new SolidColorBrush(Color.FromArgb(1,0,0,0));Topmost=true;ShowActivated=false;ShowInTaskbar=false;AllowDrop=true;
            SourceInitialized+=(_,_)=>{var hwnd=new WindowInteropHelper(this).Handle;SetWindowLongPtr(hwnd,-20,GetWindowLongPtr(hwnd,-20)|(nint)0x08000080);};
            DragEnter+=async(_,e)=>{if(!e.Data.GetDataPresent(DataFormats.FileDrop)||!e.AllowedEffects.HasFlag(DragDropEffects.Copy)){e.Effects=DragDropEffects.None;e.Handled=true;return;}
                paths=(string[])e.Data.GetData(DataFormats.FileDrop);drag=Guid.NewGuid().ToString("D");Height=48;
                var result=await owner.Handle(Packet("enter",drag,paths));e.Effects=owner.CanTakeCurrent?DragDropEffects.Copy:DragDropEffects.None;e.Handled=true;};
            DragOver+=async(_,e)=>{if(drag is null){e.Effects=DragDropEffects.None;return;}await owner.Handle(Packet("move",drag,paths));e.Effects=owner.CanTakeCurrent?DragDropEffects.Copy:DragDropEffects.None;e.Handled=true;};
            DragLeave+=async(_,_)=>{if(drag is {} id){drag=null;await owner.Handle(Packet("leave",id,paths));}Height=3;};
            Drop+=(_,e)=>{e.Effects=DragDropEffects.None;e.Handled=true;if(drag is not {} id)return;drag=null;
                if(e.Data.GetDataPresent(DataFormats.FileDrop)){
                    paths=(string[])e.Data.GetData(DataFormats.FileDrop);var task=owner.Handle(Packet("drop",id,paths));
                    // Keep OLE's synchronous acknowledgment but continue pumping
                    // UI/IPC, as the real toolbar IDropTarget does.
                    if(!task.IsCompleted){var frame=new DispatcherFrame();task.GetAwaiter().OnCompleted(()=>frame.Continue=false);Dispatcher.PushFrame(frame);}
                    var result=JsonSerializer.SerializeToElement(task.GetAwaiter().GetResult());
                    e.Effects=result.GetProperty("accepted").GetBoolean()?DragDropEffects.Copy:DragDropEffects.None;
                }Height=3;};
        }
        private static JsonElement Packet(string action,string drag,string[] paths){GetCursorPos(out var p);return JsonSerializer.SerializeToElement(new{action,drag,paths,x=p.X,y=p.Y});}
        internal static List<TopDropSensor> Create(InterconnectTopDrop owner)
        {
            var result=new List<TopDropSensor>();EnumDisplayMonitors(0,0,(nint monitor,nint dc,ref NativeRect bounds,nint data)=>{
                var window=new TopDropSensor(owner);window.Show();uint dpi=GetDpiForWindow(new WindowInteropHelper(window).Handle);double scale=dpi/96.0;
                window.Left=bounds.Left/scale;window.Top=bounds.Top/scale;window.Width=(bounds.Right-bounds.Left)/scale;window.Height=3;
                SetWindowPos(new WindowInteropHelper(window).Handle,new nint(-1),bounds.Left,bounds.Top,bounds.Right-bounds.Left,Math.Max(3,(int)(3*scale)),0x0010);result.Add(window);return true;
            },0);return result;
        }
    }

    private sealed class TopDropSurface : Window
    {
        private readonly PortalDrawing drawing;
        private DispatcherTimer? dismiss;
        private DispatcherOperation? hide;
        private NativeRect monitor;
        private double scale=1;
        private bool holdingCatch,closed;
        internal TopDropSurface()
        {
            drawing=new PortalDrawing(HideAfterFrame);
            Width=1;Height=1;WindowStyle=WindowStyle.None;ResizeMode=ResizeMode.NoResize;AllowsTransparency=true;Background=Brushes.Transparent;Topmost=true;ShowActivated=false;ShowInTaskbar=false;IsHitTestVisible=false;Content=drawing;
            SourceInitialized+=(_,_)=>{var hwnd=new WindowInteropHelper(this).Handle;SetWindowLongPtr(hwnd,-20,GetWindowLongPtr(hwnd,-20)|(nint)0x080000A0);};
        }
        private void CancelDismiss(){dismiss?.Stop();dismiss=null;}
        private void DismissNotice(object? sender,EventArgs e){if(sender==dismiss)ClosePortal();}
        private void ShowContent()
        {
            hide?.Abort();hide=null;
            if(!closed&&!IsVisible&&monitor.Right>monitor.Left)Show();
        }
        // Transparent pixels still leave a visible topmost HWND. Let WPF finish
        // its rendering pass, then hide only if no new content superseded it.
        private void HideAfterFrame()
        {
            if(closed||!IsVisible||hide is not null)return;
            hide=Dispatcher.InvokeAsync(()=>{
                hide=null;
                if(!closed&&drawing.Idle&&IsVisible)Hide();
            },DispatcherPriority.Loaded);
        }
        internal void Position(Point point)
        {
            if(closed)return;
            holdingCatch=false;CancelDismiss();
            System.Windows.Automation.AutomationProperties.SetHelpText(drawing,"");
            GetMonitorInfo(MonitorFromPoint(new NativePoint((int)point.X,(int)point.Y),2),out var info);monitor=info.Monitor;
            // Resolve the monitor DPI without showing an empty window for a
            // drag outside the intent zone or a menu request still validating.
            var hwnd=new WindowInteropHelper(this).EnsureHandle();
            SetWindowPos(hwnd,new nint(-1),monitor.Left,monitor.Top,monitor.Right-monitor.Left,160,0x0010);scale=GetDpiForWindow(hwnd)/96.0;
            Height=150;Width=(monitor.Right-monitor.Left)/scale;SetWindowPos(hwnd,new nint(-1),monitor.Left,monitor.Top,monitor.Right-monitor.Left,(int)(150*scale),0x0010);
            drawing.Reset((point.X-monitor.Left)/scale);
            HideAfterFrame();
        }
        private TopDropZone Zone=>new(monitor.Left,monitor.Top,monitor.Right,scale);
        internal bool IntentContains(Point point)=>Zone.Intent(point.X,point.Y);
        internal bool CatchContains(Point point)=>Zone.Catch(point.X,point.Y);
        internal bool HoverContains(Point point)=>Zone.Hover(point.X,point.Y);
        internal void SetPoint(Point point){if(!closed)drawing.Move((point.X-monitor.Left)/scale);}
        internal void Approach(Point point)
        {
            if(closed)return;
            // Keep the proximity cue in the hover margin, never a release
            // instruction outside the actual 18-DIP OLE drop target.
            if(holdingCatch&&HoverContains(point)){
                if(!CatchContains(point))drawing.Glow(.56);
                return;
            }
            holdingCatch=false;CancelDismiss();
            double proximity=Math.Clamp(1-(point.Y-monitor.Top)/(48*scale),0,1);
            drawing.Glow(.20+.36*proximity);ShowContent();
        }
        internal void Open(){if(closed)return;holdingCatch=true;CancelDismiss();drawing.Glow(1);ShowContent();}
        internal void ClosePortal(){if(closed)return;holdingCatch=false;CancelDismiss();drawing.Open(0);}
        internal void Uncertain()=>ShowNotice("连接已重建，请核对手机文件",1.4);
        internal void Pending()=>ShowNotice("等待手机确认",null);
        internal void Absorb(){if(closed)return;holdingCatch=false;CancelDismiss();drawing.Release();ShowContent();}
        internal void Progress(double value){if(!closed)drawing.TrackProgress(value);}
        internal void Finish(bool success)=>ShowNotice(success?"已保存到手机":"已撤销或发送未完成",1.4);
        internal void Result(string outcome,int confirmed,int total,string? detail)
        {
            string text=outcome switch{"complete"=>"已保存到手机","partial"=>"已确认 "+confirmed+"/"+total+" · 部分成功","unknown"=>"保存确认未知 · 勿重发",_=>"文件未保存"};
            ShowNotice(text,outcome is "partial" or "unknown"?3:1.4,detail);
        }
        private void ShowNotice(string text,double? seconds,string? detail=null)
        {
            if(closed)return;
            holdingCatch=false;CancelDismiss();
            System.Windows.Automation.AutomationProperties.SetHelpText(drawing,detail??text);
            drawing.Notice(text);
            if(seconds.HasValue)dismiss=new DispatcherTimer(TimeSpan.FromSeconds(seconds.Value),DispatcherPriority.Background,DismissNotice,Dispatcher);
            ShowContent();
        }
        protected override void OnClosed(EventArgs e)
        {
            closed=true;CancelDismiss();hide?.Abort();hide=null;drawing.Stop();base.OnClosed(e);
        }
    }

    // The drawing is input-transparent. OLE owns the hot zone and the receiver
    // owns delivery status. No active frame callbacks after a pose settles.
    private sealed class PortalDrawing(Action onIdle) : FrameworkElement
    {
        private const double ReleaseDuration = .36;
        private static LinearGradientBrush Gradient(bool vertical, params (double Offset, uint Argb)[] stops)
        {
            var brush = new LinearGradientBrush { StartPoint = new(0,0), EndPoint = vertical ? new(0,1) : new(1,0) };
            foreach (var (offset,argb) in stops)
                brush.GradientStops.Add(new GradientStop(Color.FromArgb((byte)(argb>>24),(byte)(argb>>16),(byte)(argb>>8),(byte)argb), offset));
            brush.Freeze();
            return brush;
        }
        private static Pen Stroke(Brush brush, double width)
        {
            var pen = new Pen(brush,width) { LineJoin=PenLineJoin.Round, StartLineCap=PenLineCap.Round, EndLineCap=PenLineCap.Round };
            pen.Freeze();
            return pen;
        }
        private static Geometry PathData(string path)
        {
            var shape=Geometry.Parse(path);
            shape.Freeze();
            return shape;
        }

        private static readonly Brush Glass=Gradient(true,(0,0xfa102137),(.57,0xfb172e48),(1,0xf62b5371));
        private static readonly Brush Light=Gradient(false,(0,0x0060cbff),(.26,0xff85dfff),(.50,0xfff2ffff),(.74,0xff94f8ed),(1,0x0060ede6));
        private static readonly Brush Tile=Gradient(true,(0,0xfff2ffff),(1,0xff96efff));
        private static readonly Pen Rim=Stroke(Gradient(false,(0,0x005bb9ff),(.16,0xf46bc7ff),(.38,0xffe1f8ff),(.63,0xff9bddff),(.83,0xe86deddb),(1,0x004ed6cc)),1.25);
        private static readonly Pen Shade=Stroke((Brush)new SolidColorBrush(Color.FromArgb(34,10,34,55)).GetAsFrozen(),4);
        private static readonly Pen Chevron=Stroke(Tile,1.8);
        private static readonly Pen Arrow=Stroke((Brush)new SolidColorBrush(Color.FromRgb(22,64,101)).GetAsFrozen(),1.55);
        private static readonly Geometry Sheet=PathData("M -5,-9 L 1,-9 7,-3 7,6 Q 7,9 4,9 L -5,9 Q -8,9 -8,6 L -8,-6 Q -8,-9 -5,-9 Z");
        private static readonly Geometry Fold=PathData("M 1,-9 L 1,-5 Q 1,-3 3,-3 L 7,-3 Z");
        private static readonly Geometry Up=PathData("M -3.8,2.3 L -.5,-1 2.8,2.3 M -.5,-.6 L -.5,5.6");
        private static readonly Geometry Tip=PathData("M -5,2 L 0,-2 5,2");
        private static readonly Typeface NoticeFace=new("Segoe UI");
        private static readonly Typeface HintFace=new(new FontFamily("Microsoft YaHei UI"),FontStyles.Normal,FontWeights.SemiBold,FontStretches.Normal);
        private double x, targetX, amount, target, releaseTime=ReleaseDuration, releasedFrom;
        // Leave the pointer and the Explorer drag image a clear lane. Switch
        // sides only across a band so jitter at the boundary cannot flip the label.
        private const double CaptionLeft=-57, CaptionRight=72;
        private double bias, targetBias;
        private bool rendering;
        private TimeSpan last;
        private string? message;
        private FormattedText? caption, hint;
        private double captionDpi, hintDpi;
        internal double Progress { get; private set; }
        internal bool Idle => !rendering && target==0 && amount==0 && releaseTime>=ReleaseDuration;

        internal void Reset(double position)
        {
            Stop();
            bias=targetBias=position<162 ? CaptionRight : CaptionLeft;
            x=targetX=position; amount=target=Progress=0; releaseTime=ReleaseDuration;
            SetMessage(null); InvalidateVisual();
        }
        internal void Move(double position)
        {
            if (targetX==position) return;
            targetX=position;
            if (position<162) targetBias=CaptionRight;
            else if (position>238) targetBias=CaptionLeft;
            if (amount>0 || target>0 || releaseTime<ReleaseDuration) Animate();
            else { x=targetX; bias=targetBias; }
        }
        internal void Glow(double strength) { SetMessage(null); Open(strength); }
        internal void Open(double strength)
        {
            if (target==strength) return;
            if (strength>0) releaseTime=ReleaseDuration;
            target=strength; Animate();
        }
        internal void Release()
        {
            SetMessage(null);
            releasedFrom=Math.Max(.52,amount);
            releaseTime=0; target=0; amount=0;
            Animate();
        }
        internal void Notice(string text) { SetMessage(text); Open(.58); }
        internal void TrackProgress(double value) => Progress=Math.Clamp(value,0,1);
        private void SetMessage(string? value)
        {
            if (message==value) return;
            message=value; caption=null; InvalidateVisual();
        }
        private void Animate()
        {
            if (rendering) return;
            rendering=true; last=TimeSpan.MinValue; CompositionTarget.Rendering+=Frame;
        }
        internal void Stop()
        {
            if (!rendering) return;
            CompositionTarget.Rendering-=Frame; rendering=false;
        }
        private void Frame(object? sender, EventArgs args)
        {
            if (args is not RenderingEventArgs frame || !rendering || frame.RenderingTime==last) return;
            double dt=last==TimeSpan.MinValue ? 1/60d : Math.Clamp((frame.RenderingTime-last).TotalSeconds,0,1);
            last=frame.RenderingTime;
            if (!SystemParameters.ClientAreaAnimation) dt=1;
            amount+=(target-amount)*(1-Math.Exp(-23*dt));
            // Bound trailing distance even if the drag crosses a monitor in one frame.
            x=targetX+Math.Clamp((x-targetX)*Math.Exp(-32*dt),-26,26);
            bias+=(targetBias-bias)*(1-Math.Exp(-25*dt));
            releaseTime=Math.Min(ReleaseDuration,releaseTime+dt);
            if (Math.Abs(target-amount)<.001 && (target==0 || (Math.Abs(targetX-x)<.1 && Math.Abs(targetBias-bias)<.1)) && releaseTime>=ReleaseDuration)
            {
                amount=target; x=targetX; bias=targetBias; Stop();
                if (target==0) SetMessage(null);
            }
            InvalidateVisual();
            if (Idle) onIdle();
        }
        private static double Ease(double t)
        {
            t=Math.Clamp(t,0,1);
            return t*t*(3-2*t);
        }
        // An open contour lets the fill meet the screen edge without a border
        // running across its top. Both shoulders share a horizontal tangent.
        private static Geometry Lip(double w,double h)
        {
            var shape=new StreamGeometry();
            using(var c=shape.Open())
            {
                c.BeginFigure(new(-w,0),true,false);
                c.BezierTo(new(-.67*w,0),new(-.81*w,h),new(-.36*w,h),true,true);
                c.LineTo(new(.36*w,h),true,true);
                c.BezierTo(new(.81*w,h),new(.67*w,0),new(w,0),true,true);
            }
            shape.Freeze();
            return shape;
        }
        protected override void OnRender(DrawingContext dc)
        {
            base.OnRender(dc);
            if (ActualWidth<=0) return;
            double dpi=VisualTreeHelper.GetDpi(this).PixelsPerDip;
            if (message is not null)
            {
                if (caption is null || captionDpi!=dpi)
                {
                    captionDpi=dpi;
                    caption=new FormattedText(message,CultureInfo.CurrentUICulture,FlowDirection.LeftToRight,NoticeFace,12,Brushes.White,dpi);
                }
                double width=caption.Width+26;
                double left=Math.Clamp(x-width/2,0,Math.Max(0,ActualWidth-width));
                dc.PushOpacity(Math.Min(1,amount/.4));
                dc.DrawRoundedRectangle(Glass,Rim,new Rect(left,16,width,caption.Height+12),14,14);
                dc.DrawText(caption,new Point(left+13,22));
                dc.Pop();
                return;
            }
            bool dropping=releaseTime<ReleaseDuration;
            double open=dropping ? releasedFrom : amount;
            if (open<.001) return;
            // Approach shows the direction only. The caption can appear only
            // after the existing catch-zone dwell signal, never from proximity.
            double approach=1-Math.Pow(1-Math.Min(1,open/.58),2);
            double latch=Ease((open-.56)/.41);
            double lift=dropping ? Ease((releaseTime-.045)/.20) : 0;
            double dip=dropping ? 3*Ease(releaseTime/.05)*(1-lift) : 0;
            double inset=Math.Min(ActualWidth/2,104);
            double cx=Math.Clamp(x+bias*latch*(1-lift),inset,ActualWidth-inset);
            double restWidth=Math.Min(44+41*approach+46*latch,Math.Max(1,Math.Min(cx,ActualWidth-cx)-3));
            double height=(24*approach+22*latch)*(1-lift)+dip;
            double widthNow=restWidth*(1-.62*lift);
            dc.PushTransform(new TranslateTransform(cx,0));
            if (height>1)
            {
                dc.PushOpacity(Ease(open/.20)*(1-Ease((lift-.75)/.25)));
                var lip=Lip(widthNow,height);
                dc.DrawGeometry(null,Shade,lip);
                dc.DrawGeometry(Glass,Rim,lip);
                double center=height*.49+1-Math.Max(0,bias/CaptionRight)*latch*2;
                double sheetAlpha=dropping ? Math.Max(latch,Ease(releaseTime/.05)) : (target==1 ? latch : 0);
                if (sheetAlpha<1 && center>4)
                {
                    dc.PushOpacity(1-sheetAlpha);
                    dc.PushTransform(new TranslateTransform(0,center));
                    dc.DrawGeometry(null,Chevron,Tip);
                    dc.Pop(); dc.Pop();
                }
                if (sheetAlpha>0)
                {
                    if (hint is null || hintDpi!=dpi)
                    {
                        hintDpi=dpi;
                        hint=new FormattedText("松开发送",CultureInfo.CurrentUICulture,FlowDirection.LeftToRight,HintFace,14,Brushes.White,dpi);
                    }
                    double label=latch*(dropping ? 1-Ease(releaseTime/.11) : 1);
                    if (label>0)
                    {
                        dc.PushOpacity(label);
                        dc.DrawText(hint,new Point(12-hint.Width/2,center-hint.Height/2+3*(1-label)));
                        dc.Pop();
                    }
                    dc.PushOpacity(sheetAlpha);
                    dc.PushTransform(new TranslateTransform(-(hint.Width/2+4)*label,center-15*lift));
                    dc.DrawGeometry(Tile,null,Sheet);
                    dc.DrawGeometry(Brushes.CadetBlue,null,Fold);
                    dc.DrawGeometry(null,Arrow,Up);
                    dc.Pop(); dc.Pop();
                }
                dc.Pop();
            }
            // The last glint vanishes independently of the transfer. Only a
            // later phone acknowledgement is allowed to show success.
            double glint=16+14*latch+29*lift;
            double lead=Math.Clamp(targetX-cx,-widthNow*.68,widthNow*.68);
            dc.PushOpacity(Ease(open/.20)*(dropping ? 1-Ease((releaseTime-.20)/.16) : 1));
            dc.DrawRoundedRectangle(Light,null,new Rect(lead-glint,0,glint*2,2.8),1.4,1.4);
            dc.Pop(); dc.Pop();
        }
    }

    [StructLayout(LayoutKind.Sequential)]private struct NativePoint{public int X,Y;public NativePoint(int x,int y){X=x;Y=y;}}
    [StructLayout(LayoutKind.Sequential)]private struct NativeRect{public int Left,Top,Right,Bottom;}
    [StructLayout(LayoutKind.Sequential)]private struct MonitorInfo{public int Size;public NativeRect Monitor,Work;public uint Flags;}
    private delegate bool MonitorCallback(nint monitor,nint dc,ref NativeRect bounds,nint data);
    private static bool GetMonitorInfo(nint monitor,out MonitorInfo info){info=new(){Size=Marshal.SizeOf<MonitorInfo>()};return GetMonitorInfoW(monitor,ref info);}
    [DllImport("user32.dll")]private static extern bool GetCursorPos(out NativePoint point);
    [DllImport("user32.dll")]private static extern nint MonitorFromPoint(NativePoint point,uint flags);
    [DllImport("user32.dll")]private static extern bool GetMonitorInfoW(nint monitor,ref MonitorInfo info);
    [DllImport("user32.dll")]private static extern bool EnumDisplayMonitors(nint dc,nint clip,MonitorCallback callback,nint data);
    [DllImport("user32.dll")]private static extern uint GetDpiForWindow(nint hwnd);
    [DllImport("user32.dll",EntryPoint="GetWindowLongPtrW")]private static extern nint GetWindowLongPtr(nint hwnd,int index);
    [DllImport("user32.dll",EntryPoint="SetWindowLongPtrW")]private static extern nint SetWindowLongPtr(nint hwnd,int index,nint value);
    [DllImport("user32.dll")]private static extern bool SetWindowPos(nint hwnd,nint after,int x,int y,int width,int height,uint flags);
}
