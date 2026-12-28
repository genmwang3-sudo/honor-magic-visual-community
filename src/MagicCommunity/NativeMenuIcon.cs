using System.Runtime.InteropServices;

namespace MagicCommunity;

// GetIconInfo returns owned bitmap copies, not ownership of the caller's HICON.
// Only bounded 32-bit color icons qualify. Monochrome icons keep the WPF path.
internal static class NativeMenuIcon
{
    internal static string? TryEncodeSmall(nint icon)
    {
        if(icon==0||!GetIconInfo(icon,out var info))return null;
        nint dc=0;
        byte[]? rented=null;
        try
        {
            if(info.Color==0||GetObject(info.Color,Marshal.SizeOf<Bitmap>(),out var bitmap)==0||
                bitmap.Planes!=1||bitmap.Bits!=32||bitmap.Width is <1 or >NativeMenuPng.MaximumEdge||
                bitmap.Height is <1 or >NativeMenuPng.MaximumEdge)return null;
            dc=GetDC(0);if(dc==0)return null;
            var header=new Header{Size=40,Width=bitmap.Width,Height=-bitmap.Height,Planes=1,Bits=32};
            int size=bitmap.Width*bitmap.Height*4;
            byte[] pixels=rented=System.Buffers.ArrayPool<byte>.Shared.Rent(size);
            if(GetDIBits(dc,info.Color,0,(uint)bitmap.Height,pixels,ref header,0)!=bitmap.Height)return null;
            bool alpha=false;for(int n=3;n<size;n+=4)alpha|=pixels[n]!=0;
            if(!alpha){
                // Legacy color icons carry transparency in a separate 1-bit
                // AND mask. Read it top-down at the same size as the color DIB.
                if(info.Mask==0||GetObject(info.Mask,Marshal.SizeOf<Bitmap>(),out var mask)==0||
                    mask.Bits!=1||mask.Planes!=1||mask.Width!=bitmap.Width||mask.Height!=bitmap.Height)return null;
                byte[] coverage=new byte[size];
                if(GetDIBits(dc,info.Mask,0,(uint)mask.Height,coverage,ref header,0)!=mask.Height)return null;
                for(int i=0;i<size;i+=4){
                    if(coverage[i]==0)pixels[i+3]=255;
                    else if(coverage[i]!=255||pixels[i]!=0||pixels[i+1]!=0||pixels[i+2]!=0)return null; // XOR effect
                }
            }
            // Match Imaging.CreateBitmapSourceFromHIcon's BGRA interpretation,
            // distinct from the existing PBGRA menu-HBITMAP encoder.
            return NativeMenuPng.EncodeBgra(pixels.AsSpan(0,size),bitmap.Width,bitmap.Height);
        }
        catch(Exception error)when(error is System.IO.IOException or NotSupportedException or ArgumentException or InvalidOperationException){return null;}
        finally
        {
            if(rented!=null)System.Buffers.ArrayPool<byte>.Shared.Return(rented,clearArray:true);
            if(dc!=0)ReleaseDC(0,dc);
            if(info.Color!=0)DeleteObject(info.Color);
            if(info.Mask!=0)DeleteObject(info.Mask);
        }
    }
    [StructLayout(LayoutKind.Sequential)]private struct IconInfo{[MarshalAs(UnmanagedType.Bool)]public bool IsIcon;public uint X,Y;public nint Mask,Color;}
    [StructLayout(LayoutKind.Sequential)]private struct Bitmap{public int Type,Width,Height,Stride;public ushort Planes,Bits;public nint Pixels;}
    [StructLayout(LayoutKind.Sequential)]private struct Header{public uint Size;public int Width,Height;public ushort Planes,Bits;public uint Compression,ImageSize;public int X,Y;public uint Used,Important;}
    [DllImport("user32.dll")]private static extern bool GetIconInfo(nint icon,out IconInfo info);
    [DllImport("gdi32.dll",CharSet=CharSet.Unicode)]private static extern int GetObject(nint value,int size,out Bitmap bitmap);
    [DllImport("gdi32.dll")]private static extern bool DeleteObject(nint value);
    [DllImport("gdi32.dll")]private static extern int GetDIBits(nint dc,nint bitmap,uint start,uint lines,byte[] pixels,ref Header info,uint usage);
    [DllImport("user32.dll")]private static extern nint GetDC(nint window);
    [DllImport("user32.dll")]private static extern int ReleaseDC(nint window,nint dc);
}
