using System.Diagnostics;
using System.IO;
using System.Text.Json;
using System.Windows;

namespace MagicCommunity;

internal sealed partial class NativeSystemUiSession
{
    internal async Task OpenSoundRecorder()
    {
        if(!await applicationActivation.WaitAsync(0,stop.Token))return;
        try{
            await Task.Run(()=>{
                try{OpenApplication("Microsoft.WindowsSoundRecorder_8wekyb3d8bbwe!App");}
                catch(System.ComponentModel.Win32Exception){OpenUri("ms-voicerecorder:");}
            },stop.Token);
        }finally{applicationActivation.Release();}
    }
}

public sealed partial class CompositionDesktopRuntime
{
    private CardUsage? usage;
    private CardBattery? battery;
    private CardRecorder? recorder;
    private bool batteryShown,usageShown,recorderShown;
    private int pendingTools,toolCommand;
    private bool toolsSending;
    private const int PowerBit=1,UsageBit=2,RecorderBit=4;

    internal static string? ToolType(string? kind)=>kind switch{
        "recorder-stop" or "recorder-pause" or "recorder-resume" or
        "recorder-toggle" or "recorder-folder" or "recorder-open" or "recorder-mic-settings"=>"system.recorder",
        "usage-retry" or "usage-disable"=>"system.screen-time",
        "countdown-edit" or "countdown-background" or "countdown-reset" or
        "countdown-clear" or "countdown-ultra" or "countdown-mist"=>"system.countdown",
        _=>null
    };
    internal static bool HasTool(LayoutState state,string type,string? except=null)
    {
        foreach(var board in state.Boards)
            if(board.Cards is {} cards)foreach(var card in cards)
                if(card.Type==type&&card.Id!=except)return true;
        return false;
    }

