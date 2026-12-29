using System.IO;
using System.Text.Json;

namespace MagicCommunity;

public sealed class LayoutState
{
    internal LayoutState MetadataView()
    {
        var view=(LayoutState)MemberwiseClone();
        view.Boards=new(Boards.Count);
        return view;
    }
    public int SchemaVersion { get; set; } = 4;
    public long Revision { get; set; }
    public bool SoftwareRendering { get; set; } = true;
    public List<Board> Boards { get; set; } = [];
    [System.Text.Json.Serialization.JsonIgnore(Condition=System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)]
    public JsonElement? SharedTodos { get; set; }
    [System.Text.Json.Serialization.JsonIgnore(Condition=System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)]
    public List<DesktopDisplayRecord>? Displays { get; set; }
    [System.Text.Json.Serialization.JsonIgnore(Condition=System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)]
    public DesktopMonitorLayoutState? MonitorLayout { get; set; }
}
public sealed class Board
{
    internal Board MetadataView()
    {
        var view=(Board)MemberwiseClone();
        view.RootItems=RootItems is null?null!:[];
        view.Boxes=new(Boxes.Count);
        return view;
    }
    public string Id { get; set; } = "";
    public string Name { get; set; } = "";
    public List<Box> Boxes { get; set; } = [];
    public List<DesktopItem> RootItems { get; set; } = [];
    private DesktopGrid? legacyGrid;
    // Existing callers always operate on the active page. Only legacy layouts
    // serialize Grid; v6 has one authoritative copy of each page's placements.
    [System.Text.Json.Serialization.JsonIgnore]
    public DesktopGrid? Grid
    {
        get=>Pages is {Count:>0}?Pages.FirstOrDefault(page=>page.Id==ActivePageId)?.Grid:legacyGrid;
        set {if(Pages is {Count:>0})Pages.Single(page=>page.Id==ActivePageId).Grid=value??new();else legacyGrid=value;}
    }
    [System.Text.Json.Serialization.JsonPropertyName("Grid")]
    [System.Text.Json.Serialization.JsonIgnore(Condition=System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)]
    public DesktopGrid? LegacyGrid { get=>Pages is null?legacyGrid:null;set=>legacyGrid=value; }
    [System.Text.Json.Serialization.JsonIgnore(Condition=System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)]
    public List<DesktopPage>? Pages { get; set; }
    [System.Text.Json.Serialization.JsonIgnore(Condition=System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)]
    public DesktopIconGridSettings? IconGrid { get; set; }
    [System.Text.Json.Serialization.JsonIgnore(Condition=System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)]
    public DesktopSortSettings? SortSettings { get; set; }
    public bool Paged { get; set; }
    public string? ActivePageId { get; set; }

