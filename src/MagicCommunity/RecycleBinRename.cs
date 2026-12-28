using System.IO;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Interop;

namespace MagicCommunity;
// Created only by an offered Recycle Bin rename command in its transient STA.
// The Shell remains the authority for permission and the namespace display name.
internal sealed class RecycleBinRename
{
    internal readonly CommunityWindow Window;
    internal readonly TextBox Input;
    internal readonly TextBlock Error;
    private readonly Action<string,IntPtr> save;
    private readonly string initial;
    private bool saving;
    internal RecycleBinRename(Func<string> read,Action<string,IntPtr> save)
    {
        initial=read();this.save=save;
        Window=new CommunityWindow{Title="重命名回收站",Width=400,Height=230,ResizeMode=ResizeMode.NoResize,WindowStartupLocation=WindowStartupLocation.Manual};
        var theme=new NativeWpfTheme();theme.Apply(Window);
        var panel=new StackPanel{Margin=new Thickness(20)};Window.Content=panel;
        panel.Children.Add(new TextBlock{Text="回收站名称",FontSize=16,Margin=new Thickness(0,0,0,12)});
        Input=new TextBox{Text=initial,MaxLength=200,Padding=NativeWpfTheme.CompactContentPadding};panel.Children.Add(Input);
        Error=new TextBlock{Foreground=theme.Muted,TextWrapping=TextWrapping.Wrap,MinHeight=32,Margin=new Thickness(0,8,0,4)};panel.Children.Add(Error);
        var buttons=new StackPanel{Orientation=Orientation.Horizontal,HorizontalAlignment=HorizontalAlignment.Right};panel.Children.Add(buttons);
        var cancel=new Button{Content="取消",IsCancel=true,MinWidth=72,Padding=NativeWpfTheme.CompactContentPadding};buttons.Children.Add(cancel);
        var confirm=new Button{Content="保存",IsDefault=true,MinWidth=72,Padding=NativeWpfTheme.CompactContentPadding,Margin=new Thickness(8,0,0,0)};buttons.Children.Add(confirm);
        confirm.Click+=(_,_)=>Submit();
        Window.SourceInitialized+=(_,_)=>Place(new WindowInteropHelper(Window).Handle);
        Window.Loaded+=(_,_)=>{Input.Focus();Input.SelectAll();};
    }
    internal bool Submit()
    {
        if(saving)return false;saving=true;Input.IsReadOnly=true;
        try{
            string name=ValidateName(Input.Text);
            if(name!=initial)save(name,new WindowInteropHelper(Window).Handle);
            Window.DialogResult=true;return true;
        }
        catch(Exception error)when(error is ArgumentException or IOException or InvalidOperationException or COMException or UnauthorizedAccessException){Error.Text=error.Message;return false;}
        finally{saving=false;Input.IsReadOnly=false;}
    }
    internal static string ValidateName(string name)
    {
        name=name.Trim();
        if(name.Length is <1 or >200||name is "." or ".."||name.IndexOfAny(Path.GetInvalidFileNameChars())>=0)
            throw new ArgumentException("名称应为 1–200 个字符，不能包含路径分隔符或保留字符。");
        return name;
    }
    internal static bool Run()=>new RecycleBinRename(ShellDesktop.RecycleBinName,ShellDesktop.RenameRecycleBin).Window.ShowDialog()==true;
    [StructLayout(LayoutKind.Sequential)]private struct Point{public int X,Y;}
    [StructLayout(LayoutKind.Sequential)]private struct Rect{public int Left,Top,Right,Bottom;}
    [StructLayout(LayoutKind.Sequential)]private struct Monitor{public int Size;public Rect Bounds,Work;public uint Flags;}
    [DllImport("user32.dll")]private static extern bool GetCursorPos(out Point point);
    [DllImport("user32.dll")]private static extern IntPtr MonitorFromPoint(Point point,uint flags);
    [DllImport("user32.dll")]private static extern bool GetMonitorInfo(IntPtr monitor,ref Monitor info);
    [DllImport("user32.dll")]private static extern bool SetWindowPos(IntPtr window,IntPtr after,int x,int y,int width,int height,uint flags);
    private static void Place(IntPtr window)
    {
        if(!GetCursorPos(out var point))return;var info=new Monitor{Size=Marshal.SizeOf<Monitor>()};
        if(!GetMonitorInfo(MonitorFromPoint(point,2),ref info))return;
        var area=info.Work;SetWindowPos(window,IntPtr.Zero,area.Left,area.Top,0,0,0x15);
        double scale=Math.Max(96,Displays.GetDpiForWindow(window))/96.0;
        int width=Math.Min(area.Right-area.Left,(int)Math.Round(400*scale)),height=Math.Min(area.Bottom-area.Top,(int)Math.Round(230*scale));
        SetWindowPos(window,IntPtr.Zero,area.Left+(area.Right-area.Left-width)/2,area.Top+(area.Bottom-area.Top-height)/2,width,height,0x14);
    }
}
