using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace MagicCommunity;

internal sealed record SnipMonitor(SnipRect Bounds,SnipRect Work);
internal sealed class NativeSnipFrame : IDisposable
{
    private BitmapSource? image;
    internal BitmapSource Image=>image??throw new ObjectDisposedException(nameof(NativeSnipFrame));
    internal SnipRect Bounds {get;}
    internal IReadOnlyList<SnipMonitor> Monitors {get;}
    internal bool Disposed=>image is null;
    internal bool Opaque {get;}
    internal NativeSnipFrame(BitmapSource source,SnipRect bounds,IEnumerable<SnipMonitor> monitors,bool opaque=false)
    {
        NativeSnipDocument.ValidateFrame(bounds);
        if(source.PixelWidth!=bounds.Width||source.PixelHeight!=bounds.Height)throw new InvalidOperationException("截图像素与显示范围不一致。");
        if(source.Format!=PixelFormats.Bgr32&&source.Format!=PixelFormats.Bgra32&&source.Format!=PixelFormats.Pbgra32)
            source=new FormatConvertedBitmap(source,PixelFormats.Bgr32,null,0);
        if(!source.IsFrozen)source.Freeze();
        Bounds=bounds;image=source;Monitors=monitors.ToArray();Opaque=opaque;
        if(Monitors.Count is <1 or >32||Monitors.Any(m=>!bounds.Contains(m.Bounds)))throw new InvalidOperationException("显示器范围不可用。");
    }
    internal uint Color(SnipPoint point)
    {
        point=Bounds.Clamp(point);byte[] pixel=new byte[4];
        Image.CopyPixels(new((int)(point.X-Bounds.X),(int)(point.Y-Bounds.Y),1,1),pixel,4,0);
        return PixelColor(pixel);
    }
    internal uint PixelColor(ReadOnlySpan<byte> pixel)
    {
        int a=Image.Format==PixelFormats.Bgr32?255:pixel[3];
        int Channel(byte c)=>Image.Format==PixelFormats.Pbgra32&&a>0?Math.Min(255,c*255/a):c;
        return 0xff000000u|(uint)(Channel(pixel[2])<<16|Channel(pixel[1])<<8|Channel(pixel[0]));
    }
    internal Int32Rect MagnifierPixels(SnipPoint point)
    {
        point=Bounds.Clamp(point);int width=Math.Min(9,Bounds.Width),height=Math.Min(9,Bounds.Height);
        int x=(int)(point.X-Bounds.X),y=(int)(point.Y-Bounds.Y);
        return new(Math.Clamp(x-width/2,0,Bounds.Width-width),Math.Clamp(y-height/2,0,Bounds.Height-height),width,height);
    }
    internal string Hex(SnipPoint point)=>"#"+(Color(point)&0xffffff).ToString("X6");
    public void Dispose()=>image=null;
}

