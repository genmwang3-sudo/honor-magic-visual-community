using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace MagicCommunity;

// Windows SDK ABI only. No OCR service, temporary files or app-wide WinRT projection.
// Each call owns its interfaces on one MTA thread and only receives the selected image.
internal static class NativeSnipOcr
{
    internal const int MaxPixels=16*1024*1024;
    internal const string MissingLanguage="未找到可用的 Windows OCR 语言。请先安装与系统语言匹配的文字识别功能。";
    internal const string Unavailable="Windows 文字识别暂不可用，请稍后重试。";
    internal sealed class Problem(string message):Exception(message);
    private static int active;
    internal static Task<SnipPage> Recognize(BitmapSource image,CancellationToken token)=>Recognize(image,token,null);
    internal static Task<SnipPage> Recognize(BitmapSource image,CancellationToken token,SnipOcrPatch? overlay)
    {
        if(overlay is not null&&(!ReferenceEquals(image,overlay.Source)||!overlay.Tile.IsFrozen))throw new Problem(Unavailable);
        if(!image.IsFrozen)throw new Problem(Unavailable);
        return Task.Run(()=>
        {
            token.ThrowIfCancellationRequested();
            if(Interlocked.Exchange(ref active,1)!=0)throw new Problem("上一次识别正在结束，请稍后重试。");
            try
            {
                Check(RoInitialize(1));
                try{return Read(image,token,overlay);}
                finally{RoUninitialize();}
            }
            finally{Volatile.Write(ref active,0);}
        },token);
    }
    internal static void Validate(int width,int height,uint limit)
    {
        if(width<1||height<1||width>limit||height>limit||(long)width*height>MaxPixels)
            throw new Problem("选区尺寸超出识别范围，请缩小选区后重试。");
    }
    // Match the previous RenderTargetBitmap color path. WIC may map a GDI
    // BGRA source to different gray values when converted directly to Gray8.
    // This converter pulls pixels on demand, without a new render surface.
    internal static BitmapSource RecognitionSource(BitmapSource image)=>
        image.Format==PixelFormats.Pbgra32?image:new FormatConvertedBitmap(image,PixelFormats.Pbgra32,null,0);

    private static SnipPage Read(BitmapSource image,CancellationToken token,SnipOcrPatch? overlay)
    {
        using var factory=Factory("Windows.Media.Ocr.OcrEngine","5bffa85a-3384-3540-9940-699120d428a8");
        Check(factory.Method<GetNumber>(6)(factory.Ptr,out uint limit));
        int w=image.PixelWidth,h=image.PixelHeight;
        Validate(w,h,limit);
        image=RecognitionSource(image);
        string tag=System.Globalization.CultureInfo.CurrentUICulture.Name;
        nint enginePtr=tag.StartsWith("zh-",StringComparison.OrdinalIgnoreCase)?LanguageEngine(factory,tag):0;
        bool chinese=enginePtr!=0;
        if(enginePtr==0)Check(factory.Method<GetObject>(10)(factory.Ptr,out enginePtr));
        if(enginePtr==0)throw new Problem(MissingLanguage);
        using var engine=new Reference(enginePtr);
        long deadline=Environment.TickCount64+20000;
        var page=ReadPage(engine,image,token,deadline,overlay);
        if(!chinese)return page;
        token.ThrowIfCancellationRequested();
        var crop=SnipLatinRecovery.Region(page,w,h);
        if(crop.IsEmpty||crop.Width>limit||crop.Height>limit)return page;
        try
        {
            nint english=LanguageEngine(factory,"en-US");
            if(english==0)return page;
            using var latin=new Reference(english);
            BitmapSource patch=overlay?.Crop(crop,token)??new CroppedBitmap(image,crop);
            int scale=crop.Width<=limit/2&&crop.Height<=limit/2&&(long)crop.Width*crop.Height<=360000?2:1;
            if(scale>1)patch=new TransformedBitmap(patch,new ScaleTransform(scale,scale));
            var extra=ReadPage(latin,patch,token,Math.Min(deadline,Environment.TickCount64+1500));
            token.ThrowIfCancellationRequested();
            return SnipLatinRecovery.Merge(page,extra,crop,scale);
        }
        catch(Exception e) when(e is Problem or COMException or ArgumentException or InvalidOperationException)
        {
            token.ThrowIfCancellationRequested();
            return page;
        }
    }

