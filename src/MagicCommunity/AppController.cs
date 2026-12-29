using System.Diagnostics;
using System.IO;
using System.Text.Json;
using System.Windows.Media.Imaging;

namespace MagicCommunity;
// Cumulative monotonic milliseconds from managed entry. Only the first installed
// desktop launch records marks, on the UI dispatcher, through lease admission.
internal sealed class DesktopStartupTiming(long entryTicks,DateTime entryUtc)
{
    internal DateTime EntryUtc { get; }=entryUtc;
    internal long? ProcessCreatedFileTimeUtc { get; set; }
    internal Dictionary<string,double> Elapsed { get; }=new(24);
    internal void Mark(string phase)=>Elapsed[phase]=Stopwatch.GetElapsedTime(entryTicks).TotalMilliseconds;
}

public sealed partial class AppController
{
    public static string Version => CommunityVersion.Current;
    public bool DesktopActive { get; set; }
    public string PowerMode { get; internal set; }="暂不可用";
    public string Root { get; }
    public StateStore Store { get; }
    public LayoutState State { get; private set; }
    public ManagedDesktopFiles Collections{get;}
    internal SecondaryWallpaperGuard? WallpaperGuard {get;set;}
    public List<DesktopItem> Desktop { get; private set; } = [];
    public List<Display> Screens { get; private set; } = [];
    public string Status { get; private set; } = "正在读取桌面…";
    internal NotificationHintSettings NotificationHints { get; }
    internal ShortcutPreferences KeyboardPreferences {get;set;}=new();
    internal Func<ShortcutPreferences,Task>? ApplyKeyboardPreferences {get;set;}
    internal Action? ReloadMemorySchedule {get;set;}
    private Func<Task>? authorizeDesktopWindows;
    internal Func<Task>? AuthorizeDesktopWindows
    {
        get => authorizeDesktopWindows;
        set
        {
            if (authorizeDesktopWindows == value) return;
            authorizeDesktopWindows = value;
            if (value != null) WindowAccessChanged?.Invoke();
        }
    }
    internal WindowAccess WindowAccessStatus {get; private set;}
    internal event Action? WindowAccessChanged;
    internal void SetWindowAccess(WindowAccess value)
    {
        if (WindowAccessStatus == value) return;
        WindowAccessStatus = value;
        WindowAccessChanged?.Invoke();
    }
    internal string EffectiveStartMenuMode {get;set;}=NativeWindowsStart.Community;
    internal Func<string,Task>? ApplyStartMenuMode {get;set;}
    internal Action? ReloadCommandPalette {get;set;}
    internal Func<int>? ClearClipboardHistory {get;set;}
    internal string ActiveLaunchShortcut {get;set;}="Alt+Space";
    internal string ActiveClipboardShortcut {get;set;}="Alt+V";
    internal bool LaunchHotkeyRegistered {get;set;}
    internal bool ClipboardHotkeyRegistered {get;set;}
    internal Action<CommandPaletteMode?>? OpenCommandPalette {get;set;}
    internal Action<string?>? OpenSettingsPage {get;set;}
    internal Action? NotifyPaletteClosed {get;set;}
    internal Action? ShowWhatsNew {get;set;}
    internal Action<string,int>? DynamicPillFocus {get;set;}
    public event Action? Changed;
    internal event Action<string>? MonitorLayoutNotice;
    internal void PublishMonitorLayoutNotice(DesktopMonitorLayout.Result result)
    {
        if(result.Borrowed>0&&result.Overflow>0)MonitorLayoutNotice?.Invoke(result.Status);
    }
    internal BitmapSource? AccountAvatar { get; private set; }
    internal event Action<BitmapSource?>? AccountAvatarChanged;
    internal void SetAccountAvatar(BitmapSource? avatar)
    {
        if (ReferenceEquals(AccountAvatar, avatar)) return;
        AccountAvatar = avatar;
        AccountAvatarChanged?.Invoke(avatar);
    }
    public Action<LayoutState>? PrepareDesktopChange { get; set; }
    private bool desktopLoaded;
    internal DesktopUndoPositions UndoPositions { get; }=new();
    internal Func<DesktopItem,DesktopShortcutInfo?>? ShortcutInfo {get;set;}
    internal DesktopStartupTiming? Boot {get;set;}
    public AppController(string root):this(root,null){}
    internal AppController(string root,DesktopStartupTiming? boot)
    {
        Boot=boot;
        Root = Path.GetFullPath(root);
        Store = new(Path.Combine(Root, "data"));
        NotificationHints = new(Root);
        State = Store.Load();
        boot?.Mark("layoutLoaded");
        if(!Store.ReadOnly)DesktopFileChanges.Recover(Root,Store,State);
        Collections=new(Store.DirectoryPath,ManagedDesktopFiles.DesktopRoots());Collections.Recover(State,Store.ReadOnly);
        boot?.Mark("fileRecovery");
        if(!Store.ReadOnly)RecoverWindowsFolderChanges();
        boot?.Mark("folderRecovery");
        RefreshDisplays();
        boot?.Mark("displays");
        Log("startup", new { version = Version, pid=Environment.ProcessId, entryUtc=boot?.EntryUtc, startupMs=boot?.Elapsed, runtime = Environment.Version.ToString(), render = State.SoftwareRendering ? "SoftwareOnly" : "Default", readOnly = Store.ReadOnly });
    }
    public void RefreshDisplays()
    {
        if(FilesBusy||!DesktopSessionState.CanRefresh())return;
        ApplyDisplaySnapshot(Displays.Read());
    }
    // Only the native registration handshake may reuse a completed reconciliation.
    // Still read the physical displays on every leg. Normal workspace signals always
    // reconcile and invalidate the proof, including identical-geometry recovery.
    private WeakReference<LayoutState>? registeredLayout;
    private long registeredRevision;
    internal bool RefreshRegistrationDisplays()
    {
        if(FilesBusy||!DesktopSessionState.CanRefresh()){registeredLayout=null;return false;}
        try{return ApplyRegistrationDisplays(Displays.Read());}
        catch{registeredLayout=null;throw;}
    }
    internal bool ApplyRegistrationDisplays(IReadOnlyList<Display> screens)
    {
        if(!Displays.CanReconcile(screens)){registeredLayout=null;return false;}
        if(!Store.ReadOnly&&registeredLayout is {} proof&&proof.TryGetTarget(out var previous)&&
            ReferenceEquals(previous,State)&&registeredRevision==State.Revision&&Screens.SequenceEqual(screens))return true;
        var before=State;
        if(ApplyDisplaySnapshotCore(screens)&&!Store.ReadOnly&&ReferenceEquals(before,State)&&Screens.SequenceEqual(screens))
        {
            registeredLayout=new(State);
            registeredRevision=State.Revision;
        }
        return false;
    }
    internal void ApplyDisplaySnapshot(IReadOnlyList<Display> screens)=>ApplyDisplaySnapshotCore(screens);
    private bool ApplyDisplaySnapshotCore(IReadOnlyList<Display> screens)
    {
        registeredLayout=null;
        if (!Displays.CanReconcile(screens)) return false;
        using var originalLayout = StateStore.Capture(State, out var next);
        var notices = Store.ReadOnly ? new List<string>() : DesktopDisplayRecovery.Reconcile(next, screens);
        foreach (var display in screens)
            if (!next.Boards.Any(x => x.Id == display.Id)) next.Boards.Add(new() { Id = display.Id, Name = display.Label });
        DesktopMonitorLayout.Result? monitorResult = null;
        if (!Store.ReadOnly)
        {
            try
            {
                if (DesktopDisplayRecovery.RecoverRemoteShortcuts(next, screens, ClonedDisplayIdentity.IsRemoteOutput,
                    ClonedDisplayIdentity.UniqueInternalPanel, () =>
                    {
                        if (System.IO.File.Exists(Store.FilePath))
                            System.IO.File.Copy(Store.FilePath, Store.FilePath + ".before-remote-primary-" + Guid.NewGuid().ToString("N") + ".json");
                    }))
                    notices.Add("远程桌面上的快捷方式已放回本机主屏空位。");
            }
            catch (Exception e) when (e is System.IO.IOException or UnauthorizedAccessException)
            {
                notices.Add("未能备份布局，远程桌面快捷方式暂留原处。");
            }
            var monitor = monitorResult = DesktopMonitorLayout.Reconcile(next, screens);
            if ((monitor.Changed || monitor.Pending > 0 || monitor.Deferred) && monitor.Status.Length > 0)
                notices.Add(monitor.Status);
        }
        if (originalLayout.Changed(next))
        {
            if (!Store.ReadOnly){next.Revision=State.Revision+1;Store.Save(next);}
            State = next;
        }
        // Publish the topology only after its layout transaction succeeded.
        Screens = screens.ToList();
        if(notices.Count>0){Status=string.Join(" ",notices);Log("desktop_display_recovery",new{revision=State.Revision,notices,boards=State.Boards.Select(b=>new{b.Id,pages=b.Pages?.Count??1,active=b.ActivePageId,placements=DesktopPages.Grids(b).Sum(g=>g.Placements.Count),cards=DesktopCards.Items(b).Count(),customGrid=b.IconGrid is not null})});}
        Changed?.Invoke();
        if(monitorResult is not null)PublishMonitorLayoutNotice(monitorResult);
        return monitorResult is { Pending:0, Deferred:false, Changed:false }&&notices.Count==0;
    }
    public void Change(Action<LayoutState> action, string status)
    {
        try
        {
            Commit(action,status);
        }
        catch (Exception ex) { Error("修改未保存", ex); }
    }
    public void Commit(Action<LayoutState> action,string status)
    {
        if(FilesBusy)throw new LayoutEditException("文件移动或系统权限确认尚未完成，请稍候再修改布局。");
        CommitCollection(action,status);
    }
    private void CommitCollection(Action<LayoutState> action,string status,string? restoredWindowsFolderId=null,string? directoryBindingFolderId=null)
    {
        UndoPositions.Capture(State);
        var next=StateStore.Copy(State);
        action(next);
        VirtualFolderDirectory.Protect(State,next,directoryBindingFolderId);
        WindowsFolderExpansion.ProtectMembershipChange(State,next,restoredWindowsFolderId,directoryBindingFolderId);
        DesktopMonitorLayout.ReconcileMembership(State,next);
        if(desktopLoaded)DesktopGridActions.Reconcile(next,Desktop,Screens,desktopDirectories);
        PrepareDesktopChange?.Invoke(next);
        // Registration prepares the real grid before an offline screen lends icons.
        var monitor=DesktopMonitorLayout.Reconcile(next,Screens);
        Collections.ProtectReferences(State,next);
        next.Revision=State.Revision+1;
        Store.Save(next);
        State=next;
        SetStatus((monitor.Borrowed>0||monitor.Returned>0||monitor.Pending>0||monitor.Deferred)&&monitor.Status.Length>0?status+" "+monitor.Status:status);
        PublishMonitorLayoutNotice(monitor);
    }
    private static void RemoveTargets(LayoutState state,IEnumerable<string> targets)
    {
        var removed=targets.ToHashSet(StringComparer.OrdinalIgnoreCase);
        foreach(var board in state.Boards){board.RootItems.RemoveAll(item=>removed.Contains(item.Target));foreach(var box in board.Boxes)box.Items.RemoveAll(item=>removed.Contains(item.Target));DesktopGridActions.ReconcileBoard(board);}
    }
    public void CollectDesktop(string folderId,IReadOnlyList<DesktopItem> items)
    {
        if(Store.ReadOnly)throw new LayoutEditException("布局只读，未移动文件。");
        _=State.Boards.SelectMany(board=>board.Boxes).Single(box=>box.Id==folderId);
        Collections.Collect(items,files=>CommitCollection(state=>{RemoveTargets(state,files.Select(file=>file.Original));LayoutActions.Add(state.Boards.SelectMany(board=>board.Boxes).Single(box=>box.Id==folderId),files.Select(file=>file.Item()));},"已移动收纳；可在文件夹内移出并恢复原位置。"),()=>State);
        RefreshDesktop();
    }
    public void RestoreCollected(IReadOnlyList<DesktopItem> items,Action<LayoutState> finish)
    {
        if(Store.ReadOnly)throw new LayoutEditException("布局只读，未移动文件。");
        Collections.Restore(items,files=>CommitCollection(state=>{RemoveTargets(state,files.Select(file=>file.Stored));finish(state);},"已移出，原桌面位置已恢复。"),()=>State);RefreshDesktop();
    }
    public void RestoreBackup()
    {
        try { if(FilesBusy)throw new LayoutEditException("文件操作尚未完成，请稍候再恢复布局。");if(WindowsFolderDissolve.HasLayoutSensitiveChanges(Root))throw new LayoutEditException("存在 Windows 文件夹解散记录，文件实际地址可能已改变；请先核对文件位置与操作记录，不能直接覆盖为旧布局。");if(Collections.HasStoredFiles||Collections.Problem is not null)throw new LayoutEditException("存在已移动收纳的项目或未完成记录，恢复旧布局前需先核对操作记录，避免路径错配。");State = Store.RestoreBackup(); SetStatus("已恢复备份，原损坏文件保留在数据目录。"); }
        catch (Exception ex) { Error("恢复失败", ex); }
    }
    public void SetStatus(string text) { Status = text; Changed?.Invoke(); }
    public void RecoverShellChanges()
    {
        UndoPositions.Capture(State);var next=StateStore.Copy(State);DesktopFileChanges.Recover(Root,Store,next,includeExternal:false);State=next;RefreshDesktop();
    }
    public void FinishNativeDrag(string id)
        =>FinishNativeDrags([id]);
    public void FinishNativeDrags(IEnumerable<string> ids)
    {
        var next=StateStore.Copy(State);int deferred=DesktopFileChanges.FinishMany(Root,Store,next,ids);State=next;if(deferred>0)Log("desktop_drag_cleanup_deferred",new{count=deferred});RefreshDesktop();
    }
    public void Error(string operation, Exception ex)
    {
        Log("error", new { operation, type = ex.GetType().Name, detail = ex.ToString() });
        SetStatus(operation + "：" + ex.Message);
        System.Windows.MessageBox.Show(operation + "：" + ex.Message, "Magic 视界社区版", System.Windows.MessageBoxButton.OK, System.Windows.MessageBoxImage.Warning);
    }
    public void Open(string target)
    {
        try { LaunchTarget(target); }
        catch (Exception ex) { Error("无法打开", ex); }
    }
    internal static void LaunchTarget(string target)
    {
        if (target.StartsWith("::", StringComparison.Ordinal))
        {
            var start = new ProcessStartInfo("explorer.exe") { UseShellExecute = true };
            start.ArgumentList.Add("shell:" + target);
            Process.Start(start)?.Dispose();
            return;
        }
        if (!File.Exists(target) && !Directory.Exists(target))
            throw new FileNotFoundException("无法访问该项目。若已移动或删除，可右键移除失效引用。", target);
        Process.Start(new ProcessStartInfo(target) { UseShellExecute = true })?.Dispose();
    }
    public void Reveal(DesktopItem item)
    {
        if (item.IsVirtual) { Open(item.Target); return; }
        var directory = item.IsFolder ? item.Target : Path.GetDirectoryName(item.Target);
        if (directory is not null) Open(directory);
    }
    public void OpenFolder(string relative)
    {
        var path = Path.GetFullPath(Path.Combine(Root, relative));
        if (!path.StartsWith(Root + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase) && path != Root) throw new InvalidOperationException("目录超出项目。");
        Directory.CreateDirectory(path); Open(path);
    }
    public string Feedback(string description, IReadOnlyList<FeedbackImage>? images=null)
    {
        if (string.IsNullOrWhiteSpace(description)) throw new ArgumentException("请填写问题或建议。");
        if(description.Length>20000)throw new ArgumentException("反馈描述最多 20000 字。");
        var path = FeedbackStore.Save(Path.Combine(Root,"feedback"),new
        {
            createdAt = DateTimeOffset.Now, version = Version, status = "待评估", schedule = "待主审排期",
            description, runtime = Environment.Version.ToString(), os = Environment.OSVersion.ToString(),
            configuredRender = State.SoftwareRendering ? "SoftwareOnly" : "Default", actualRender = System.Windows.Media.RenderOptions.ProcessRenderMode.ToString(), screens = Screens,
            scope = "本地反馈，不会联网上传；只附带用户主动选择或粘贴的图片副本，不附带图片来源的绝对路径。"
        },images??[]);
        Log("feedback_saved", new { file = Path.GetFileName(Path.GetDirectoryName(path)), images=images?.Count??0 });
        return path;
    }
    public void Log(string name, object value)
    {
        try
        {
            var directory = Path.Combine(Root, "logs"); Directory.CreateDirectory(directory);
            File.AppendAllText(Path.Combine(directory, DateTime.Now.ToString("yyyy-MM-dd") + ".jsonl"),
                JsonSerializer.Serialize(new { at = DateTimeOffset.Now, name, value }) + Environment.NewLine);
        }
        catch { /* Diagnostic write failure must not block recovery or opening files. */ }
    }
}
