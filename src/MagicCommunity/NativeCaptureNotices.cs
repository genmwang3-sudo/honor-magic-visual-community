using System.Collections.Specialized;
using System.Globalization;
using System.IO;
using System.Runtime.InteropServices;
using System.Text.Json;
using System.Windows;
using System.Windows.Media.Imaging;
using static MagicCommunity.NativeSystemPanel;

namespace MagicCommunity;

internal sealed partial class NativeCaptureNotices
{
    internal const string Package = "Microsoft.ScreenSketch_8wekyb3d8bbwe!";
    private const int Slots = HistoryLimit;
    private const FileAttributes Unavailable = FileAttributes.Directory | FileAttributes.Offline | FileAttributes.ReparsePoint;
    private static readonly Guid Screenshots = new("B7BEDE81-DF94-4682-A7D8-57A52620B86F");
    private static readonly JsonSerializerOptions CaptureJson = new() { PropertyNamingPolicy = JsonNamingPolicy.CamelCase };
    internal sealed record Offer(string Id, DateTime CreatedUtc)
    {
        internal string AppName { get; init; } = "截图工具";
        internal string AppId { get; init; } = Package + "App";
        internal string Detail { get; init; } = "";
    }
    internal sealed record Capture(string Path, string FileTime, string Length, bool Video, string Png)
    {
        [System.Text.Json.Serialization.JsonIgnore]
        internal string? SnipDigest {get;init;}
        internal FileStream OpenVerified()
        {
            var stream=File.OpenRead(Path);
            try
            {
                if(SnipDigest is not null)
                {
                    if(SnipDigest.Length!=64||Stamp(stream.Length)!=Length||Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(stream))!=SnipDigest)
                        throw new IOException("原截图已变化，请恢复原文件后重试。");
                    stream.Position=0;
                }
                return stream;
            }
            catch{stream.Dispose();throw;}
        }
        internal bool IsCurrent()
        {
            try
            {
                var file = new FileInfo(Path);
                return file.Exists && (file.Attributes & Unavailable) == 0 &&
                    Stamp(file.LastWriteTimeUtc.ToFileTimeUtc()) == FileTime && Stamp(file.Length) == Length;
            }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return false; }
        }

        internal DataObject ClipboardData(BitmapSource? bitmap)
        {
            var data = new DataObject();
            if(SnipDigest is null)data.SetFileDropList(new StringCollection { Path });
            else if(bitmap is null)throw new InvalidOperationException("无法读取原截图，请恢复原文件后重试。");
            if (bitmap is not null) data.SetImage(bitmap);
            return data;
        }

        internal BitmapSource? ClipboardImage()
        {
            if (Video) return null;
            try
            {
                using var stream = OpenVerified();
                var frame = BitmapDecoder.Create(stream, BitmapCreateOptions.PreservePixelFormat, BitmapCacheOption.OnDemand).Frames[0];
                if ((long)frame.PixelWidth * frame.PixelHeight > 80_000_000) return null;
                var image = new WriteableBitmap(frame);
                image.Freeze();
                return image;
            }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException or NotSupportedException or FileFormatException or COMException)
            { return null; }
        }
    }

    internal const string SnipApp="MagicCommunity.Snip";
    internal static Capture PrepareSnip(string temporary,string target,BitmapSource image)
    {
        string digest="",png="",stamp="",length="";
        try
        {
            var file=new FileInfo(temporary);
            stamp=Stamp(file.LastWriteTimeUtc.ToFileTimeUtc());length=Stamp(file.Length);
            using var input=File.OpenRead(temporary);
            digest=Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(input));
            var uri=EncodePreview(image);
            if(uri is not null)png=uri[(uri.IndexOf(',')+1)..];
        }
        catch(Exception e)when(e is not OutOfMemoryException){/* Preview failure must not abort Save As. */}
        return new(target,stamp,length,false,png){SnipDigest=digest};
    }

    internal Notice? AddSnip(Capture capture,CancellationToken token)
    {
        var offer=new Offer("snip-"+Guid.NewGuid().ToString("N"),DateTime.UtcNow)
        {
            AppId=SnipApp,AppName="截图工具",
            Detail="截图已保存为 PNG\n点击缩略图复制原图。"
        };
        var keys=Collect([offer],token,_=>capture);
        return keys.Length==1?FindNotice(keys[0]):null;
    }

    internal Capture? Find(string id) => FindNotice(id)?.Media;

    internal static Offer[] Offers(JsonElement provider) => Array(provider, "notifications")
        .Where(item => Text(item, "appId").StartsWith(Package, StringComparison.OrdinalIgnoreCase))
        .Select(item =>
        {
            string id = Text(item, "id");
            return id.Length is > 0 and <= 128 &&
                long.TryParse(Text(item, "createdFileTime"), NumberStyles.None, CultureInfo.InvariantCulture, out long stamp) &&
                stamp > 0 && stamp <= DateTime.MaxValue.ToFileTimeUtc()
                ? new Offer(id, DateTime.FromFileTimeUtc(stamp)) {
                    AppName = Text(item, "appName", "截图工具"),
                    AppId = Text(item, "appId"),
                    Detail = string.Join("\n", Array(item, "text").Where(v=>v.ValueKind==JsonValueKind.String).Select(v=>v.GetString()))
                } : null;
        })
        .OfType<Offer>().DistinctBy(item => item.Id).OrderByDescending(item => item.CreatedUtc).Take(Slots).ToArray();

    internal string[] Collect(Offer[] offers, CancellationToken cancellation,
        Func<Offer, Capture?>? resolve = null)
        => CollectHistory(offers, cancellation, resolve);

    internal void Attach(NativeSystemPanel panel)
        => AttachHistory(panel);

    private Capture? Resolve(Offer offer, IReadOnlySet<string> used, CancellationToken cancellation)
    {
        DateTime age = DateTime.UtcNow;
        if (offer.CreatedUtc < age.AddDays(-2) || offer.CreatedUtc > age.AddSeconds(3)) return null;
        string screenshots = ScreenshotFolder();
        string videos = Environment.GetFolderPath(Environment.SpecialFolder.MyVideos);
        string recordings = videos.Length == 0 ? "" : Path.Combine(videos, "Screen Recordings");
        var capture = Match(offer.CreatedUtc, screenshots, recordings, used);
        if (capture is null && age - offer.CreatedUtc < TimeSpan.FromSeconds(2))
        {
            // A capture toast can arrive while the file is still being closed.
            cancellation.WaitHandle.WaitOne(260);
            cancellation.ThrowIfCancellationRequested();
            capture = Match(offer.CreatedUtc, screenshots, recordings, used);
        }
        if (capture is null) return null;
        var preview=ReadPreview(capture,Key(offer),cancellation);
        return preview.IsCurrent()?preview:null;
    }

    internal static string? ScreenshotThumbnail(string path)
    {
        using var stream = File.OpenRead(path);
        var frame = BitmapDecoder.Create(stream, BitmapCreateOptions.PreservePixelFormat, BitmapCacheOption.OnDemand).Frames[0];
        if ((long)frame.PixelWidth * frame.PixelHeight > 80_000_000) return null;
        using var input = File.OpenRead(path);
        var thumbnail = new BitmapImage();
        thumbnail.BeginInit();
        if (frame.PixelWidth >= frame.PixelHeight) thumbnail.DecodePixelWidth = Math.Min(128, frame.PixelWidth);
        else thumbnail.DecodePixelHeight = Math.Min(128, frame.PixelHeight);
        thumbnail.CacheOption = BitmapCacheOption.OnLoad;
        thumbnail.StreamSource = input;
        thumbnail.EndInit();
        return EncodePreview(thumbnail);
    }

    internal static Capture? Match(DateTime createdUtc, string screenshots, string recordings, IReadOnlySet<string>? used = null)
    {
        var from = createdUtc.AddSeconds(-5);
        var to = createdUtc.AddSeconds(3);
        Capture? match = null;
        double best = double.PositiveInfinity, second = double.PositiveInfinity;
        foreach (var (root, video) in new[] { (screenshots, false), (recordings, true) })
        {
            if (root.Length == 0 || !Path.IsPathFullyQualified(root) || root.StartsWith(@"\\", StringComparison.Ordinal)) continue;
            try
            {
                if (!Directory.Exists(root)) continue;
                int scanned = 0;
                foreach (string path in Directory.EnumerateFiles(root, video ? "*.mp4" : "*.png"))
                {
                    if (++scanned > 4096) return null;
                    // The suffix is shared by the localized automatic filenames.
                    // A random PNG copied into Pictures is not a capture candidate.
                    if (used?.Contains(path) == true) continue;
                    string name = Path.GetFileNameWithoutExtension(path);
                    if (name.Length <= 18 || name[^18] != ' ' ||
                        !DateTime.TryParseExact(name.AsSpan(name.Length - 17), "yyyy-MM-dd HHmmss", CultureInfo.InvariantCulture,
                            DateTimeStyles.AssumeLocal | DateTimeStyles.AdjustToUniversal, out var namedTime) ||
                        namedTime > to || (!video && namedTime < from)) continue;
                    var file = new FileInfo(path);
                    var modified = file.LastWriteTimeUtc;
                    if (!file.Exists || modified < from || modified > to || (file.Attributes & Unavailable) != 0 ||
                        (!video && (file.CreationTimeUtc < from || file.CreationTimeUtc > to)) || file.Length == 0) continue;
                    double distance = Math.Abs((createdUtc - modified).TotalSeconds);
                    if (distance < best)
                    {
                        second = best;
                        best = distance;
                        match = new(path, Stamp(modified.ToFileTimeUtc()), Stamp(file.Length), video, "");
                    }
                    else second = Math.Min(second, distance);
                }
            }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException or ArgumentException) { return null; }
        }
        // Consecutive captures can be matched if the nearest is clearly
        // separated. Two equally plausible files keep the ordinary notice.
        return double.IsPositiveInfinity(second) || best <= 2 && second - best >= 1.25 ? match : null;
    }

    private static string Stamp(long n) => n.ToString(CultureInfo.InvariantCulture);

    private static string ScreenshotFolder()
    {
        const uint dontVerify = 0x4000;
        int result = SHGetKnownFolderPath(in Screenshots, dontVerify, IntPtr.Zero, out IntPtr path);
        try
        {
            if (result == 0 && Marshal.PtrToStringUni(path) is { Length: > 0 } folder) return folder;
            string pictures = Environment.GetFolderPath(Environment.SpecialFolder.MyPictures);
            return pictures.Length == 0 ? "" : Path.Combine(pictures, "Screenshots");
        }
        finally { Marshal.FreeCoTaskMem(path); }
    }

    [DllImport("shell32.dll")]
    private static extern int SHGetKnownFolderPath(in Guid folder, uint flags, IntPtr token, out IntPtr path);
}