    // Only for immediate serialization on the UI thread. Never change the live page.
    internal byte[] UndoSnapshot(string? page)
    {
        if (ActivePageId == page) return JsonSerializer.SerializeToUtf8Bytes(this, StateStore.Json);
        var view = (Board)MemberwiseClone();
        view.ActivePageId = page;
        return JsonSerializer.SerializeToUtf8Bytes(view, StateStore.Json);
    }
    public Dictionary<string,GridRect> Unplaced { get; set; } = new(StringComparer.Ordinal);
    [System.Text.Json.Serialization.JsonIgnore(Condition=System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)]
    public List<DesktopCard>? Cards { get; set; }
}
public sealed class Box
{
    internal Box MetadataView()
    {
        var view=(Box)MemberwiseClone();
        view.Items=Items is null?null!:[];
        return view;
    }
    public string Id { get; set; } = Guid.NewGuid().ToString("N");
    public string Name { get; set; } = "新收纳盒";
    public bool Collapsed { get; set; }
    public bool ShowItemCount { get; set; } = true;
    public bool ShowFolderName { get; set; } = true;
    public List<DesktopItem> Items { get; set; } = [];
    public int Columns { get; set; } = 2;
    public int Rows { get; set; } = 2;
    [System.Text.Json.Serialization.JsonIgnore(Condition=System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)]
    public string? CoverLayout { get; set; }
    [System.Text.Json.Serialization.JsonIgnore(Condition=System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)]
    public string? SourceDirectory { get; set; }
    [System.Text.Json.Serialization.JsonIgnore(Condition=System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)]
    public DesktopItem? SourceShortcut { get; set; }
    [System.Text.Json.Serialization.JsonIgnore(Condition=System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)]
    public VirtualFolderDirectoryLink? DirectoryLink { get; set; }
    [System.Text.Json.Serialization.JsonIgnore(Condition=System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)]
    public FolderSortSettings? SortSettings { get; set; }
}
public sealed class DesktopItem
{
    public string Name { get; set; } = "";
    public string Target { get; set; } = "";
    public bool IsFolder { get; set; }
    public bool IsVirtual { get; set; }
    public bool FromDesktop { get; set; }
    [System.Text.Json.Serialization.JsonIgnore(Condition=System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)]
    public string? MonitorLoanToken { get; set; }
}
public sealed class StateStore(string directory)
{
    public const int LatestSchemaVersion=VirtualFolderDirectory.LayoutVersion;
    private static bool NeedsSparseGridSchema(Board? board)=>board is not null&&
        (board.IconGrid is {Columns:>128} or {Rows:>128}||
         (board.Pages is {} pages?pages.Any(page=>page?.Grid is {} grid&&(grid.Columns>128||grid.Rows>128)):
          board.Grid is {} legacy&&(legacy.Columns>128||legacy.Rows>128)));
    public static readonly JsonSerializerOptions Json = new() { WriteIndented = true, PropertyNameCaseInsensitive = true };
    public string DirectoryPath { get; } = Path.GetFullPath(directory);
    public string FilePath => Path.Combine(DirectoryPath, "layout.json");
    public string BackupPath => FilePath + ".bak";
    public string? Problem { get; private set; }
    public bool ReadOnly { get; private set; }
    public bool BackupAvailable { get; private set; }
    public bool NeedsMigration { get; private set; }
    private int loadedSchema=4;
    public LayoutState Load()
    {
        if (!File.Exists(FilePath)) return new();
        try { var state=ReadValidated(FilePath,out int sourceVersion);loadedSchema=state.SchemaVersion;NeedsMigration=sourceVersion<4;return state; }
        catch (FutureSchemaException ex) { Problem = ex.Message; ReadOnly = true; return new(); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException or InvalidDataException)
        {
            ReadOnly = true;
            Problem = "布局文件读取失败，已保护原文件。" + ex.Message;
            try { var backup = ReadValidated(BackupPath); BackupAvailable = true; return backup; }
            catch { return new(); }
        }
    }
    public LayoutState RestoreBackup()
    {
        if (!BackupAvailable) throw new InvalidOperationException("没有可恢复的布局备份。");
        var recovered = ReadValidated(BackupPath);
        var preserved = FilePath + ".corrupt-" + DateTime.UtcNow.ToString("yyyyMMddHHmmssfff");
        File.Copy(FilePath, preserved, false);
        // Keep the known-good backup during explicit recovery; failed writes remain read-only.
        AtomicWrite(FilePath, JsonSerializer.Serialize(recovered, Json), null);
        ReadOnly = false; BackupAvailable = false; Problem = null;
        loadedSchema=recovered.SchemaVersion;
        return recovered;
    }
    public void Save(LayoutState state)
    {
        if (ReadOnly) throw new InvalidOperationException(Problem ?? "布局当前为只读。");
        if(state.Boards?.Any(NeedsSparseGridSchema)==true)
            state.SchemaVersion=Math.Max(state.SchemaVersion,DesktopGrid.LayoutVersion);
        Validate(state);
        Directory.CreateDirectory(DirectoryPath);
        if(NeedsMigration && File.Exists(FilePath))
        {
            // Keep a separate immutable v1 copy; normal .bak rotation must not erase it.
            string copy=FilePath+".before-unified-v4-"+DateTime.UtcNow.ToString("yyyyMMddHHmmssfff")+"-"+Guid.NewGuid().ToString("N")[..8]+".json";
            File.Copy(FilePath,copy,false);
        }
        if(state.SchemaVersion==5&&loadedSchema<5&&File.Exists(FilePath))File.Copy(FilePath,FilePath+".before-cards-v5-"+DateTime.UtcNow.ToString("yyyyMMddHHmmssfff")+"-"+Guid.NewGuid().ToString("N")[..8]+".json",false);
        if(state.SchemaVersion==6&&loadedSchema<6&&File.Exists(FilePath))File.Copy(FilePath,FilePath+".before-pages-v6-"+DateTime.UtcNow.ToString("yyyyMMddHHmmssfff")+"-"+Guid.NewGuid().ToString("N")[..8]+".json",false);
        if(state.SchemaVersion>=7&&loadedSchema<7&&File.Exists(FilePath))File.Copy(FilePath,FilePath+".before-grid-v7-"+DateTime.UtcNow.ToString("yyyyMMddHHmmssfff")+"-"+Guid.NewGuid().ToString("N")[..8]+".json",false);
        if(state.SchemaVersion>=8&&loadedSchema<8&&File.Exists(FilePath))File.Copy(FilePath,FilePath+".before-display-v8-"+DateTime.UtcNow.ToString("yyyyMMddHHmmssfff")+"-"+Guid.NewGuid().ToString("N")[..8]+".json",false);
        if(state.SchemaVersion>=9&&loadedSchema<9&&File.Exists(FilePath))File.Copy(FilePath,FilePath+".before-shared-todo-v9-"+DateTime.UtcNow.ToString("yyyyMMddHHmmssfff")+"-"+Guid.NewGuid().ToString("N")[..8]+".json",false);
        if(state.SchemaVersion>=10&&loadedSchema<10&&File.Exists(FilePath))File.Copy(FilePath,FilePath+".before-windows-folders-v10-"+DateTime.UtcNow.ToString("yyyyMMddHHmmssfff")+"-"+Guid.NewGuid().ToString("N")[..8]+".json",false);
        if (state.SchemaVersion >= WindowsFolderExpansion.ShortcutLayoutVersion &&
            loadedSchema < WindowsFolderExpansion.ShortcutLayoutVersion && File.Exists(FilePath))
            File.Copy(FilePath, FilePath + ".before-shortcut-folders-v11-" + DateTime.UtcNow.ToString("yyyyMMddHHmmssfff") + "-" + Guid.NewGuid().ToString("N")[..8] + ".json", false);
        if(state.SchemaVersion>=FolderSort.LayoutVersion&&loadedSchema<FolderSort.LayoutVersion&&File.Exists(FilePath))File.Copy(FilePath,FilePath+".before-folder-sort-v12-"+DateTime.UtcNow.ToString("yyyyMMddHHmmssfff")+"-"+Guid.NewGuid().ToString("N")[..8]+".json",false);
        if(state.SchemaVersion>=DesktopMonitorLayout.LayoutVersion&&loadedSchema<DesktopMonitorLayout.LayoutVersion&&File.Exists(FilePath))File.Copy(FilePath,FilePath+".before-monitor-v13-"+DateTime.UtcNow.ToString("yyyyMMddHHmmssfff")+"-"+Guid.NewGuid().ToString("N")[..8]+".json",false);
        if(state.SchemaVersion>=DesktopGrid.LayoutVersion&&loadedSchema<DesktopGrid.LayoutVersion&&File.Exists(FilePath))File.Copy(FilePath,FilePath+".before-sparse-grid-v14-"+DateTime.UtcNow.ToString("yyyyMMddHHmmssfff")+"-"+Guid.NewGuid().ToString("N")[..8]+".json",false);
        if(state.SchemaVersion>=DesktopMonitorLayout.ContentLayoutVersion&&loadedSchema<DesktopMonitorLayout.ContentLayoutVersion&&File.Exists(FilePath))File.Copy(FilePath,FilePath+".before-monitor-content-v15-"+DateTime.UtcNow.ToString("yyyyMMddHHmmssfff")+"-"+Guid.NewGuid().ToString("N")[..8]+".json",false);
        if(state.SchemaVersion>=VirtualFolderDirectory.LayoutVersion&&loadedSchema<VirtualFolderDirectory.LayoutVersion&&File.Exists(FilePath))File.Copy(FilePath,FilePath+".before-folder-directory-v16-"+DateTime.UtcNow.ToString("yyyyMMddHHmmssfff")+"-"+Guid.NewGuid().ToString("N")[..8]+".json",false);
        var text = JsonSerializer.Serialize(state, Json);
        if (System.Text.Encoding.UTF8.GetByteCount(text) > 8 * 1024 * 1024) throw new InvalidDataException("布局超过 8 MiB；本次修改未保存。");
        AtomicWrite(FilePath, text, BackupPath);
        NeedsMigration=false;
        loadedSchema=state.SchemaVersion;
    }
    public static LayoutState Copy(LayoutState state)
    {
        using var snapshot=Capture(state,out var next);
        return next;
    }

