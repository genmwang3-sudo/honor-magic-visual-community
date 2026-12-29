using System.IO;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Interop;
using System.Windows.Input;

namespace MagicCommunity;

// Small lifetime adapter for the independent editor. The registered renderer
// HWND is a verified launch origin and screen hint, never the editor's parent.
internal sealed class NativeHandoffInputHost : IDisposable
{
    internal sealed record Origin(IntPtr Window);
    internal readonly NativeHandoffEditorWindow Window;
    internal Grid Root => Window.InputRoot;
    internal Origin Placement { get; private set; }
    internal bool Visible => !disposed && Window.IsVisible;
    internal bool Alive => !disposed && IsWindow(Handle);
    internal IntPtr Handle => new WindowInteropHelper(Window).Handle;
    private bool disposed;private readonly bool isolated;

    internal static void Validate(Origin origin)
    {
        if (!IsWindow(origin.Window) || GetAncestor(origin.Window, 2) != origin.Window ||
            MonitorFromWindow(origin.Window, 2) == IntPtr.Zero)
            throw new InvalidDataException("交接卡片来源窗口已关闭，请重新打开。");
    }
    internal NativeHandoffInputHost(Origin origin, string preferenceRoot, bool isolated = false)
    {
        Validate(origin); Placement = origin; this.isolated=isolated; Window = new(preferenceRoot);
        Window.ShowInTaskbar=Window.ShowActivated=!isolated;
        if(isolated){Window.Left=-30000;Window.Top=-30000;}
        Window.Closed += (_, _) => disposed = true;
        Window.PrepareSource=()=>Place(origin);
        new WindowInteropHelper(Window).EnsureHandle();
    }
    internal void Show(Origin origin)
    {
        Validate(origin);
        if (disposed) throw new InvalidDataException("交接编辑器已关闭。");
        Placement = origin;
        if (!Visible) { Place(origin);Window.Show(); }
    }
    private void Place(Origin origin)
    {
        var monitor=MonitorFromWindow(origin.Window,2);var work=new Monitor{Size=Marshal.SizeOf<Monitor>()};
        if(isolated)SetWindowPos(Handle,IntPtr.Zero,-30000,-30000,640,420,0x0010|0x0004);
        else if(GetMonitorInfo(monitor,ref work)) {
            uint dpi=Math.Max(96u,GetDpiForWindow(origin.Window));double scale=dpi/96.0;
            int width=Math.Min(work.Work.Right-work.Work.Left,(int)Math.Ceiling(Window.Width*scale));
            int height=Math.Min(work.Work.Bottom-work.Work.Top,(int)Math.Ceiling(Window.Height*scale));
            // A hidden HWND must already be placed in the ordinary top band.
            // This neither activates it nor promotes it to the topmost band.
            SetWindowPos(Handle,IntPtr.Zero,work.Work.Left+(work.Work.Right-work.Work.Left-width)/2,
                work.Work.Top+(work.Work.Bottom-work.Work.Top-height)/2,width,height,0x0010);
        }
    }
    internal void Focus()
    {
        if(isolated||!Alive)return;
        if(!Visible)Show(Placement);
        if(Window.WindowState==WindowState.Minimized)SystemCommands.RestoreWindow(Window);
        Window.Activate();
    }
    // Logical focus can promote to native keyboard focus in WPF. An isolated
    // rendering fixture must not request either; real editing keeps activation.
    internal void FocusInput(Control input) { if (!isolated&&Alive&&Visible){Window.Activate();input.Focus();} }
    internal bool TryClose() => disposed || Window.TryClose();
    public void Dispose() { if (!disposed) Window.ForceClose(); disposed = true; Root.Children.Clear(); Root.Resources.Clear(); }
    [StructLayout(LayoutKind.Sequential)] private struct Rect { public int Left, Top, Right, Bottom; }
    [StructLayout(LayoutKind.Sequential)] private struct Monitor { public int Size; public Rect Bounds, Work; public uint Flags; }
    [DllImport("user32.dll")] private static extern bool IsWindow(IntPtr window);
    [DllImport("user32.dll")] private static extern IntPtr GetAncestor(IntPtr window, uint flags);
    [DllImport("user32.dll")] private static extern IntPtr MonitorFromWindow(IntPtr window, uint flags);
    [DllImport("user32.dll", EntryPoint="GetMonitorInfoW")] private static extern bool GetMonitorInfo(IntPtr monitor, ref Monitor info);
    [DllImport("user32.dll")] private static extern uint GetDpiForWindow(IntPtr window);
    [DllImport("user32.dll")] private static extern bool SetWindowPos(IntPtr window, IntPtr after, int x, int y, int width, int height, uint flags);
}
