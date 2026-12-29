using System.Collections.Specialized;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Windows;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace MagicCommunity;

internal sealed class ClipboardEntry
{
    public string Id { get; set; } = "";
    public string Kind { get; set; } = "text";
    public string Text { get; set; } = "";
    public string ImagePath { get; set; } = "";
    public List<string> Files { get; set; } = [];
    public string Hash { get; set; } = "";
    public bool Pinned { get; set; }
    public long CreatedUnix { get; set; }
    public int UseCount { get; set; }
    public string SourceApp { get; set; } = "";
    public int ImageWidth { get; set; }
    public int ImageHeight { get; set; }
}

internal sealed class ClipboardHistoryService : IDisposable
{
    private const int MaxEntries = 200;
    private const int MaxImages = 50;
    private const int MaxTextLength = 65536;
    private const int ClipboardRetryCount = 4;
    private const int ClipboardRetryDelayMs = 25;
    private static readonly HashSet<string> ImageExtensions = new(StringComparer.OrdinalIgnoreCase)
    {
        ".png", ".jpg", ".jpeg", ".bmp", ".webp", ".gif"
    };

    private readonly string storePath;
    private readonly string imageDir;
    private readonly object gate = new();
    private readonly List<ClipboardEntry> entries = [];
    private HwndSource? listener;
    private uint excludeFormat, ignoreFormat, historyFlagFormat;
    private bool enabled, suppressNext, disposed;
    private uint lastSequence;
    private int retentionDays;
    private bool clearOnExit;
    private string sortOrder = "recent";
    private bool captureText = true, captureLinks = true, captureImages = true, captureFiles = true;

    internal event Action? Changed;
    internal event Action<ClipboardEntry>? ImageCaptured;
    internal event Action<ClipboardEntry>? EntryCaptured;

    internal ClipboardHistoryService(string root)
    {
        storePath = Path.Combine(root, "data", "clipboard-history.json");
        imageDir = Path.Combine(root, "data", "clipboard-images");
        Load();
    }

    private void Load()
    {
        try
        {
            if (!File.Exists(storePath)) return;
            var loaded = JsonSerializer.Deserialize<List<ClipboardEntry>>(File.ReadAllText(storePath));
            if (loaded is not null)
            {
                lock (gate) { entries.Clear(); entries.AddRange(loaded.Take(MaxEntries)); }
            }
        }
        catch { }
    }