    // A reconciliation pass owns the snapshot until comparison, never across
    // awaits. No reference to pooled storage escapes into the deserialized model.
    internal static LayoutSnapshot Capture(LayoutState state, out LayoutState copy)
    {
        var snapshot=new LayoutSnapshot();
        try
        {
            copy=snapshot.Initialize(state);
            return snapshot;
        }
        catch { snapshot.Dispose(); throw; }
    }

    internal sealed class LayoutSnapshot : Stream
    {
        // Private transient bytes only. Keep file, undo budget and transport
        // formats unchanged. Avoid six ASCII bytes per CJK character.
        private static readonly JsonSerializerOptions Compact=new(Json)
        {
            WriteIndented=false,
            Encoder=System.Text.Encodings.Web.JavaScriptEncoder.Create(System.Text.Unicode.UnicodeRanges.All)
        };
        // File names, paths and monitor tokens are immutable. Keep a frozen copy of
        // each row's values instead of encoding and re-parsing their strings. Only
        // the snapshot owns these blocks. A changed source cannot alter history.
        private readonly record struct FileValue(string Name,string Target,string? Loan,
            bool Folder,bool Virtual,bool Desktop,bool Missing)
        {
            internal static FileValue From(DesktopItem item) => item is null
                ? new("","",null,false,false,false,true)
                : new(item.Name,item.Target,item.MonitorLoanToken,item.IsFolder,item.IsVirtual,item.FromDesktop,false);
            internal DesktopItem Copy() => Missing ? null! : new DesktopItem
            {
                Name=Name,Target=Target,MonitorLoanToken=Loan,
                IsFolder=Folder,IsVirtual=Virtual,FromDesktop=Desktop
            };
        }

