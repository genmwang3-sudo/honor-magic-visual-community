namespace MagicCommunity;
internal sealed partial class NativeSystemUiSession
{
    private NativeSnipService? screenSnip;
    private async Task HandleScreenSnipShortcut()
    {
        if(Volatile.Read(ref closing)!=0||stop.IsCancellationRequested||screenSnip?.Busy==true)return;
        try { await OpenNativeScreenSnip(null); }
        catch(OperationCanceledException) when(stop.IsCancellationRequested) { }
        catch(Exception error) when(error is not OutOfMemoryException)
        {
            log("native_screenshot_shortcut_error",new{type=error.GetType().Name});
            if(!stop.IsCancellationRequested)
                _=send(new{type="card-notice",title="截图未完成",text="未能打开截图，请稍后重试。"});
        }
    }
    private Task<bool> OpenNativeScreenSnip(string? token)=>NativeScreenSnip.Open(
        ()=>popups.CloseForScreenSnip(token,stop.Token),
        cancellation=>(screenSnip??=new NativeSnipService(stop.Token,report:error=>
        {
            log("native_screenshot_error",new{type=error.GetType().Name});
            _=send(new{type="card-notice",title="截图未完成",text="截图会话已关闭，请重试。"});
        },notice:(title,text)=>{_=ui.InvokeAsync(()=>send(new{type="card-notice",title,text})).Task.Unwrap();},
        saved:capture=>_=ui.InvokeAsync(()=>PublishSavedSnip(capture)).Task.Unwrap(),
        hideDock:ct=>NativeSnipDock.Acquire(send,ct))).Start(cancellation),stop.Token);
}
