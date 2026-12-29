using Microsoft.Win32;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

namespace MagicCommunity;

internal sealed class NativeSnipSticker : Window
{
    private BitmapSource? bitmap;
    private readonly Action<NativeCaptureNotices.Capture>? saved;
    private readonly Image picture;
    private readonly TextBlock status;
    private readonly CancellationTokenSource stop;
    private bool closed,busy,released;
    private double zoom=1;
    internal event Action? Released;
    internal NativeSnipSticker(BitmapSource image,SnipRect origin,NativeWpfTheme theme,CancellationToken cancellation,Action<NativeCaptureNotices.Capture>? saved=null)
    {
        this.saved=saved;bitmap=image;stop=CancellationTokenSource.CreateLinkedTokenSource(cancellation);
        Title="Magic 视界 · 截图贴图";WindowStyle=WindowStyle.None;ResizeMode=ResizeMode.NoResize;
        AllowsTransparency=true;ShowInTaskbar=false;Topmost=true;Background=Brushes.Transparent;
        theme.Apply(this);Background=Brushes.Transparent;
        picture=new Image{Source=image,Stretch=Stretch.Uniform};
        status=new TextBlock{Text="拖动移动 · 滚轮缩放 · 右键操作 · Esc 关闭",Background=theme.Surface,Foreground=theme.Ink,Padding=new(6,3,6,3),TextWrapping=TextWrapping.Wrap};
        var box=new DockPanel();DockPanel.SetDock(status,Dock.Bottom);box.Children.Add(status);box.Children.Add(picture);
        Content=new Border{BorderThickness=new(1),BorderBrush=theme.Divider,CornerRadius=new(4),Background=Brushes.Transparent,Child=box};
        var menu=new ContextMenu();
        MenuItem Command(string label,Action run){var item=new MenuItem{Header=label};item.Click+=(_,_)=>run();menu.Items.Add(item);return item;}
        Command("复制图像",()=>_ = Copy());Command("保存 PNG",()=>_ = Save());
        var top=Command("置顶",()=>Topmost=!Topmost);top.IsCheckable=true;top.IsChecked=true;menu.Opened+=(_,_)=>top.IsChecked=Topmost;
        Command("原始尺寸",()=>{zoom=1;ResizeImage();});menu.Items.Add(new Separator());Command("关闭贴图",Close);ContextMenu=menu;
        SourceInitialized+=(_,_)=>{
            NativeSnipSession.ToolWindow(this);ResizeImage();
            var scale=NativeSnipSession.CurrentScale(this);
            NativeSnipWindows.SetWindowPos(new WindowInteropHelper(this).Handle,new nint(-1),origin.X,origin.Y,(int)Math.Ceiling(Width*scale.X),(int)Math.Ceiling(Height*scale.Y),0x10);
        };
        Loaded+=(_,_)=>{zoom=Math.Min(1,Math.Min(800/Math.Max(1,image.Width),600/Math.Max(1,image.Height)));ResizeImage();};
        MouseLeftButtonDown+=(_,e)=>{if(e.ClickCount==2){zoom=1;ResizeImage();}else if(!busy)DragMove();};
        MouseWheel+=(_,e)=>{zoom=Math.Clamp(zoom*(e.Delta>0?1.12:1/1.12),.1,4);ResizeImage();e.Handled=true;};
        PreviewKeyDown+=(_,e)=>{
            if(e.Key==Key.Escape){e.Handled=true;Close();}
            else if((Keyboard.Modifiers&ModifierKeys.Control)!=0&&e.Key==Key.C){e.Handled=true;_ = Copy();}
            else if((Keyboard.Modifiers&ModifierKeys.Control)!=0&&e.Key==Key.S){e.Handled=true;_ = Save();}
        };
        Closed+=(_,_)=>{closed=true;stop.Cancel();picture.Source=null;Release();};
    }
    private void ResizeImage()
    {
        if(bitmap is null)return;var scale=NativeSnipSession.CurrentScale(this);
        Width=Math.Max(80,bitmap.PixelWidth*zoom/scale.X+2);Height=Math.Max(64,bitmap.PixelHeight*zoom/scale.Y+30);
    }
    private async Task Work(Func<BitmapSource,Task> operation)
    {
        if(closed||busy||bitmap is not {} image)return;busy=true;status.Text="处理中…";
        try{await operation(image);if(!closed)status.Text="已完成 · 拖动移动 · 滚轮缩放";}
        catch(Exception error)when(error is not OutOfMemoryException){if(!closed)status.Text="未完成："+error.Message;}
        finally{busy=false;Release();}
    }
    private Task Copy()=>Work(async image=>{
        var data=new DataObject();data.SetImage(image);
        await NativeCaptureClipboard.Publish(Dispatcher.CurrentDispatcher,data,()=>!closed&&ReferenceEquals(bitmap,image),stop.Token);
    });
    private Task Save()=>Work(async image=>{
        var picker=new SaveFileDialog{Title="保存贴图 PNG",Filter="PNG 图像 (*.png)|*.png",AddExtension=true,DefaultExt=".png",OverwritePrompt=false,
            FileName="Magic贴图-"+DateTime.Now.ToString("yyyyMMdd-HHmmssfff")+".png"};
        if(picker.ShowDialog(this)==true)await NativeSnipOutput.SaveNew(picker.FileName,image,stop.Token,saved);
    });
    private void Release()
    {
        if(!closed||busy||released)return;released=true;bitmap=null;stop.Dispose();Released?.Invoke();
    }
}