    // Fill the WinRT buffer directly. CreateCopyFromBuffer owns the resulting
    // bitmap, so neither a managed full-frame array nor the temporary IBuffer
    // needs to survive the asynchronous recognition.
    private static Reference GrayBitmap(BitmapSource image,CancellationToken token,SnipOcrPatch? overlay)
    {
        int w=image.PixelWidth,h=image.PixelHeight;
        token.ThrowIfCancellationRequested();
        Validate(w,h,uint.MaxValue);
        int size=checked(w*h);
        using var buffers=Factory("Windows.Storage.Streams.Buffer","71af914d-c10f-484b-bc50-14bc623b3a27");
        using var bitmaps=Factory("Windows.Graphics.Imaging.SoftwareBitmap","df0385db-672f-4a9d-806e-c2442f343e86");
        Check(buffers.Method<CreateBuffer>(6)(buffers.Ptr,(uint)size,out nint bufferPtr));
        using var buffer=new Reference(bufferPtr);
        Check(buffer.Method<GetNumber>(6)(buffer.Ptr,out uint capacity));
        if(capacity<size)throw new Problem(Unavailable);
        Guid byteAccess=new("905a0fef-bc53-11df-8c49-001e4fc686da");
        Check(Marshal.QueryInterface(buffer.Ptr,in byteAccess,out nint accessPtr));
        using var access=new Reference(accessPtr);
        Check(access.Method<GetObject>(3)(access.Ptr,out nint pixels)); // IBufferByteAccess : IUnknown
        if(pixels==0)throw new Problem(Unavailable);
        var gray=new FormatConvertedBitmap(image,PixelFormats.Gray8,null,0);
        gray.CopyPixels(new Int32Rect(0,0,w,h),pixels,size,w);
        overlay?.WriteGray(pixels,w,size);
        Check(buffer.Method<SetLength>(8)(buffer.Ptr,(uint)size));
        token.ThrowIfCancellationRequested();
        Check(bitmaps.Method<CreateBitmap>(9)(bitmaps.Ptr,buffer.Ptr,62,w,h,out nint bitmapPtr)); // Gray8
        return new Reference(bitmapPtr);
    }
    private static SnipPage ReadPage(Reference engine,BitmapSource image,CancellationToken token,long deadline,SnipOcrPatch? overlay=null)
    {
        int w=image.PixelWidth,h=image.PixelHeight;
        using var bitmap=GrayBitmap(image,token,overlay);
        token.ThrowIfCancellationRequested();
        Check(engine.Method<Start>(6)(engine.Ptr,bitmap.Ptr,out nint operationPtr));
        using var operation=new Reference(operationPtr);
        Guid asyncInfo=new("00000036-0000-0000-C000-000000000046");
        Check(Marshal.QueryInterface(operation.Ptr,in asyncInfo,out nint infoPtr));
        using var info=new Reference(infoPtr);
        var status=info.Method<GetNumber>(7);
        // Bounded only to this user-initiated operation. No UI thread waits.
        while(true)
        {
            Check(status(info.Ptr,out uint state));
            if(state!=0)break;
            if(token.IsCancellationRequested||Environment.TickCount64>=deadline)
            {
                info.Method<Cancel>(9)(info.Ptr);
                token.ThrowIfCancellationRequested();
                throw new Problem("识别超时，请缩小选区后重试。");
            }
            Thread.Sleep(40); // The dialog can dispose its token source before the worker unwinds.
        }
        token.ThrowIfCancellationRequested();
        Check(operation.Method<GetObject>(8)(operation.Ptr,out nint resultPtr)); // GetResults
        using var result=new Reference(resultPtr);
        Check(result.Method<GetObject>(6)(result.Ptr,out nint linesPtr));
        using var lines=new Reference(linesPtr);
        Check(lines.Method<GetNumber>(7)(lines.Ptr,out uint count));
        if(count>4096)throw new Problem("文字过多，请缩小选区后重试。");
        var page=new SnipPage.Builder();
        int remaining=65536,wordBudget=16384;
        for(uint i=0;i<count;i++)
        {
            token.ThrowIfCancellationRequested();
            Check(lines.Method<GetAt>(6)(lines.Ptr,i,out nint linePtr));
            using var line=new Reference(linePtr);
            string text=ReadText(line,remaining);
            remaining-=text.Length;
            Check(line.Method<GetObject>(6)(line.Ptr,out nint wordsPtr));
            using var words=new Reference(wordsPtr);
            Check(words.Method<GetNumber>(7)(words.Ptr,out uint size));
            if(size>wordBudget)throw new Problem("文字过多，请缩小选区后重试。");
            wordBudget-=(int)size;
            var tokens=new List<SnipWord>((int)size);
            int budget=text.Length;
            for(uint n=0;n<size;n++)
            {
                token.ThrowIfCancellationRequested();
                Check(words.Method<GetAt>(6)(words.Ptr,n,out nint ptr));
                using var word=new Reference(ptr);
                Check(word.Method<GetBox>(6)(word.Ptr,out var box));
                if(!float.IsFinite(box.X+box.Y+box.Width+box.Height)||box.Width<=0||box.Height<=0)continue;
                string part=ReadText(word,budget);
                budget-=part.Length;
                tokens.Add(new(part,Rect.Intersect(new Rect(0,0,w,h),new Rect(box.X,box.Y,box.Width,box.Height))));
            }
            page.Add(text,tokens);
        }
        return page.Build();
    }
    // An absent optional recognizer must not prevent copying the original result.
    private static nint LanguageEngine(Reference factory,string tag)
    {
        try{
            using var languages=Factory("Windows.Globalization.Language","9b0252ac-0c27-44f8-b792-9793fb66c63e");
            Check(WindowsCreateString(tag,tag.Length,out nint value));
            try{
                Check(languages.Method<CreateObject>(6)(languages.Ptr,value,out nint ptr));
                using var language=new Reference(ptr);
                Check(factory.Method<CreateObject>(9)(factory.Ptr,language.Ptr,out nint selected));
                return selected;
            }
            finally{WindowsDeleteString(value);}
        }
        catch(Problem){return 0;}
    }
    private delegate int CreateObject(nint self,nint input,out nint result);
    [StructLayout(LayoutKind.Sequential)]
    private struct WordBox { public float X,Y,Width,Height; }
    private delegate int GetBox(nint self,out WordBox box);
    private static string ReadText(Reference item,int budget)
    {
        Check(item.Method<GetObject>(7)(item.Ptr,out nint value));
        try
        {
            var chars=WindowsGetStringRawBuffer(value,out uint length);
            if(length>budget)throw new Problem("文字过多，请缩小选区后重试。");
            return length==0?"":Marshal.PtrToStringUni(chars,(int)length)!;
        }
        finally{WindowsDeleteString(value);}
    }