    private void DemandTools(string[] types)
    {
        if(preview||disposed)return;
        batteryShown=types.Contains("system.battery");
        recorderShown=types.Contains("system.recorder");
        usageShown=types.Contains("system.screen-time");
        if(batteryShown&&battery==null){battery=new();battery.Changed+=()=>ToolChanged(PowerBit);}
        battery?.Demand(batteryShown);
        if(recorderShown&&recorder==null){recorder=new();recorder.Changed+=()=>ToolChanged(RecorderBit);}
        recorder?.Demand(recorderShown);
        if(recorder?.Recording==true&&!HasTool(controller.State,"system.recorder"))StopRemovedRecorder();
        bool installed=HasTool(controller.State,"system.screen-time");
        if(installed&&usage==null){
            string local=Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData,Environment.SpecialFolderOption.DoNotVerify);
            if(Path.IsPathFullyQualified(local)){
                usage=new(Path.Combine(local,"MagicCommunity"));
                usage.Changed+=()=>ToolChanged(UsageBit);
            }
        }
        usage?.Demand(usageShown,installed);
    }

    // At most one queued drain and one in-flight write, including during pipe backpressure.
    private void ToolChanged(int bit)
    {
        if(disposed||!connected||ui.HasShutdownStarted||Interlocked.Or(ref pendingTools,bit)!=0)return;
        ui.BeginInvoke(new Action(DrainTools));
    }
    private async void DrainTools()
    {
        if(toolsSending||disposed)return;
        toolsSending=true;
        try{
            while(!disposed&&connected&&!stop.IsCancellationRequested){
                int flags=Interlocked.Exchange(ref pendingTools,0);
                if(flags==0)break;
                if((flags&PowerBit)!=0&&batteryShown)await Send(new{type="battery-power",data=battery!.Projection});
                if((flags&UsageBit)!=0&&usageShown)await Send(new{type="screen-usage",data=usage!.Projection});
                if((flags&RecorderBit)!=0&&recorderShown)await Send(new{type="recorder-data",data=recorder!.Projection});
            }
        }catch(Exception e)when(e is IOException or OperationCanceledException or ObjectDisposedException){}
        finally{toolsSending=false;}
    }

    internal static DesktopCard RequireTool(Board board,string id,string kind,bool visible)
    {
        var card=DesktopCards.Require(board,id);
        if(!visible||card.Type!=ToolType(kind)||board.Grid?.Placements.ContainsKey(DesktopCards.Key(card))!=true)
            throw new LayoutEditException("卡片已变化或不可见。");
        return card;
    }

    private async Task ToolAction(string board,string kind,JsonElement request)
    {
        if(preview)throw new LayoutEditException("预览不访问设备或修改设置。");
        if(Interlocked.Exchange(ref toolCommand,1)!=0)throw new LayoutEditException("上一项卡片操作尚未结束。");
        try{
            string id=Text(request,"cardId");
            long revision=request.GetProperty("revision").GetInt64();
            DesktopCard Current(){
                if(disposed||stop.IsCancellationRequested||controller.State.Revision!=revision)
                    throw new LayoutEditException("布局已变化，请重试。");
                return RequireTool(Board(board),id,kind,visible.Contains(board));
            }
            if(kind.StartsWith("countdown-",StringComparison.Ordinal)&&kind!="countdown-edit"){
                var file=await ui.InvokeAsync(()=>{
                    Current();
                    if(controller.Store.ReadOnly)throw new LayoutEditException("桌面布局当前只读。");
                    if(kind!="countdown-background")return null;
                    var picker=new Microsoft.Win32.OpenFileDialog{Title="选择倒数日背景",CheckFileExists=true,
                        Filter="静态图片|*.png;*.jpg;*.jpeg;*.bmp",Multiselect=false};
                    return picker.ShowDialog()==true?picker.FileName:null;
                });
                if(kind=="countdown-background"&&file is null)return;
                var asset=file is null?null:await Task.Run(()=>CountdownArtwork.Import(controller.Root,file),stop.Token);
                await ui.InvokeAsync(()=>{
                    var source=Current().Settings;
                    var next=kind=="countdown-reset"?null:asset??CardCountdown.Background(source)
                        ??throw new LayoutEditException("请先选择背景。");
                    var preset=asset is not null?CardCountdown.Appearance(source):kind["countdown-".Length..];
                    var settings=CardCountdown.Validate(CardCountdown.WithBackground(source,next,preset),true);
                    controller.Commit(state=>DesktopCards.Require(state.Boards.Single(b=>b.Id==board),id).Settings=settings,
                        next==null?"已恢复默认背景。":"倒数日背景已更新。");
                });
                return;
            }
            await ui.InvokeAsync(()=>{
                var card=Current();
                switch(kind){
                    case "countdown-edit":
                        if(controller.Store.ReadOnly)throw new LayoutEditException("桌面布局当前只读。");
                        if(CardCountdown.Edit(card.Settings) is {} settings){
                            Current();
                            controller.Commit(state=>DesktopCards.Configure(state.Boards.Single(b=>b.Id==board),id,settings),"倒数日已更新。");
                        }
                        break;
                    case "recorder-stop":
                    case "recorder-pause":
                    case "recorder-resume":
                    case "recorder-toggle":
                        var capture=recorder??throw new LayoutEditException("录音服务尚未就绪。");
                        if(!request.TryGetProperty("recorderVersion",out var stamp)||stamp.ValueKind!=JsonValueKind.Number||
                            !stamp.TryGetInt64(out var expected))break;
                        if(kind!="recorder-toggle"){capture.Control(kind,expected);break;}
                        if(!capture.CanStart(expected))break;
                        if(!Ask("开始录音","使用默认麦克风录音并保存到“文档”下的录音文件夹？可右键卡片打开该文件夹。离开当前页面后会继续录音，最长 6 小时。"))return;
                        Current();
                        if(capture.CanStart(expected))capture.Toggle(true);
                        break;
                    case "usage-retry":
                    case "usage-disable":
                        var tracker=usage??throw new LayoutEditException("统计服务尚未就绪。");
                        if(kind=="usage-disable"){tracker.SetEnabled(false);break;}
                        if(tracker.Enabled){tracker.Retry();break;}
                        if(!Ask("开启屏幕使用时长","仅在社区版运行且保留这张卡片时，按前台应用名、类别和小时在本机统计使用时长。切页后继续统计，不记录窗口标题。可随时停用。"))return;
                        Current();
                        tracker.SetEnabled(true);
                        break;
                }
            });
            if(kind is "recorder-folder" or "recorder-open" or "recorder-mic-settings"){
                try{
                    if(kind=="recorder-folder"){
                        var capture=recorder??throw new InvalidOperationException();
                        await Task.Run(capture.OpenFolder,stop.Token);
                    }else if(kind=="recorder-open"){
                        var system=independentSystem??throw new InvalidOperationException();
                        await system.OpenSoundRecorder().WaitAsync(TimeSpan.FromMilliseconds(1500),stop.Token);
                    }else await Task.Run(()=>Process.Start(new ProcessStartInfo("ms-settings:privacy-microphone"){UseShellExecute=true})?.Dispose(),stop.Token);
                }catch(Exception e)when(e is not (OutOfMemoryException or OperationCanceledException)){
                    await Send(new{type="card-notice",title="录音",text=kind=="recorder-folder"?"无法打开录音文件夹。":kind=="recorder-open"?"未能确认打开 Windows 录音机。":"无法打开麦克风设置。"});
                }
            }
        }finally{Volatile.Write(ref toolCommand,0);}
    }

    private static bool Ask(string title,string message)=>MessageBox.Show(message,title,MessageBoxButton.YesNo,
        MessageBoxImage.Question,MessageBoxResult.No)==MessageBoxResult.Yes;

    private void StopRemovedRecorder()
    {
        if(recorder?.Recording!=true)return;
        recorder.Stop();
        var note=RecorderNotice(recorder.SavedFile!=null,false);
        if(!disposed&&connected)_=Send(note);
    }
    private static object RecorderNotice(bool saved,bool exit)=>new{
        type="peripheral-notice",title=saved?"Magic 视界 · 录音已自动保存":"Magic 视界 · 请检查录音",
        text=(exit?"上次退出时":"移除最后一张录音卡时")+(saved?"已停止录音并保存到“文档”下的录音文件夹。":"未能确认录音保存完成，请检查录音目录。")
    };
    private string RecordingReceipt=>Path.Combine(controller.Root,"data","recorder","exit-notice-v1");
    private void ReplayRecordingNotice()
    {
        try{
            if(new FileInfo(RecordingReceipt) is not {Exists:true,Length:1})return;
            string result=File.ReadAllText(RecordingReceipt);
            if(result is not ("1" or "0"))return;
            StateStore.AtomicWrite(RecordingReceipt,"",null);
            _=Send(RecorderNotice(result=="1",true));
        }catch(Exception e)when(e is IOException or UnauthorizedAccessException){}
    }
    private void DisposeTools()
    {
        bool active=recorder?.Recording==true;
        recorder?.Dispose();
        if(active){
            try{StateStore.AtomicWrite(RecordingReceipt,recorder!.SavedFile!=null?"1":"0",null);}
            catch(Exception e)when(e is IOException or UnauthorizedAccessException){}
        }
        battery?.Dispose();
        usage?.Dispose();
    }
}
