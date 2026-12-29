using System.Diagnostics;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.IO;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace MagicCommunity;

public sealed partial class ShellNewIcons
{
    // Explicit review entry only. Real registry/type providers are replaced,
    // while Get/Add, HICON conversion, caching and native ownership stay real.
    internal static object MeasureOwnedNew(bool appearance,bool legacy)
    {
        var clock=Stopwatch.StartNew();if(appearance)OwnedAppearance();
        var resolver=OwnedResolver(legacy);double setupMs=clock.Elapsed.TotalMilliseconds;
        var samples=new List<object>();
        for(int round=0;round<8;round++){
            long at=Stopwatch.GetTimestamp();string? icon=resolver.Get("Refresh");
            double firstMs=Stopwatch.GetElapsedTime(at).TotalMilliseconds;
            if(icon is null)throw new InvalidDataException("Owned fallback icon missing.");
            at=Stopwatch.GetTimestamp();string? cached=resolver.Get("Refresh");
            double cachedMs=Stopwatch.GetElapsedTime(at).TotalMilliseconds;
            if(!ReferenceEquals(icon,cached))throw new InvalidDataException("Owned icon cache changed.");
            samples.Add(new{round,firstMs,cachedMs});
        }
        return new{appearance,legacy,setupMs,totalMs=clock.Elapsed.TotalMilliseconds,samples,
            scope="Production ShellNewIcons.Get/Add with 13 owned HICONs and fixture type strings; no registry, real Shell provider, files or command."};
    }
#if !MENU_BASELINE
    internal static void CheckOwned(Action<string,bool> check)
    {
        foreach(var value in new[]{(16,false,false),(32,false,false),(64,false,false),(16,true,false),(31,true,false),(64,true,false),(16,true,true),(80,false,false)}){
            nint icon=OwnedIcon(value.Item1,value.Item2,value.Item3);
            try{
                string name=$"hicon-{value}";string? fast=NativeMenuIcon.TryEncodeSmall(icon);
                bool expected=value.Item1<=64&&!value.Item3;
                check(name+"-alpha-qualification",(fast is not null)==expected);
                string original=EncodeWpf(icon);
                string converted=fast??EncodeWpf(icon);
                var actual=OwnedPixels(converted);var reference=OwnedPixels(original);
                check(name+"-dimensions",actual.Width==reference.Width&&actual.Height==reference.Height);
                bool same=actual.Pixels.Zip(reference.Pixels).All(pair=>Math.Abs(pair.First-pair.Second)<=1);
                if(!same)throw new InvalidDataException(name+" pixels actual="+Convert.ToHexString(actual.Pixels.AsSpan(0,16))+" original="+Convert.ToHexString(reference.Pixels.AsSpan(0,16)));
                check(name+"-alpha-and-premultiplied-pixels",same);
                check(name+"-96dpi",Math.Abs(actual.Dpi-96)<.1);
                check(name+"-caller-retains-hicon",OwnedGetIconInfo(icon,out var info));
                if(info.Color!=0)OwnedDelete(info.Color);if(info.Mask!=0)OwnedDelete(info.Mask);
            }finally{DestroyIcon(icon);}
        }
        check("null-hicon-refused",NativeMenuIcon.TryEncodeSmall(0) is null);
        nint repeated=OwnedIcon(32,false,false);
        try{
            NativeMenuIcon.TryEncodeSmall(repeated);uint before=OwnedResources(OwnedProcess(),0);
            for(int n=0;n<128;n++)if(NativeMenuIcon.TryEncodeSmall(repeated) is null)throw new InvalidDataException();
            check("icon-copy-bitmaps-released",OwnedResources(OwnedProcess(),0)==before);
        }finally{DestroyIcon(repeated);}
        foreach(bool legacy in new[]{false,true}){
            var resolver=OwnedResolver(legacy);resolver.BeginRead();string? first=resolver.Get("Refresh");
            var initial=System.Text.Json.JsonSerializer.SerializeToElement(resolver.Timing);
            resolver.BeginRead();string? again=resolver.Get("Refresh");
            var cached=System.Text.Json.JsonSerializer.SerializeToElement(resolver.Timing);
            check("new-icons-cache-"+legacy,first is not null&&ReferenceEquals(first,again)&&cached.GetProperty("sourceQueries").GetInt32()==0&&cached.GetProperty("encoded").GetInt32()==0);
            check("new-icons-path-counts-"+legacy,initial.GetProperty("encoded").GetInt32()==13&&initial.GetProperty("smallEncoded").GetInt32()==13);
            check("unknown-type-honest-fallback-"+legacy,resolver.Get("Not registered in this owned fixture") is null);
        }
    }
#endif
    private static ShellNewIcons OwnedResolver(bool legacy){var resolver=new ShellNewIcons();resolver.UseOwnedProvider(legacy);return resolver;}
    internal void UseOwnedProvider(bool legacy)
    {
        queryProvider=(path,folder)=>(OwnedIcon(16,legacy,false),path=="0"?"Refresh":"Owned type "+path);
        loadProvider=resolver=>{for(int n=0;n<13;n++)resolver.Add(n.ToString(),false);};
    }
    [MethodImpl(MethodImplOptions.NoInlining)]private static void OwnedAppearance()=>NativeContinuousCorners.DefaultRoot=Path.GetTempPath();
    [MethodImpl(MethodImplOptions.NoInlining)]private static (int Width,int Height,double Dpi,byte[] Pixels) OwnedPixels(string uri)
    {
        using var stream=new MemoryStream(Convert.FromBase64String(uri[(uri.IndexOf(',')+1)..]));
        var image=BitmapDecoder.Create(stream,BitmapCreateOptions.PreservePixelFormat,BitmapCacheOption.OnLoad).Frames[0];
        var converted=new FormatConvertedBitmap(image,PixelFormats.Pbgra32,null,0);
        byte[] pixels=new byte[image.PixelWidth*image.PixelHeight*4];converted.CopyPixels(pixels,image.PixelWidth*4,0);
        return(image.PixelWidth,image.PixelHeight,image.DpiX,pixels);
    }
    private static nint OwnedIcon(int size,bool legacy,bool mono)
    {
        nint color=0,mask=0;
        try{
            var header=new OwnedHeader{Size=40,Width=size,Height=-size,Planes=1,Bits=32};
            if(!mono){color=OwnedDib(0,ref header,0,out var bits,0,0);if(color==0)throw new InvalidDataException("Owned DIB unavailable.");
                byte[] pixels=new byte[size*size*4];for(int n=0;n<pixels.Length;n+=4){byte alpha=legacy?(byte)0:(byte)((n/4%4)*85);pixels[n]=(byte)(alpha/4);pixels[n+1]=(byte)(alpha/2);pixels[n+2]=alpha;pixels[n+3]=alpha;}
                if(legacy)for(int i=size;i<size*(size-1);i++){pixels[i*4]=72;pixels[i*4+2]=(byte)i;}
                Marshal.Copy(pixels,0,bits,pixels.Length);}
            int stride=(size+15)/16*2;byte[] masks=new byte[stride*size*(mono?2:1)];
            for(int n=0;n<stride;n++)masks[n]=255;
            mask=OwnedBitmap(size,size*(mono?2:1),1,1,masks);if(mask==0)throw new InvalidDataException("Owned mask unavailable.");
            var info=new OwnedIconInfo{IsIcon=true,Color=color,Mask=mask};
            nint icon=OwnedCreateIcon(ref info);if(icon==0)throw new InvalidDataException("Owned HICON unavailable.");return icon;
        }finally{if(color!=0)OwnedDelete(color);if(mask!=0)OwnedDelete(mask);}
    }
    [StructLayout(LayoutKind.Sequential)]private struct OwnedHeader{public uint Size;public int Width,Height;public ushort Planes,Bits;public uint Compression,ImageSize;public int X,Y;public uint Used,Important;}
    [StructLayout(LayoutKind.Sequential)]private struct OwnedIconInfo{[MarshalAs(UnmanagedType.Bool)]public bool IsIcon;public uint X,Y;public nint Mask,Color;}
    [DllImport("gdi32.dll",EntryPoint="CreateDIBSection")]private static extern nint OwnedDib(nint dc,ref OwnedHeader info,uint usage,out nint pixels,nint section,uint offset);
    [DllImport("gdi32.dll",EntryPoint="CreateBitmap")]private static extern nint OwnedBitmap(int width,int height,uint planes,uint bits,byte[] pixels);
    [DllImport("gdi32.dll",EntryPoint="DeleteObject")]private static extern bool OwnedDelete(nint value);
    [DllImport("user32.dll",EntryPoint="CreateIconIndirect")]private static extern nint OwnedCreateIcon(ref OwnedIconInfo info);
    [DllImport("user32.dll",EntryPoint="GetIconInfo")]private static extern bool OwnedGetIconInfo(nint icon,out OwnedIconInfo info);
    [DllImport("user32.dll",EntryPoint="GetGuiResources")]private static extern uint OwnedResources(nint process,uint flags);
    [DllImport("kernel32.dll",EntryPoint="GetCurrentProcess")]private static extern nint OwnedProcess();
}
