using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;

namespace MagicCommunity;

internal sealed class InterconnectExplorer : IInterconnectExplorer
{
    private readonly InterconnectServiceHost host;
    private readonly Action settings;
    private readonly Func<bool> writable;
    private readonly Dispatcher ui=Dispatcher.CurrentDispatcher;
    private readonly ExplorerVerbs verbs;
    private readonly Func<Action<string?>,IDisposable> start;
    private IDisposable? listener;
    private long epoch;
    private bool presenting;
    private bool? applied;
    private string? error;

    internal InterconnectExplorer(InterconnectServiceHost host,Action settings,Func<bool> writable,
        ExplorerVerbs verbs,Func<Action<string?>,IDisposable> start)
    {
        this.host=host;this.settings=settings;this.writable=writable;this.verbs=verbs;this.start=start;
    }

    internal static InterconnectServiceHost ForController(AppController controller)
    {
        var host=InterconnectServiceHost.ForRoot(controller.Root);
        if(InstalledDesktop.IsCurrent(controller.Root)&&Win32Installation.IsUnpackaged&&
            StringComparer.OrdinalIgnoreCase.Equals(Path.Combine(AppContext.BaseDirectory,"MagicCommunity.exe"),Environment.ProcessPath))
            host.BindExplorer(()=>new InterconnectExplorer(host,()=>host.ShowSettings(controller),()=>!controller.Store.ReadOnly,
                new(new UserExplorerStore(),Path.Combine(AppContext.BaseDirectory,"MagicNativeEntry.exe")),post=>new ExplorerInvocation(post)));
        return host;
    }

    public string? Apply(bool enable,bool retry=false)
    {
        ui.VerifyAccess();
        if(applied==enable&&(!retry||error==null))return error;
        applied=enable;error=null;
        long version=++epoch;
        try{
            listener?.Dispose();listener=null;
            if(enable){
                if(!writable())throw new InvalidOperationException();
                listener=start(path=>ui.InvokeAsync(()=>Present(version,path)));
            }
            verbs.Apply(enable);
        }catch(Exception ex)when(ex is not OutOfMemoryException){
            listener?.Dispose();listener=null;
            error=enable?"Windows 右键注册失败。请检查同名项或权限后重新开启。":"Windows 右键清理未完成。请检查权限并刷新。";
        }
        return error;
    }

    private async void Present(long version,string? path)
    {
        bool Current()=>version==epoch&&listener!=null&&host.ExplorerAllowed&&writable();
        if(!Current()||presenting)return;
        presenting=true;
        const string title="互联 · 发送到设备";
        try{
            if(path==null){settings();return;}
            var nearby=host.Nearby?.View;
            var choices=DesktopDeviceMenu.Choices(1,host.TopDrop?.MenuTarget(),nearby is {Busy:false} view?view.Peers:[]);
            if(choices.Count==0){
                if(MessageBox.Show("暂无可接收文件的设备。打开互联设置，检查连接或查找华为分享设备？",
                    title,MessageBoxButton.YesNo,MessageBoxImage.Information,MessageBoxResult.No)==MessageBoxResult.Yes&&Current())settings();
                return;
            }
            long opened=Environment.TickCount64;
            var choice=Choose(path,choices);
            if(choice==null||!Current())return;
            void Verify(){
                if(!Current()||Environment.TickCount64-opened>90000)throw new InvalidOperationException();
            }
            Verify();
            // Validate after selection. Keep the ordinary local file open
            // without write/delete sharing through confirmation and handoff.
            using var file=await Task.Run(()=>HiShareFiles.OpenPlain(path));
            Verify();
            if(choice.Peer is {} peer){
                var share=host.Nearby??throw new InvalidOperationException();
                var lan=await Task.Run(share.CurrentLan);
                var link=lan.NetworkFor(peer.Address)??throw new InvalidOperationException();
                void VerifyPeer(){
                    Verify();
                    if(share!=host.Nearby||share.View.Busy||!share.View.Peers.Any(p=>ReferenceEquals(p,peer)&&p.Accepts))
                        throw new InvalidOperationException();
                }
                VerifyPeer();
                if(MessageBox.Show($"将「{Path.GetFileName(path)}」发送到「{peer.Name}」？\n{peer.Endpoint} · {link.Name}（{link.Address}）",
                    "华为分享",MessageBoxButton.YesNo,MessageBoxImage.Question,MessageBoxResult.No)!=MessageBoxResult.Yes)return;
                VerifyPeer();
                await share.Send(lan,peer,path);
                if(Current())MessageBox.Show(share.View.Status,"华为分享");
                return;
            }
            if(choice.Channel is not {} channel||host.TopDrop is not {} drop||drop.MenuTarget()?.Channel!=channel)
                throw new InvalidOperationException();
            await drop.SendFromMenu(channel,[path]);
        }
        catch(Exception ex)when(ex is not OutOfMemoryException){
            if(Current())MessageBox.Show(ex is HiShareProblem?ex.Message:"设备、网络或文件已变化，或有任务正在进行。请检查传输记录后重新选择。",title);
        }finally{presenting=false;}
    }

    internal static DesktopDeviceMenu.Destination? Choose(string path,IReadOnlyList<DesktopDeviceMenu.Choice> choices)
    {
        var panel=new StackPanel{Margin=new Thickness(18)};
        var window=new Window{Title="互联 · 发送到设备",Width=440,SizeToContent=SizeToContent.Height,
            ResizeMode=ResizeMode.NoResize,WindowStartupLocation=WindowStartupLocation.CenterScreen,Content=panel};
        panel.Children.Add(new TextBlock{Text=path,TextWrapping=TextWrapping.Wrap,MaxHeight=72,ToolTip=path});
        var list=new ListBox{ItemsSource=choices,DisplayMemberPath="Label",SelectedIndex=-1,MaxHeight=260,Margin=new Thickness(0,12,0,12)};
        System.Windows.Automation.AutomationProperties.SetName(list,"接收设备");
        panel.Children.Add(list);
        var buttons=new StackPanel{Orientation=Orientation.Horizontal,HorizontalAlignment=HorizontalAlignment.Right};
        var send=new Button{Content="发送",MinWidth=84,Height=32,IsEnabled=false};
        list.SelectionChanged+=(_,_)=>send.IsEnabled=list.SelectedItem!=null;
        send.Click+=(_,_)=>window.DialogResult=true;
        buttons.Children.Add(send);
        buttons.Children.Add(new Button{Content="取消",IsCancel=true,MinWidth=84,Height=32,Margin=new Thickness(8,0,0,0)});
        panel.Children.Add(buttons);
        return window.ShowDialog()==true?(list.SelectedItem as DesktopDeviceMenu.Choice)?.Target:null;
    }
}
