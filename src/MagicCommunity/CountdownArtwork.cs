using System.IO;
using System.Security.Cryptography;
using System.Windows.Media.Imaging;

namespace MagicCommunity;

// User-selected assets, separate from transient covers and the 16 KiB layout record.
// The original path, metadata and full-resolution image never enter the IPC stream.
internal static class CountdownArtwork
{
    const int MaxBytes=256*1024;
    private static string DirectoryFor(string root)=>Path.Combine(root,"data","card-assets","countdown");

    internal static string Import(string root,string file)
    {
        if(!Path.IsPathFullyQualified(file)||file.StartsWith(@"\\",StringComparison.Ordinal)||
            new DriveInfo(Path.GetPathRoot(file)!).DriveType==DriveType.Network)
            throw new LayoutEditException("请选择本机静态图片。");
        try{
            using var input=File.OpenRead(file);
            if(input.Length is <=0 or >32*1024*1024)throw new InvalidDataException();
            var decoder=BitmapDecoder.Create(input,BitmapCreateOptions.PreservePixelFormat,BitmapCacheOption.OnDemand);
            if(decoder is not (PngBitmapDecoder or JpegBitmapDecoder or BmpBitmapDecoder)||decoder.Frames.Count!=1)
                throw new InvalidDataException();
            var source=decoder.Frames[0];
            if(source.PixelWidth<=0||source.PixelHeight<=0||(long)source.PixelWidth*source.PixelHeight>40000000||
               Math.Max(source.PixelWidth,source.PixelHeight)>16384)throw new InvalidDataException();
            double scale=Math.Min(1,768d/Math.Max(source.PixelWidth,source.PixelHeight));
            BitmapSource image=scale<1?new TransformedBitmap(source,new System.Windows.Media.ScaleTransform(scale,scale)):source;
            // Opaque JPEG is the same bounded input as the music artwork decoder.
            foreach(int quality in new[]{90,76,58,40}){
                var encoder=new JpegBitmapEncoder{QualityLevel=quality};
                encoder.Frames.Add(BitmapFrame.Create(image,null,null,null));
                using var stream=new MemoryStream();
                encoder.Save(stream);
                if(stream.Length>MaxBytes)continue;
                var bytes=stream.ToArray();
                string key=Convert.ToHexString(SHA256.HashData(bytes));
                string dir=DirectoryFor(root);
                Directory.CreateDirectory(dir);
                var path=Path.Combine(dir,key+".jpg");
                if(Read(root,key)==null){
                    using var output=new FileStream(path,FileMode.CreateNew,FileAccess.Write,FileShare.None);
                    output.Write(bytes);
                }
                return key;
            }
        }catch(Exception ex)when(ex is not OutOfMemoryException){
            throw new LayoutEditException("无法导入背景，请选择可读取的本机静态 PNG、JPEG 或 BMP 图片（限 32 MiB、4000 万像素）。");
        }
        throw new LayoutEditException("背景图片过于复杂，请尝试较小的图片。");
    }

    internal static string? Read(string root,string key)
    {
        if(key.Length!=64||!key.All(char.IsAsciiHexDigitUpper))return null;
        try{
            using var input=File.OpenRead(Path.Combine(DirectoryFor(root),key+".jpg"));
            if(input.Length is <=0 or >MaxBytes)return null;
            var bytes=new byte[(int)input.Length];input.ReadExactly(bytes);
            return Convert.ToHexString(SHA256.HashData(bytes))==key?Convert.ToBase64String(bytes):null;
        }catch(Exception ex)when(ex is IOException or UnauthorizedAccessException){return null;}
    }
}