    // SDK headers windows.media.ocr.h, windows.graphics.imaging.h,
    // windows.storage.streams.h, robuffer.h and asyncinfo.h. IInspectable owns slots 0..5.
    private sealed class Reference(nint ptr):IDisposable
    {
        internal readonly nint Ptr=ptr!=0?ptr:throw new Problem(Unavailable);
        internal T Method<T>(int slot) where T:Delegate=>
            Marshal.GetDelegateForFunctionPointer<T>(Marshal.ReadIntPtr(Marshal.ReadIntPtr(Ptr),slot*IntPtr.Size));
        public void Dispose()=>Marshal.Release(Ptr);
    }
    private static Reference Factory(string name,string iid)
    {
        Check(WindowsCreateString(name,name.Length,out nint value));
        try
        {
            Guid id=new(iid);
            Check(RoGetActivationFactory(value,ref id,out nint ptr));
            return new Reference(ptr);
        }
        finally{WindowsDeleteString(value);}
    }
    private static void Check(int hr){if(hr<0)throw new Problem(Unavailable);}
    private delegate int GetNumber(nint self,out uint value);
    private delegate int GetObject(nint self,out nint value);
    private delegate int GetAt(nint self,uint index,out nint value);
    private delegate int CreateBuffer(nint self,uint capacity,out nint value);
    private delegate int SetLength(nint self,uint length);
    private delegate int CreateBitmap(nint self,nint buffer,int format,int width,int height,out nint value);
    private delegate int Start(nint self,nint bitmap,out nint operation);
    private delegate int Cancel(nint self);
    [DllImport("combase.dll")]private static extern int RoInitialize(int mode);
    [DllImport("combase.dll")]private static extern void RoUninitialize();
    [DllImport("combase.dll")]private static extern int RoGetActivationFactory(nint name,ref Guid iid,out nint value);
    [DllImport("combase.dll",CharSet=CharSet.Unicode,ExactSpelling=true)]private static extern int WindowsCreateString(string text,int size,out nint value);
    [DllImport("combase.dll")]private static extern int WindowsDeleteString(nint value);
    [DllImport("combase.dll")]private static extern nint WindowsGetStringRawBuffer(nint value,out uint size);
}