    private void Save()
    {
        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(storePath)!);
            List<ClipboardEntry> snap;
            lock (gate) { snap = entries.ToList(); }
            StateStore.AtomicWrite(storePath, JsonSerializer.Serialize(snap, StateStore.Json), null);
        }
        catch { }
    }

    internal void ApplyPolicy(CommunityPreferences prefs)
    {
        retentionDays = prefs.ClipboardRetentionDays is 1 or 7 or 30 ? prefs.ClipboardRetentionDays : 0;
        clearOnExit = prefs.ClipboardClearOnExit;
        sortOrder = prefs.ClipboardSortOrder == "most-used" ? "most-used" : "recent";
        captureText = prefs.ClipboardCaptureText;
        captureLinks = prefs.ClipboardCaptureLinks;
        captureImages = prefs.ClipboardCaptureImages;
        captureFiles = prefs.ClipboardCaptureFiles;
        PruneExpired();
    }

    internal int PruneExpired(long? nowUnix = null)
    {
        if (retentionDays <= 0) return 0;
        long cutoff = (nowUnix ?? DateTimeOffset.UtcNow.ToUnixTimeSeconds()) - retentionDays * 86400L;
        List<string> removed = [];
        int count = 0;
        lock (gate)
        {
            for (int i = entries.Count - 1; i >= 0; i--)
            {
                if (entries[i].Pinned || entries[i].CreatedUnix >= cutoff) continue;
                if (!string.IsNullOrEmpty(entries[i].ImagePath)) removed.Add(entries[i].ImagePath);
                entries.RemoveAt(i);
                count++;
            }
        }
        if (count > 0)
        {
            DeleteOrphanImages(removed);
            Save();
            Changed?.Invoke();
        }
        return count;
    }

    internal void SetEnabled(bool value)
    {
        if (disposed || enabled == value) return;
        enabled = value;
        if (value)
        {
            excludeFormat = RegisterClipboardFormat("ExcludeClipboardContentFromMonitorProcessing");
            ignoreFormat = RegisterClipboardFormat("Clipboard Viewer Ignore");
            historyFlagFormat = RegisterClipboardFormat("CanIncludeInClipboardHistory");
            var parameters = new HwndSourceParameters("Magic clipboard history listener") { ParentWindow = new IntPtr(-3) };
            listener = new HwndSource(parameters);
            listener.AddHook(WndProc);
            AddClipboardFormatListener(listener.Handle);
            lastSequence = GetClipboardSequenceNumber();
        }
        else Detach();
    }

    private void Detach()
    {
        if (listener is null) return;
        if (!listener.IsDisposed)
        {
            RemoveClipboardFormatListener(listener.Handle);
            listener.RemoveHook(WndProc);
            listener.Dispose();
        }
        listener = null;
    }

    private IntPtr WndProc(IntPtr hwnd, int msg, IntPtr wParam, IntPtr lParam, ref bool handled)
    {
        if (msg == 0x031D && enabled && !disposed) CaptureCurrent();
        return IntPtr.Zero;
    }

    private bool IsSensitive()
    {
        if (excludeFormat != 0 && IsClipboardFormatAvailable(excludeFormat)) return true;
        if (ignoreFormat != 0 && IsClipboardFormatAvailable(ignoreFormat)) return true;
        if (historyFlagFormat != 0 && IsClipboardFormatAvailable(historyFlagFormat))
        {
            try
            {
                var obj = Clipboard.GetData("CanIncludeInClipboardHistory");
                if (obj is MemoryStream ms && ms.Length >= 4)
                {
                    Span<byte> buf = stackalloc byte[4];
                    if (ms.Read(buf) == 4 && BitConverter.ToInt32(buf) == 0) return true;
                }
            }
            catch { }
        }
        return false;
    }

    private void CaptureCurrent()
    {
        uint seq = GetClipboardSequenceNumber();
        if (seq == lastSequence) return;
        if (suppressNext) { lastSequence = seq; suppressNext = false; return; }

        bool accessible = false;
        try
        {
            if (IsSensitive()) { lastSequence = seq; return; }
            string sourceApp = CaptureForegroundProcessName();

            bool hasFiles = false;
            bool hasImage = false;
            bool hasText = false;
            if (!TryClipboardRead(() =>
            {
                bool f = Clipboard.ContainsFileDropList();
                bool img = Clipboard.ContainsData("PNG") || Clipboard.ContainsImage() || Clipboard.ContainsData(DataFormats.Dib);
                bool txt = Clipboard.ContainsText();
                return (f, img, txt);
            }, out var flags))
            {
                return;
            }
            accessible = true;
            lastSequence = seq;
            (hasFiles, hasImage, hasText) = flags;

            if (hasFiles && captureFiles)
            {
                if (TryClipboardRead(() => Clipboard.GetFileDropList().Cast<string>().Where(f => !string.IsNullOrWhiteSpace(f)).Take(64).ToList(), out var files) && files.Count > 0)
                {
                    bool singleImageWithBitmap = hasImage && files.Count == 1 && ImageExtensions.Contains(Path.GetExtension(files[0]));
                    if (!singleImageWithBitmap)
                    {
                        string summary = files.Count == 1 ? Path.GetFileName(files[0]) : $"{Path.GetFileName(files[0])} 等 {files.Count} 个文件";
                        var fileEntry = new ClipboardEntry
                        {
                            Id = Guid.NewGuid().ToString("N"),
                            Kind = "files",
                            Text = summary,
                            Files = files,
                            Hash = HashString("files:" + string.Join("|", files)),
                            CreatedUnix = DateTimeOffset.UtcNow.ToUnixTimeSeconds(),
                            SourceApp = sourceApp
                        };
                        AddEntry(fileEntry);
                        EntryCaptured?.Invoke(fileEntry);
                        return;
                    }
                }
            }

            if (hasImage && captureImages)
            {
                var img = TryReadClipboardImage();
                if (img is not null && img.PixelWidth > 0 && img.PixelHeight > 0 && (long)img.PixelWidth * img.PixelHeight <= 25_000_000)
                {
                    byte[] bytes = EncodePng(img);
                    if (bytes.Length > 0 && bytes.Length <= 16 * 1024 * 1024)
                    {
                        string hash = Convert.ToHexString(SHA256.HashData(bytes))[..16].ToLowerInvariant();
                        Directory.CreateDirectory(imageDir);
                        string path = Path.Combine(imageDir, hash + ".png");
                        if (!File.Exists(path)) File.WriteAllBytes(path, bytes);
                        var imgEntry = new ClipboardEntry
                        {
                            Id = Guid.NewGuid().ToString("N"),
                            Kind = "image",
                            Text = $"图片 {img.PixelWidth} × {img.PixelHeight}",
                            ImagePath = path,
                            Hash = "img:" + hash,
                            CreatedUnix = DateTimeOffset.UtcNow.ToUnixTimeSeconds(),
                            SourceApp = sourceApp,
                            ImageWidth = img.PixelWidth,
                            ImageHeight = img.PixelHeight
                        };
                        AddEntry(imgEntry);
                        ImageCaptured?.Invoke(imgEntry);
                        EntryCaptured?.Invoke(imgEntry);
                        return;
                    }
                }
            }

            if (hasText && TryClipboardRead(() => Clipboard.GetText(), out var text) && !string.IsNullOrEmpty(text))
            {
                if (text.Length > MaxTextLength) text = text[..MaxTextLength];
                string trimmed = text.Trim();
                string kind = Uri.TryCreate(trimmed, UriKind.Absolute, out var u) && u.Scheme is "http" or "https" ? "link" : "text";
                if ((kind == "link" && !captureLinks) || (kind == "text" && !captureText)) return;
                var textEntry = new ClipboardEntry
                {
                    Id = Guid.NewGuid().ToString("N"),
                    Kind = kind,
                    Text = text,
                    Hash = HashString("txt:" + text),
                    CreatedUnix = DateTimeOffset.UtcNow.ToUnixTimeSeconds(),
                    SourceApp = sourceApp
                };
                AddEntry(textEntry);
                EntryCaptured?.Invoke(textEntry);
            }
        }
        catch (COMException)
        {
            if (!accessible) lastSequence = 0;
        }
        catch { }
    }

    internal static BitmapSource NormalizeClipboardImage(BitmapSource source) =>
        NormalizeClipboardImage(source, out _);

    internal static BitmapSource NormalizeClipboardImage(BitmapSource source, out bool repaired)
    {
        repaired = false;
        int w = source.PixelWidth;
        int h = source.PixelHeight;
        if (w <= 0 || h <= 0)
        {
            if (source.CanFreeze && !source.IsFrozen) source.Freeze();
            return source;
        }

        if (source.Format == PixelFormats.Bgr32 || source.Format == PixelFormats.Bgr24 ||
            source.Format == PixelFormats.Rgb24 || source.Format == PixelFormats.Gray8 ||
            source.Format == PixelFormats.Indexed8)
        {
            if (source.CanFreeze && !source.IsFrozen) source.Freeze();
            return source;
        }

        BitmapSource src = source;
        if (src.Format != PixelFormats.Bgra32 && src.Format != PixelFormats.Pbgra32)
        {
            src = new FormatConvertedBitmap(source, PixelFormats.Bgra32, null, 0);
        }

        int stride = w * 4;
        byte[] pixels = new byte[stride * h];
        src.CopyPixels(pixels, stride, 0);

        bool anyAlphaNonZero = false;
        for (int i = 3; i < pixels.Length; i += 4)
        {
            if (pixels[i] != 0)
            {
                anyAlphaNonZero = true;
                break;
            }
        }

        if (anyAlphaNonZero)
        {
            if (source.CanFreeze && !source.IsFrozen) source.Freeze();
            return source;
        }

        repaired = true;
        double dpiX = source.DpiX > 0 ? source.DpiX : 96;
        double dpiY = source.DpiY > 0 ? source.DpiY : 96;
        var opaque = BitmapSource.Create(w, h, dpiX, dpiY, PixelFormats.Bgr32, null, pixels, stride);
        opaque.Freeze();
        return opaque;
    }

    internal static BitmapSource? LoadImageForDisplay(string path, int decodePixelWidth = 0) =>
        LoadImageForDisplay(path, decodePixelWidth, out _);

    internal static BitmapSource? LoadImageForDisplay(string path, int decodePixelWidth, out bool repaired)
    {
        repaired = false;
        if (string.IsNullOrEmpty(path) || !File.Exists(path)) return null;
        try
        {
            byte[] bytes = File.ReadAllBytes(path);
            if (bytes.Length == 0) return null;

            BitmapSource normalized;
            using (var rawMs = new MemoryStream(bytes))
            {
                // Decode at full resolution first: setting DecodePixelWidth on an A=0 PNG
                // causes WIC to premultiply-scale (RGB * 0 = 0), wiping pixels to black.
                var frame = BitmapFrame.Create(rawMs, BitmapCreateOptions.PreservePixelFormat, BitmapCacheOption.OnLoad);
                normalized = NormalizeClipboardImage(frame, out repaired);
            }

            if (repaired)
            {
                byte[] fixedBytes = EncodePng(normalized);
                if (fixedBytes.Length > 0)
                {
                    bytes = fixedBytes;
                    try { File.WriteAllBytes(path, fixedBytes); } catch { }
                }
            }

            if (decodePixelWidth > 0 && normalized.PixelWidth > decodePixelWidth)
            {
                using var scaledMs = new MemoryStream(bytes);
                var bmp = new BitmapImage();
                bmp.BeginInit();
                bmp.CacheOption = BitmapCacheOption.OnLoad;
                bmp.DecodePixelWidth = decodePixelWidth;
                bmp.StreamSource = scaledMs;
                bmp.EndInit();
                bmp.Freeze();
                return bmp;
            }

            if (normalized.CanFreeze && !normalized.IsFrozen) normalized.Freeze();
            return normalized;
        }
        catch { return null; }
    }

    private static BitmapSource? TryReadClipboardImage()
    {
        if (TryClipboardRead(() => Clipboard.ContainsData("PNG") ? Clipboard.GetData("PNG") : null, out var pngData))
        {
            var decoded = DecodePngDataObject(pngData);
            if (IsValidDimensions(decoded)) return NormalizeClipboardImage(decoded!);
        }

        if (TryClipboardRead(() => Clipboard.ContainsImage() ? Clipboard.GetImage() : null, out var wpfImg) &&
            IsValidDimensions(wpfImg))
        {
            return NormalizeClipboardImage(wpfImg!);
        }

        if (TryClipboardRead(() => Clipboard.ContainsData(DataFormats.Dib) ? Clipboard.GetData(DataFormats.Dib) : null, out var dibData))
        {
            var decoded = DecodeDibDataObject(dibData);
            if (IsValidDimensions(decoded)) return NormalizeClipboardImage(decoded!);
        }

        return null;
    }

    private static bool IsValidDimensions(BitmapSource? img) =>
        img is not null && img.PixelWidth > 0 && img.PixelHeight > 0 && (long)img.PixelWidth * img.PixelHeight <= 25_000_000;

    private static BitmapSource? DecodePngDataObject(object? data)
    {
        try
        {
            MemoryStream? ms = data switch
            {
                MemoryStream m => new MemoryStream(m.ToArray()),
                byte[] b when b.Length > 0 => new MemoryStream(b),
                _ => null
            };
            if (ms is null) return null;
            using (ms)
            {
                var frame = BitmapFrame.Create(ms, BitmapCreateOptions.PreservePixelFormat, BitmapCacheOption.OnLoad);
                if (frame.CanFreeze && !frame.IsFrozen) frame.Freeze();
                return frame;
            }
        }
        catch { return null; }
    }

    private static BitmapSource? DecodeDibDataObject(object? data)
    {
        try
        {
            if (data is not MemoryStream rawStream) return null;
            byte[] dib = rawStream.ToArray();
            if (dib.Length < 40) return null;

            int biSize = BitConverter.ToInt32(dib, 0);
            if (biSize < 40 || biSize > dib.Length) return null;

            ushort biBitCount = BitConverter.ToUInt16(dib, 14);
            uint biCompression = BitConverter.ToUInt32(dib, 16);
            uint biClrUsed = BitConverter.ToUInt32(dib, 32);

            int colorTableBytes = 0;
            if (biClrUsed > 0) colorTableBytes = (int)(biClrUsed * 4);
            else if (biBitCount <= 8) colorTableBytes = (1 << biBitCount) * 4;
            else if (biSize == 40 && (biCompression == 3 || biCompression == 6))
                colorTableBytes = biCompression == 6 ? 16 : 12;

            int pixelOffset = 14 + biSize + colorTableBytes;
            int totalSize = 14 + dib.Length;
            if (pixelOffset <= 14 || pixelOffset >= totalSize) return null;

            using var bmpStream = new MemoryStream(totalSize);
            Span<byte> header = stackalloc byte[14];
            header[0] = (byte)'B';
            header[1] = (byte)'M';
            BitConverter.TryWriteBytes(header.Slice(2, 4), totalSize);
            BitConverter.TryWriteBytes(header.Slice(10, 4), pixelOffset);
            bmpStream.Write(header);
            bmpStream.Write(dib, 0, dib.Length);
            bmpStream.Position = 0;

            var frame = BitmapFrame.Create(bmpStream, BitmapCreateOptions.PreservePixelFormat, BitmapCacheOption.OnLoad);
            if (frame.CanFreeze && !frame.IsFrozen) frame.Freeze();
            return frame;
        }
        catch { return null; }
    }

    private static byte[] EncodePng(BitmapSource img)
    {
        var encoder = new PngBitmapEncoder();
        encoder.Frames.Add(BitmapFrame.Create(img));
        using var ms = new MemoryStream();
        encoder.Save(ms);
        return ms.ToArray();
    }

    private static bool TryClipboardAction(Action action)
    {
        for (int attempt = 0; attempt < ClipboardRetryCount; attempt++)
        {
            try
            {
                action();
                return true;
            }
            catch (COMException) when (attempt < ClipboardRetryCount - 1)
            {
                Thread.Sleep(ClipboardRetryDelayMs);
            }
            catch { return false; }
        }
        return false;
    }

    private static bool TryClipboardRead<T>(Func<T> reader, out T value)
    {
        for (int attempt = 0; attempt < ClipboardRetryCount; attempt++)
        {
            try
            {
                value = reader();
                return true;
            }
            catch (COMException) when (attempt < ClipboardRetryCount - 1)
            {
                Thread.Sleep(ClipboardRetryDelayMs);
            }
            catch
            {
                value = default!;
                return false;
            }
        }
        value = default!;
        return false;
    }

    internal void AddEntry(ClipboardEntry entry)
    {
        List<string> removedImages = [];
        lock (gate)
        {
            int existing = entries.FindIndex(e => e.Hash == entry.Hash);
            if (existing >= 0)
            {
                entry.Pinned = entries[existing].Pinned;
                entry.Id = entries[existing].Id;
                entries.RemoveAt(existing);
            }
            entries.Insert(0, entry);
            PruneLocked(removedImages);
        }
        DeleteOrphanImages(removedImages);
        Save();
        Changed?.Invoke();
    }

    private void PruneLocked(List<string> removedImages)
    {
        int imgCount = entries.Count(e => e.Kind == "image");
        for (int i = entries.Count - 1; i >= 0 && (entries.Count > MaxEntries || imgCount > MaxImages); i--)
        {
            if (entries[i].Pinned) continue;
            if (entries[i].Kind == "image" && (imgCount > MaxImages || entries.Count > MaxEntries))
            {
                if (!string.IsNullOrEmpty(entries[i].ImagePath)) removedImages.Add(entries[i].ImagePath);
                imgCount--;
                entries.RemoveAt(i);
            }
            else if (entries.Count > MaxEntries) entries.RemoveAt(i);
        }
    }

    private void DeleteOrphanImages(List<string> paths)
    {
        foreach (string path in paths)
        {
            try
            {
                bool stillUsed;
                lock (gate) { stillUsed = entries.Any(e => string.Equals(e.ImagePath, path, StringComparison.OrdinalIgnoreCase)); }
                if (!stillUsed && File.Exists(path)) File.Delete(path);
            }
            catch { }
        }
    }

    internal List<ClipboardEntry> Query(string search, string category = "all", int limit = 80)
    {
        string q = (search ?? "").Trim();
        List<ClipboardEntry> snap;
        lock (gate) { snap = entries.ToList(); }

        var filtered = snap.Where(e => category switch
        {
            "text" => e.Kind is "text" or "link",
            "image" => e.Kind == "image",
            "files" => e.Kind == "files",
            "pinned" => e.Pinned,
            _ => true
        });

        if (q.Length > 0)
        {
            var regex = ChinesePinyin.TryParseRegex(q);
            filtered = filtered.Where(e =>
            {
                if (regex is not null)
                {
                    try { return regex.IsMatch(e.Text); }
                    catch { return false; }
                }
                return e.Text.Contains(q, StringComparison.OrdinalIgnoreCase) ||
                       e.Files.Any(f => f.Contains(q, StringComparison.OrdinalIgnoreCase));
            });
        }

        return (sortOrder == "most-used"
            ? filtered.OrderByDescending(e => e.Pinned).ThenByDescending(e => e.UseCount).ThenByDescending(e => e.CreatedUnix)
            : filtered.OrderByDescending(e => e.Pinned).ThenByDescending(e => e.CreatedUnix))
            .Take(limit).ToList();
    }

    internal bool TogglePin(string id)
    {
        bool pinned = false;
        lock (gate)
        {
            var item = entries.FirstOrDefault(e => e.Id == id);
            if (item is null) return false;
            item.Pinned = !item.Pinned;
            pinned = item.Pinned;
        }
        Save();
        Changed?.Invoke();
        return pinned;
    }

    internal void Delete(string id)
    {
        List<string> removed = [];
        lock (gate)
        {
            int idx = entries.FindIndex(e => e.Id == id);
            if (idx < 0) return;
            if (!string.IsNullOrEmpty(entries[idx].ImagePath)) removed.Add(entries[idx].ImagePath);
            entries.RemoveAt(idx);
        }
        DeleteOrphanImages(removed);
        Save();
        Changed?.Invoke();
    }

    internal int ClearUnpinned()
    {
        List<string> removed = [];
        int count = 0;
        lock (gate)
        {
            for (int i = entries.Count - 1; i >= 0; i--)
            {
                if (entries[i].Pinned) continue;
                if (!string.IsNullOrEmpty(entries[i].ImagePath)) removed.Add(entries[i].ImagePath);
                entries.RemoveAt(i);
                count++;
            }
        }
        DeleteOrphanImages(removed);
        Save();
        Changed?.Invoke();
        return count;
    }

    internal int CountPinned()
    {
        lock (gate) return entries.Count(e => e.Pinned);
    }

    internal void CopyOnly(ClipboardEntry entry) => ApplyAndPaste(entry, IntPtr.Zero, autoPaste: false);

    private static string CaptureForegroundProcessName()
    {
        try
        {
            IntPtr hwnd = GetForegroundWindow();
            if (hwnd == IntPtr.Zero) return "";
            GetWindowThreadProcessId(hwnd, out uint pid);
            if (pid == 0) return "";
            using var proc = System.Diagnostics.Process.GetProcessById((int)pid);
            return string.IsNullOrWhiteSpace(proc.ProcessName) ? "" : proc.ProcessName + ".exe";
        }
        catch { return ""; }
    }

    internal void ApplyAndPaste(ClipboardEntry entry, IntPtr targetWindow, bool autoPaste)
    {
        suppressNext = true;
        bool ok = false;
        try
        {
            if (entry.Kind == "image" && !string.IsNullOrEmpty(entry.ImagePath) && File.Exists(entry.ImagePath))
            {
                var bmp = LoadImageForDisplay(entry.ImagePath, 0, out bool repaired);
                if (bmp is not null)
                {
                    byte[] pngBytes = EncodePng(bmp);
                    if (repaired && pngBytes.Length > 0)
                    {
                        try { File.WriteAllBytes(entry.ImagePath, pngBytes); } catch { }
                    }
                    var data = new DataObject();
                    data.SetImage(bmp);
                    if (pngBytes.Length > 0) data.SetData("PNG", new MemoryStream(pngBytes), false);
                    ok = TryClipboardAction(() => Clipboard.SetDataObject(data, true));
                }
            }
            else if (entry.Kind == "files" && entry.Files.Count > 0)
            {
                var col = new StringCollection();
                foreach (string f in entry.Files) if (File.Exists(f) || Directory.Exists(f)) col.Add(f);
                if (col.Count > 0) ok = TryClipboardAction(() => Clipboard.SetFileDropList(col));
            }
            else
            {
                ok = TryClipboardAction(() => Clipboard.SetText(entry.Text));
            }

            if (ok)
            {
                lastSequence = GetClipboardSequenceNumber();
                lock (gate)
                {
                    var match = entries.FirstOrDefault(e => e.Id == entry.Id);
                    if (match is not null) match.UseCount++;
                }
                Save();
            }
            else suppressNext = false;
        }
        catch { suppressNext = false; return; }

        if (!ok || !autoPaste || targetWindow == IntPtr.Zero || !IsWindow(targetWindow)) return;
        Task.Run(async () =>
        {
            SetForegroundWindow(targetWindow);
            await Task.Delay(90);
            SendCtrlV();
        });
    }

    private static string HashString(string input) =>
        Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(input)))[..16].ToLowerInvariant();

    public void Dispose()
    {
        if (disposed) return;
        disposed = true;
        Detach();
        if (clearOnExit) ClearUnpinned();
    }

    private static void SendCtrlV()
    {
        int size = Marshal.SizeOf<INPUT>();
        INPUT[] inputs =
        [
            new() { Type = 1, Data = new() { Keyboard = new() { VirtualKey = 0x11 } } },
            new() { Type = 1, Data = new() { Keyboard = new() { VirtualKey = 0x56 } } },
            new() { Type = 1, Data = new() { Keyboard = new() { VirtualKey = 0x56, Flags = 2 } } },
            new() { Type = 1, Data = new() { Keyboard = new() { VirtualKey = 0x11, Flags = 2 } } }
        ];
        SendInput((uint)inputs.Length, inputs, size);
    }

    [StructLayout(LayoutKind.Sequential)] private struct MOUSEINPUT { public int X, Y; public uint MouseData, Flags, Time; public UIntPtr ExtraInfo; }
    [StructLayout(LayoutKind.Sequential)] private struct KEYBDINPUT { public ushort VirtualKey, Scan; public uint Flags, Time; public UIntPtr ExtraInfo; }
    [StructLayout(LayoutKind.Sequential)] private struct HARDWAREINPUT { public uint Message; public ushort ParamLow, ParamHigh; }
    [StructLayout(LayoutKind.Explicit)] private struct INPUTUNION { [FieldOffset(0)] public MOUSEINPUT Mouse; [FieldOffset(0)] public KEYBDINPUT Keyboard; [FieldOffset(0)] public HARDWAREINPUT Hardware; }
    [StructLayout(LayoutKind.Sequential)] private struct INPUT { public uint Type; public INPUTUNION Data; }
    [DllImport("user32.dll")] private static extern uint SendInput(uint count, INPUT[] inputs, int size);
    [DllImport("user32.dll")] private static extern bool AddClipboardFormatListener(IntPtr hwnd);
    [DllImport("user32.dll")] private static extern bool RemoveClipboardFormatListener(IntPtr hwnd);
    [DllImport("user32.dll")] private static extern uint GetClipboardSequenceNumber();
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] private static extern uint RegisterClipboardFormat(string name);
    [DllImport("user32.dll")] private static extern bool IsClipboardFormatAvailable(uint format);
    [DllImport("user32.dll")] private static extern bool SetForegroundWindow(IntPtr hwnd);
    [DllImport("user32.dll")] private static extern bool IsWindow(IntPtr hwnd);
    [DllImport("user32.dll")] private static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(IntPtr hwnd, out uint processId);
}
