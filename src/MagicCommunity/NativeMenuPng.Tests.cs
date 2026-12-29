using System.IO;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace MagicCommunity;

internal static class NativeMenuPngTests
{
    internal static void Check(Action<string,bool> check)
    {
        BitmapSource Read(string uri,out double dpi)
        {
            using var stream=new MemoryStream(Convert.FromBase64String(uri[22..]));
            var frame=BitmapDecoder.Create(stream,BitmapCreateOptions.PreservePixelFormat,BitmapCacheOption.OnLoad).Frames[0];
            dpi=frame.DpiX;var result=new FormatConvertedBitmap(frame,PixelFormats.Bgra32,null,0);result.Freeze();return result;
        }
        byte[] Pixels(int width,int height,bool opaque=false)
        {
            var bytes=new byte[width*height*4];byte[] alphas=[0,1,7,16,64,127,128,200,254,255];
            for(int i=0;i<width*height;i++){
                byte a=opaque?(byte)255:alphas[i%alphas.Length];bytes[i*4+3]=a;
                for(int c=0;c<3;c++)bytes[i*4+c]=(byte)((((i*73+c*97)%256)*a+127)/255);
            }return bytes;
        }
        void Compare(string name,byte[] pixels,int width,int height,bool opaque=false)
        {
            string light=NativeMenuBitmap.EncodePixels(pixels,width,height,opaque)??throw new InvalidDataException();
            string old=NativeMenuBitmap.EncodePixels(pixels,width,height,opaque,(_,_,_)=>throw new IOException("Owned fallback"))??throw new InvalidDataException();
            var first=Read(light,out double dpi);var reference=Read(old,out double oldDpi);
            byte[] a=new byte[pixels.Length],b=new byte[pixels.Length];first.CopyPixels(a,width*4,0);reference.CopyPixels(b,width*4,0);
            check(name+"-dimensions",first.PixelWidth==width&&first.PixelHeight==height);
            check(name+"-96dpi",Math.Abs(dpi-96)<.1&&Math.Abs(dpi-oldDpi)<.1);
            check(name+"-alpha-exact",Enumerable.Range(0,width*height).All(i=>a[i*4+3]==pixels[i*4+3]&&a[i*4+3]==b[i*4+3]));
            check(name+"-straight-colors-within-rounding",Enumerable.Range(0,pixels.Length).Where(i=>i%4!=3).All(i=>Math.Abs(a[i]-b[i])<=1));
            check(name+"-transport-bound",Convert.FromBase64String(light[22..]).Length<=65536);
        }
        foreach(var size in new[]{(1,1),(3,2),(16,16),(32,32),(64,64)})Compare("small-"+size.Item1+"x"+size.Item2,Pixels(size.Item1,size.Item2),size.Item1,size.Item2);
        Compare("small-opaque",Pixels(16,16,true),16,16,true);
        foreach(var size in new[]{(65,3),(3,65)}){
            int calls=0;byte[] pixels=Pixels(size.Item1,size.Item2);
            string? result=NativeMenuBitmap.EncodePixels(pixels,size.Item1,size.Item2,false,(_,_,_)=>{calls++;throw new IOException();});
            var image=Read(result!,out _);check("large-keeps-existing-path-"+size,calls==0&&image.PixelWidth==size.Item1&&image.PixelHeight==size.Item2);
        }
        foreach(Exception error in new Exception[]{new IOException(),new NotSupportedException(),new ArgumentException(),new InvalidOperationException()}){
            int calls=0;var pixels=Pixels(4,4);
            var value=NativeMenuBitmap.EncodePixels(pixels,4,4,false,(_,_,_)=>{calls++;throw error;});
            var image=Read(value!,out _);check("codec-failure-falls-back-"+error.GetType().Name,calls==1&&image.PixelWidth==4&&image.PixelHeight==4);
        }
        bool oom=false;try{NativeMenuBitmap.EncodePixels(Pixels(2,2),2,2,false,(_,_,_)=>throw new OutOfMemoryException("Owned allocation failure"));}catch(OutOfMemoryException){oom=true;}
        check("allocation-failure-is-not-swallowed",oom);
        foreach(var size in new[]{(0,1),(1,0),(65,1),(1,65)}){
            bool rejected=false;try{NativeMenuPng.Encode([],size.Item1,size.Item2);}catch(ArgumentException){rejected=true;}check("codec-rejects-bounds-"+size,rejected);
        }
        bool shortData=false;try{NativeMenuPng.Encode(new byte[3],1,1);}catch(ArgumentException){shortData=true;}check("codec-rejects-short-pixels",shortData);
        check("native-alpha-opacity-and-handle-ownership",NativeMenuBitmap.TestAlphaAndOwnership());
    }
}
