using Microsoft.Win32;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Media.Imaging;
namespace MagicCommunity;
internal sealed class NativeWeatherInfoWindow : CommunityWindow
{
    private readonly Border root = new NativeSmoothBorder(){Padding=new(22),CornerRadius=new(NativeWpfTheme.FloatingRadius),BorderThickness=new(1)};
    private readonly TextBlock text=new(){FontSize=13,TextWrapping=TextWrapping.Wrap};
    private NativePowerSubscription? powerSubscription;private readonly bool? preview;private readonly string? preferenceRoot;private HwndSource? source;
    internal NativeWeatherInfoWindow(string information,bool? theme=null,string? preferenceRoot=null){
        preview=theme;this.preferenceRoot=preferenceRoot;
        NativeWindowMaterial.WatchPreference(this,preferenceRoot,Apply);
        Title="定位信息";Width=420;Height=330;MinWidth=330;MinHeight=260;WindowStartupLocation=WindowStartupLocation.CenterScreen;Content=root;
        var panel=new DockPanel();root.Child=panel;var title=new TextBlock{Text="定位信息",FontSize=20,FontWeight=FontWeights.SemiBold,Margin=new(0,0,0,16)};DockPanel.SetDock(title,Dock.Top);panel.Children.Add(title);
        var close=new Button{Content="确定",MinWidth=88,Padding=new(20,8,20,8),HorizontalAlignment=HorizontalAlignment.Right,Margin=new(0,16,0,0),IsDefault=true,IsCancel=true};close.Click+=(_,_)=>Close();DockPanel.SetDock(close,Dock.Bottom);panel.Children.Add(close);
        panel.Children.Add(new ScrollViewer{Content=text,VerticalScrollBarVisibility=ScrollBarVisibility.Auto});text.Text=information;
        SourceInitialized+=(_,_)=>{source=HwndSource.FromHwnd(new WindowInteropHelper(this).Handle);source?.AddHook(Message);powerSubscription=new(this,Apply);Apply();};Closed+=(_,_)=>{powerSubscription?.Dispose();source?.RemoveHook(Message);source=null;};Apply();
    }
    internal void UpdateInformation(string value){text.Text=value;Activate();}
    private IntPtr Message(IntPtr h,int m,IntPtr w,IntPtr l,ref bool handled){if(m is 0x1a or 0x218 or 0x31a)Apply();return IntPtr.Zero;}
    private void Apply(){
        var palette=new NativeWpfTheme(preview);palette.Apply(this);
        root.Background=NativeWindowMaterial.Background(this,palette,NativeWindowMaterial.Preference(preferenceRoot));
        root.BorderBrush=palette.Divider;text.Foreground=palette.Ink;
    }
    internal void Export(string path){root.Measure(new Size(420,290));root.Arrange(new Rect(0,0,420,290));root.UpdateLayout();var image=new RenderTargetBitmap(420,290,96,96,PixelFormats.Pbgra32);image.Render(root);var encoder=new PngBitmapEncoder();encoder.Frames.Add(BitmapFrame.Create(image));using var output=File.Create(path);encoder.Save(output);}
}
