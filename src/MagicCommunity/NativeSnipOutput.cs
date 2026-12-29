using System.IO;
using System.Windows.Media.Imaging;
namespace MagicCommunity;

internal static class NativeSnipOutput
{
    internal static async Task SaveNew(string path,BitmapSource image,CancellationToken cancellation,Action<NativeCaptureNotices.Capture>? saved=null)
    {
        if(!image.IsFrozen)throw new InvalidOperationException("截图图像尚未固定。");
        string target=Path.GetFullPath(path),parent=Path.GetDirectoryName(target)!;
        if(!target.EndsWith(".png",StringComparison.OrdinalIgnoreCase))throw new InvalidOperationException("请保存为 PNG。");
        if(File.Exists(target)||Directory.Exists(target))throw new IOException("同名文件已存在，请选择其他文件名；原文件未覆盖。");
        string temporary=Path.Combine(parent,".magic-snip-"+Guid.NewGuid().ToString("N")+".tmp");
        await Task.Run(()=>
        {
            bool created=false;
            try
            {
                cancellation.ThrowIfCancellationRequested();
                using(var file=new FileStream(temporary,FileMode.CreateNew,FileAccess.Write,FileShare.None))
                {
                    created=true;var encoder=new PngBitmapEncoder();encoder.Frames.Add(BitmapFrame.Create(image));encoder.Save(file);file.Flush(true);
                }
                // Identify the bytes we encoded, before the destination can be replaced.
                NativeCaptureNotices.Capture? capture=null;
                if(saved is not null)capture=NativeCaptureNotices.PrepareSnip(temporary,target,image);
                cancellation.ThrowIfCancellationRequested();
                File.Move(temporary,target,false);created=false;
                if(capture is not null)
                {
                    try{saved!(capture);}
                    catch(Exception error)when(error is not OutOfMemoryException){/* Committed output remains successful. */}
                }
            }
            finally {if(created)try{File.Delete(temporary);}catch(IOException){}catch(UnauthorizedAccessException){}}
        },cancellation);
    }
}