        // At most 32 KiB of values per block, even for a folder of thousands.
        // Null and empty lists are still distinguished by the metadata JSON.
        private const int Rows=1024;
        private List<FileValue[]>? blocks;
        private int cursor;
        private bool Visit(List<DesktopItem> files)
        {
            if(files is null)return true;
            if(!comparing)
            {
                blocks??=[];
                for(int start=0;start<files.Count;start+=Rows)
                {
                    var chunk=new FileValue[Math.Min(Rows,files.Count-start)];
                    for(int j=0;j<chunk.Length;j++)chunk[j]=FileValue.From(files[start+j]);
                    blocks.Add(chunk);
                }
                blocks.Add([]); // list boundary, including exact multiples of Rows
                return true;
            }
            int index=0;
            while(blocks is not null && cursor<blocks.Count)
            {
                var chunk=blocks[cursor++];
                if(chunk.Length==0)return index==files.Count;
                if(chunk.Length>files.Count-index)return false;
                foreach(var row in chunk)if(!row.Equals(FileValue.From(files[index++])))return false;
            }
            return false;
        }
        private void Restore(List<DesktopItem> files)
        {
            if(files is null)return;
            int end=cursor,count=0;
            while(blocks![end].Length!=0)count+=blocks[end++].Length;
            files.EnsureCapacity(count);
            while(cursor<end)foreach(var row in blocks[cursor++])files.Add(row.Copy());
            cursor++;
        }
        // Preserve placement order as well as content. GridRect and the keys
        // are immutable. The transaction always gets independent dictionaries.
        private List<KeyValuePair<string,GridRect>[]>? placements;
        private int placementIndex;
        private bool VisitGrid(DesktopGrid grid,out DesktopGrid view)
        {
            view=grid;
            if(grid?.Placements is null)return true;
            if(!comparing)
            {
                placements??=[];
                placements.Add(grid.Placements.ToArray());
            }
            else
            {
                if(placements is null||placementIndex==placements.Count)return false;
                var saved=placements[placementIndex++];
                if(saved.Length!=grid.Placements.Count)return false;
                int i=0;
                foreach(var p in grid.Placements)
                {
                    var prior=saved[i++];
                    if(prior.Key!=p.Key||prior.Value!=p.Value)return false;
                }
            }
            view=grid.MetadataView();
            return true;
        }
        private void RestoreGrid(DesktopGrid? grid)
        {
            if(grid?.Placements is null)return;
            var saved=placements![placementIndex++];
            grid.Placements.EnsureCapacity(saved.Length);
            foreach(var pair in saved)grid.Placements.Add(pair.Key,pair.Value);
        }
        private LayoutState? Metadata(LayoutState state)
        {
            cursor=placementIndex=0;
            var view=state.MetadataView();
            foreach(var board in state.Boards)
            {
                if(!Visit(board.RootItems))return null;
                var shell=board.MetadataView();
                if(board.Pages is not null)
                {
                    shell.Pages=new(board.Pages.Count);
                    foreach(var page in board.Pages)
                    {
                        if(!VisitGrid(page.Grid,out var grid))return null;
                        shell.Pages.Add(page.WithGrid(grid));
                    }
                }
                else if(board.LegacyGrid is { } legacy)
                {
                    if(!VisitGrid(legacy,out var grid))return null;
                    shell.LegacyGrid=grid;
                }
                view.Boards.Add(shell);
                foreach(var box in board.Boxes)
                {
                    if(!Visit(box.Items))return null;
                    shell.Boxes.Add(box.MetadataView());
                }
            }
            if(comparing && (cursor!=(blocks?.Count??0) || placementIndex!=(placements?.Count??0)))return null;
            return view;
        }
        private byte[] storage=[];
        private JsonSerializerOptions format=Json;
        private int used,offset;
        private bool comparing,equal;
        internal LayoutState Initialize(LayoutState state)
        {
            // Card and shared todo limits are based on GetRawText(). Preserve
            // the existing JSON representation for those opaque settings.
            if(state.SharedTodos is null && !state.Boards.Exists(b=>b.Cards is {Count:>0}))
                format=Compact;
            JsonSerializer.Serialize(this,Metadata(state)!,format);
            comparing=true;
            var copy=JsonSerializer.Deserialize<LayoutState>(storage.AsSpan(0,used),Json)!;
            foreach(var board in copy.Boards)
            {
                Restore(board.RootItems);
                if(board.Pages is not null)
                    foreach(var page in board.Pages)RestoreGrid(page.Grid);
                else RestoreGrid(board.LegacyGrid);
                foreach(var box in board.Boxes)Restore(box.Items);
            }
            return copy;
        }
        internal bool Changed(LayoutState candidate)
        {
            offset=0;
            equal=true;
            var metadata=Metadata(candidate);
            if(metadata is null)return true;
            JsonSerializer.Serialize(this,metadata,format);
            return !equal || offset!=used;
        }
        public override void Write(byte[] buffer,int start,int count) => Write(buffer.AsSpan(start,count));
        public override void Write(ReadOnlySpan<byte> buffer)
        {
            if(comparing)
            {
                if(!equal)return;
                equal=buffer.Length<=used-offset && buffer.SequenceEqual(storage.AsSpan(offset,buffer.Length));
                if(equal)offset+=buffer.Length;
                return;
            }
            int needed=checked(used+buffer.Length);
            if(needed>storage.Length)
            {
                var larger=Rent(needed);
                storage.AsSpan(0,used).CopyTo(larger);
                Release(false);
                storage=larger;
            }
            buffer.CopyTo(storage.AsSpan(used));
            used=needed;
        }
        // Small buffers share the regular pool. A full desktop burst can fill
        // several large buckets per thread. Reuse only the final large buffer
        // while it survives naturally, without pinning any size class in memory.
        private const int Small=64*1024;
        private static WeakReference<byte[]>? lastLarge;
        private static byte[] Rent(int needed)
        {
            if(needed<=Small)return System.Buffers.ArrayPool<byte>.Shared.Rent(needed);
            if(Interlocked.Exchange(ref lastLarge,null) is { } slot && slot.TryGetTarget(out var bytes) && bytes.Length>=needed)
                return bytes;
            return new byte[checked((int)System.Numerics.BitOperations.RoundUpToPowerOf2((uint)needed))];
        }
        private void Release(bool final)
        {
            if(storage.Length==0)return;
            storage.AsSpan(0,used).Clear();
            if(storage.Length<=Small)System.Buffers.ArrayPool<byte>.Shared.Return(storage);
            else if(final)Volatile.Write(ref lastLarge,new(storage));
            storage=[];
        }
        protected override void Dispose(bool disposing)
        {
            if(disposing){blocks=null;placements=null;Release(true);}
            base.Dispose(disposing);
        }
        public override bool CanWrite=>true;
        public override bool CanRead=>false;
        public override bool CanSeek=>false;
        public override void Flush() {}
        public override long Length=>throw new NotSupportedException();
        public override long Position { get=>throw new NotSupportedException(); set=>throw new NotSupportedException(); }
        public override int Read(byte[] buffer,int start,int count)=>throw new NotSupportedException();
        public override long Seek(long offset,SeekOrigin origin)=>throw new NotSupportedException();
        public override void SetLength(long value)=>throw new NotSupportedException();
    }
    private static LayoutState ReadValidated(string path)=>ReadValidated(path,out _);
    private static LayoutState ReadValidated(string path,out int sourceVersion)
    {
        sourceVersion=0;
        var bytes = File.ReadAllBytes(path);
        if (bytes.Length > 8 * 1024 * 1024) throw new InvalidDataException("布局文件超过 8 MiB。");
        using var doc = JsonDocument.Parse(bytes);
        if (!doc.RootElement.TryGetProperty("SchemaVersion", out var schema) || !schema.TryGetInt32(out var version))
            throw new InvalidDataException("布局缺少有效版本。");
        if (version > LatestSchemaVersion) throw new FutureSchemaException("布局来自较新版本，当前预览版以只读模式打开。");
        if (version is not (1 or 2 or 3 or 4 or 5 or 6 or 7 or 8 or 9 or 10 or WindowsFolderExpansion.ShortcutLayoutVersion or FolderSort.LayoutVersion or DesktopMonitorLayout.LayoutVersion or DesktopGrid.LayoutVersion or DesktopMonitorLayout.ContentLayoutVersion or VirtualFolderDirectory.LayoutVersion)) throw new InvalidDataException("不支持的布局版本。");
        sourceVersion=version;
        var state = JsonSerializer.Deserialize<LayoutState>(bytes, Json) ?? throw new InvalidDataException("布局为空。");
        state.SchemaVersion=version<4?4:version;
        if(version<3)foreach(var board in state.Boards)if(board.Grid is { } grid){grid.FoldersOnly=true;grid.NativeInitialized=false;foreach(var key in grid.Placements.Keys.Where(key=>key.StartsWith("item:",StringComparison.Ordinal)).ToArray())grid.Placements.Remove(key);}
        Validate(state); return state;
    }
    public static void Validate(LayoutState state)
    {
        if (state.SchemaVersion is not (4 or 5 or 6 or 7 or 8 or 9 or 10 or WindowsFolderExpansion.ShortcutLayoutVersion or FolderSort.LayoutVersion or DesktopMonitorLayout.LayoutVersion or DesktopGrid.LayoutVersion or DesktopMonitorLayout.ContentLayoutVersion or VirtualFolderDirectory.LayoutVersion) || state.Revision<0 || state.Boards is null || state.Boards.Count > 64) throw new InvalidDataException("布局结构无效。");
        if(state.SharedTodos is {} tasks){if(state.SchemaVersion<9)throw new InvalidDataException("共享待办需要版本9。");DesktopCards.ValidateSettings(tasks);if(System.Text.Encoding.UTF8.GetByteCount(tasks.GetRawText())>15000)throw new InvalidDataException("共享待办超过存储上限。");}
        WindowsFolderExpansion.Validate(state);
        VirtualFolderDirectory.Validate(state);
        DesktopDisplayRecovery.Validate(state);
        var rootTargets=new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var boardIds = new HashSet<string>(StringComparer.Ordinal);
        var boxIds = new HashSet<string>(StringComparer.Ordinal);
        var cardIds = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var board in state.Boards)
        {
            if (board is null || string.IsNullOrWhiteSpace(board.Id) || !boardIds.Add(board.Id) || board.Boxes is null || board.Boxes.Count > 100)
                throw new InvalidDataException("屏幕或收纳盒结构无效。");
            if (board.Name is null || board.Name.Length > 160) throw new InvalidDataException("屏幕名称无效。");
            if(board.RootItems is null || board.RootItems.Count>4096)throw new InvalidDataException("独立图标结构无效。");
            foreach(var item in board.RootItems){ValidateItem(item);if(!rootTargets.Add(item.Target))throw new InvalidDataException("跨屏独立图标重复。");}
            foreach (var box in board.Boxes)
            {
                if (box is null || string.IsNullOrWhiteSpace(box.Id) || !boxIds.Add(box.Id) || string.IsNullOrWhiteSpace(box.Name) || box.Name.Length > 80 || box.Items is null || box.Items.Count > 2000 || !DesktopGridActions.ValidSize(box.Columns,box.Rows) || !DesktopFolderLayouts.Valid(box.Columns,box.Rows,box.CoverLayout))
                    throw new InvalidDataException("收纳盒结构无效。");
                var targets = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                box.SortSettings?.Validate();
                if(box.SortSettings is not null&&state.SchemaVersion<FolderSort.LayoutVersion)throw new InvalidDataException("大文件夹排序需要版本12。");
                foreach (var item in box.Items)
                {
                    ValidateItem(item);
                    if (!targets.Add(item.Target))
                        throw new InvalidDataException("项目引用无效或重复。");
                    if (item.IsVirtual ? !item.Target.StartsWith("::", StringComparison.Ordinal) : !Path.IsPathFullyQualified(item.Target))
                        throw new InvalidDataException("只接受绝对文件路径或 Shell 虚拟项目。");
                }
            }
            board.IconGrid?.Validate();board.SortSettings?.Validate();
            if(state.SchemaVersion<DesktopGrid.LayoutVersion&&NeedsSparseGridSchema(board))throw new InvalidDataException("大网格布局需要版本14。");
            if((board.IconGrid is not null||board.SortSettings is not null)&&state.SchemaVersion<7)throw new InvalidDataException("桌面图标设置需要版本7。");
            DesktopCards.Validate(board,cardIds);
            if(state.SchemaVersion==4&&DesktopCards.Items(board).Any())throw new InvalidDataException("卡片布局需要版本5。");
            if(board.Pages is not null&&state.SchemaVersion<6)throw new InvalidDataException("分页布局需要版本6。");
            DesktopGridActions.Validate(board);
        }
        DesktopMonitorLayout.Validate(state);
    }
    internal static void ValidateItem(DesktopItem item)
    {
        if(item is null || string.IsNullOrWhiteSpace(item.Name)||item.Name.Length>512||string.IsNullOrWhiteSpace(item.Target)||item.Target.Length>32768)throw new InvalidDataException("项目引用无效。");
        if(item.IsVirtual?!item.Target.StartsWith("::",StringComparison.Ordinal):!Path.IsPathFullyQualified(item.Target))throw new InvalidDataException("只接受绝对路径或 Shell 项目。");
    }
    public static void AtomicWrite(string destination, string text, string? backup)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(destination)!);
        var temp = destination + ".tmp-" + Guid.NewGuid().ToString("N");
        try
        {
            using (var fs = new FileStream(temp, FileMode.CreateNew, FileAccess.Write, FileShare.None, 4096, FileOptions.WriteThrough))
            using (var writer = new StreamWriter(fs, new System.Text.UTF8Encoding(false)))
            { writer.Write(text); writer.Flush(); fs.Flush(true); }
            if (File.Exists(destination)) File.Replace(temp, destination, backup, true);
            else File.Move(temp, destination);
        }
        catch(IOException ex){throw new IOException("文件保存未完成："+destination+"。原文件未被本次保存覆盖。",ex);}
        finally { if (File.Exists(temp)) File.Delete(temp); }
    }
    private sealed class FutureSchemaException(string message) : Exception(message);
}
public static class LayoutActions
{
    public static int Add(Box box, IEnumerable<DesktopItem> items)
    {
        var targets = box.Items.Select(x => x.Target).ToHashSet(StringComparer.OrdinalIgnoreCase);
        int count = 0;
        foreach (var item in items)
            if (targets.Add(item.Target)) { box.Items.Add(new() { Name = item.Name, Target = item.Target, IsFolder = item.IsFolder, IsVirtual = item.IsVirtual }); count++; }
        return count;
    }
    public static void Move(LayoutState state, string sourceBoxId, string target, string destinationBoxId)
    {
        var source = state.Boards.SelectMany(b => b.Boxes).Single(b => b.Id == sourceBoxId);
        var destination = state.Boards.SelectMany(b => b.Boxes).Single(b => b.Id == destinationBoxId);
        if (source.Id == destination.Id) return;
        var item = source.Items.Single(x => StringComparer.OrdinalIgnoreCase.Equals(x.Target, target));
        Add(destination, [item]); source.Items.Remove(item);
    }
}