// Invoked only by an explicit capture request on its own PMv2 STA. No observer,
// index, screen polling, cursor injection or private capture API.
internal static class NativeSnipWindows
{
    [StructLayout(LayoutKind.Sequential)] private struct Rect {internal int Left,Top,Right,Bottom;internal readonly SnipRect Value=>new(Left,Top,Right-Left,Bottom-Top);}
    [StructLayout(LayoutKind.Sequential)] private struct Info {internal int Size;internal Rect Monitor,Work;internal uint Flags;}
    [StructLayout(LayoutKind.Sequential)] private struct Point {internal int X,Y;}
    private delegate bool MonitorProc(nint monitor,nint dc,ref Rect rect,nint state);
    [DllImport("user32.dll")] private static extern bool EnumDisplayMonitors(nint dc,nint clip,MonitorProc proc,nint data);
    [DllImport("user32.dll",CharSet=CharSet.Unicode,SetLastError=true)] private static extern bool GetMonitorInfo(nint monitor,ref Info info);
    [DllImport("user32.dll",SetLastError=true)] private static extern nint GetDC(nint window);
    [DllImport("user32.dll")] private static extern int ReleaseDC(nint window,nint dc);
    [DllImport("gdi32.dll",SetLastError=true)] private static extern nint CreateCompatibleDC(nint dc);
    [DllImport("gdi32.dll",SetLastError=true)] private static extern nint CreateCompatibleBitmap(nint dc,int width,int height);
    [DllImport("gdi32.dll",SetLastError=true)] private static extern nint SelectObject(nint dc,nint value);
    [DllImport("gdi32.dll")] private static extern bool DeleteObject(nint value);
    [DllImport("gdi32.dll")] private static extern bool DeleteDC(nint dc);
    [DllImport("gdi32.dll",SetLastError=true)] private static extern bool BitBlt(nint dc,int x,int y,int width,int height,nint source,int sx,int sy,uint operation);
    [DllImport("dwmapi.dll")] private static extern int DwmFlush();
    [DllImport("user32.dll",SetLastError=true)] internal static extern nint SetThreadDpiAwarenessContext(nint context);
    [DllImport("user32.dll",SetLastError=true)] private static extern bool GetPhysicalCursorPos(out Point point);
    [DllImport("user32.dll",SetLastError=true)] internal static extern bool SetWindowPos(nint window,nint after,int x,int y,int width,int height,uint flags);
    [DllImport("wtsapi32.dll")] internal static extern bool WTSRegisterSessionNotification(nint window,uint flags);
    [DllImport("wtsapi32.dll")] internal static extern bool WTSUnRegisterSessionNotification(nint window);
    [StructLayout(LayoutKind.Sequential)]
    private struct Header
    {
        public uint Size;public int Width,Height;public ushort Planes,Bits;
        public uint Compression,Bytes;public int X,Y;public uint Used,Important;
    }
    [DllImport("gdi32.dll")]private static extern int GetDeviceCaps(nint dc,int index);
    [DllImport("gdi32.dll")]private static extern bool GdiFlush();
    [DllImport("gdi32.dll")]private static extern nint CreateDIBSection(nint dc,ref Header header,uint usage,out nint pixels,nint section,uint offset);
    // Only this type creates a top-down DIB. With 32 bits per pixel the
    // row size is already DWORD-aligned. Never interpret external handles,
    // bottom-up or other depths as contiguous top-down pixels.
    internal sealed class Surface : SafeHandle
    {
        private readonly SnipRect bounds;
        internal nint Pixels {get;}
        internal Surface(nint dc,SnipRect bounds):base(0,true)
        {
            NativeSnipDocument.ValidateFrame(bounds);this.bounds=bounds;
            var header=new Header{Size=40,Width=bounds.Width,Height=-bounds.Height,Planes=1,Bits=32};
            SetHandle(CreateDIBSection(dc,ref header,0,out nint data,0,0));
            Pixels=data;
        }
        public override bool IsInvalid=>handle==0;
        protected override bool ReleaseHandle()=>DeleteObject(handle);
        internal bool CopyFrom(nint dc,nint source,int x,int y)
        {
            ObjectDisposedException.ThrowIf(IsClosed,this);
            if(IsInvalid||Pixels==0)return false;
            var previous=SelectObject(dc,handle);
            if(previous==0||previous==new nint(-1))return false;
            bool copied;
            try{copied=BitBlt(dc,0,0,bounds.Width,bounds.Height,source,x,y,0x40cc0020);}
            finally{SelectObject(dc,previous);GC.KeepAlive(this);}
            return copied&&GdiFlush();
        }
        internal NativeSnipFrame Freeze(IEnumerable<SnipMonitor> screens)
        {
            ObjectDisposedException.ThrowIf(IsClosed,this);
            BitmapSource image;
            bool opaque=Pixels!=0&&IsOpaque(Pixels,checked(bounds.Width*bounds.Height));
            if(opaque)
            {
                int stride=checked(bounds.Width*4);
                image=BitmapSource.Create(bounds.Width,bounds.Height,96,96,PixelFormats.Pbgra32,null,Pixels,checked(stride*bounds.Height),stride);
            }
            else image=Imaging.CreateBitmapSourceFromHBitmap(handle,0,Int32Rect.Empty,BitmapSizeOptions.FromEmptyOptions());
            image.Freeze();GC.KeepAlive(this);return new(image,bounds,screens,opaque);
        }
    }
    // WPF caches a second, premultiplied surface when painting BGRA.
    // For fully opaque frames the bytes are identical. Verify every alpha
    // without allowing a full second frame to land in the managed heap.
    private static bool IsOpaque(nint data,int pixels)
    {
        var block=new int[Math.Min(16384,pixels)];
        var mask=new System.Numerics.Vector<int>(unchecked((int)0xff000000));
        while(pixels>0)
        {
            int n=Math.Min(pixels,block.Length),i=0;
            Marshal.Copy(data,block,0,n);
            var all=mask;
            for(;i<=n-System.Numerics.Vector<int>.Count;i+=System.Numerics.Vector<int>.Count)
                all&=new System.Numerics.Vector<int>(block,i);
            if(all!=mask)return false;
            for(;i<n;i++)if((block[i]>>24)!=-1)return false;
            pixels-=n;data+=n*4;
        }
        return true;
    }
    internal static SnipPoint Pointer()
    {
        if(!GetPhysicalCursorPos(out var p))throw new Win32Exception(Marshal.GetLastWin32Error());
        return new(p.X,p.Y);
    }
    internal static NativeSnipFrame Capture()
    {
        var screens=new List<SnipMonitor>();
        MonitorProc enumerate=(nint monitor,nint _,ref Rect rectangle,nint __)=>{
            var info=new Info{Size=Marshal.SizeOf<Info>()};
            if(!GetMonitorInfo(monitor,ref info))return false;
            screens.Add(new(info.Monitor.Value,info.Work.Value));return screens.Count<=32;
        };
        if(!EnumDisplayMonitors(0,0,enumerate,0)||screens.Count==0)throw new InvalidOperationException("无法读取当前显示范围。");
        int left=screens.Min(m=>m.Bounds.X),top=screens.Min(m=>m.Bounds.Y);
        int right=screens.Max(m=>m.Bounds.Right),bottom=screens.Max(m=>m.Bounds.Bottom);
        var bounds=new SnipRect(left,top,checked(right-left),checked(bottom-top));NativeSnipDocument.ValidateFrame(bounds);
        // Wait for the already-hidden offered panel to leave the composed frame.
        Marshal.ThrowExceptionForHR(DwmFlush());
        nint screen=0,dc=0,bitmap=0,previous=0;
        try
        {
            screen=GetDC(0);if(screen==0)throw new Win32Exception(Marshal.GetLastWin32Error());
            dc=CreateCompatibleDC(screen);if(dc==0)throw new Win32Exception(Marshal.GetLastWin32Error());
            if(GetDeviceCaps(screen,12)==32) // BITSPIXEL
            {
                using var surface=new Surface(screen,bounds);
                if(surface.CopyFrom(dc,screen,left,top))return surface.Freeze(screens);
            }
            // Preserve the existing route for non-32-bit displays and
            // drivers unable to capture directly into a DIB section.
            bitmap=CreateCompatibleBitmap(screen,bounds.Width,bounds.Height);if(bitmap==0)throw new Win32Exception(Marshal.GetLastWin32Error());
            previous=SelectObject(dc,bitmap);if(previous==0||previous==new nint(-1))throw new Win32Exception(Marshal.GetLastWin32Error());
            if(!BitBlt(dc,0,0,bounds.Width,bounds.Height,screen,left,top,0x40cc0020))throw new Win32Exception(Marshal.GetLastWin32Error());
            SelectObject(dc,previous);previous=0;
            var source=Imaging.CreateBitmapSourceFromHBitmap(bitmap,0,Int32Rect.Empty,BitmapSizeOptions.FromEmptyOptions());
            source.Freeze();return new(source,bounds,screens);
        }
        finally
        {
            if(previous!=0&&dc!=0)SelectObject(dc,previous);
            if(bitmap!=0)DeleteObject(bitmap);
            if(dc!=0)DeleteDC(dc);
            if(screen!=0)ReleaseDC(0,screen);
        }
    }
}
