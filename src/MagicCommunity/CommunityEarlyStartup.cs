using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Security.Principal;
using System.Text.Json;
using System.Text.Json.Nodes;
using MagicCommunity.EarlyStartup;

namespace MagicCommunity;

internal static class CommunityEarlyStartup
{
    internal sealed record Status(bool Registered,bool Ready,bool CanChange,string Detail);
    internal const string Repair = "高优先级启动组件缺失或不可用，请使用社区版安装包覆盖安装后重试。普通启动和开机自启可独立使用。";
    internal static bool ComponentsAvailable(string codeRoot)
    {
        using var verified=OpenVerifiedComponents(codeRoot);
        return verified is not null;
    }

    // A missing optional service can reappear after startup. Recheck just this
    // manifest leaf on demand, keeping the verified bytes pinned during consent.
    private static FileStream? OpenVerifiedComponents(string codeRoot)
    {
        static bool Present(string path)
        {
            var file=new FileInfo(path);
            return file.Exists && (file.Attributes & FileAttributes.ReparsePoint)==0 && file.Length>0;
        }
        try
        {
            string setup=Path.Combine(codeRoot,"Setup");
            if((File.GetAttributes(codeRoot)&FileAttributes.ReparsePoint)!=0 ||
                !Present(Path.Combine(codeRoot,Contract.ServiceFile)) ||
                (File.GetAttributes(setup)&FileAttributes.ReparsePoint)!=0 ||
                !Present(Path.Combine(setup,"EarlyStartup.ps1")) ||
                !Present(Path.Combine(setup,"EarlyStartup.Policy.cs")) ||
                !Present(Path.Combine(setup,"EarlyStartup.Windows.cs")))return null;
            var manifest=InstalledDesktop.Read(Path.Combine(codeRoot,"installed-desktop.json"),65536);
            if(manifest.GetProperty("protocol").GetString()!=InstalledDesktop.Protocol)return null;
            var entries=manifest.GetProperty("files").EnumerateObject()
                .Where(e=>string.Equals(e.Name,Contract.ServiceFile,StringComparison.OrdinalIgnoreCase)).Take(2).ToArray();
            if(entries.Length!=1||entries[0].Name!=Contract.ServiceFile||
                entries[0].Value.GetString() is not {Length:64} expected)return null;
            var stream=File.OpenRead(Path.Combine(codeRoot,Contract.ServiceFile));
            try
            {
                var actual=Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(stream));
                if(string.Equals(actual,expected,StringComparison.OrdinalIgnoreCase))return stream;
            }
            catch { stream.Dispose(); throw; }
            stream.Dispose();
            return null;
        }
        catch(Exception e)when(e is IOException or InvalidDataException or UnauthorizedAccessException or
            System.Security.SecurityException or ArgumentException or NotSupportedException or JsonException or
            KeyNotFoundException or InvalidOperationException)
        { return null; }
    }

    internal static bool CurrentComponentsAvailable()
    {
        try { return ComponentsAvailable(Win32Installation.CodeRoot); }
        catch(Exception error)when(error is not OutOfMemoryException){return false;}
    }

    internal static Status Unavailable(Func<bool> registered)
    {
        try
        {
            bool retained=registered();
            return new(retained,false,false,Repair+(retained?" 已有登记未撤销，修复后可安全关闭。":""));
        }
        catch(Exception error)when(error is not OutOfMemoryException)
        { return new(false,false,false,Repair+" 当前无法核验已有登记，未做更改。"); }
    }

    // A missing optional manager must not rewrite the selected launcher, enable
    // a disabled task, or treat an unrelated task as a usable login route.
    internal static void RequireRetainedTrigger(string trigger,Func<bool> hasRun,Func<TaskRecord> readTask,string codeRoot,string sid)
    {
        if(trigger==CommunityStartupSettings.RunTrigger && hasRun())return;
        if(trigger==CommunityStartupSettings.TaskTrigger)
        {
            var task=readTask();
            if(task.Exists&&task.Enabled&&Contract.OwnedTask(task,codeRoot,sid,false))return;
        }
        throw new IOException("原登录入口不可用，请检查 Windows 启动设置或使用社区版安装包覆盖安装。");
    }

    internal static void RequireComponents(string codeRoot)
    {
        if(!ComponentsAvailable(codeRoot))throw new IOException(Repair);
    }

    internal static bool Requested(JsonElement record) =>
        record.TryGetProperty("earlyStartupRequested",out var value) && value.ValueKind==JsonValueKind.True;

    internal static Status ReadCurrent(string root)
    {
        try
        {
            if(!InstalledDesktop.IsCurrent(root)||!Win32Installation.IsUnpackaged)
                return new(false,false,false,"请在 Windows 安装版中设置早启动。");
            if(!ComponentsAvailable(Win32Installation.CodeRoot))
                return Unavailable(RegisteredForCurrentUser);
            using var account=WindowsIdentity.GetCurrent();
            string sid=account.User!.Value;
            var record=InstalledDesktop.Read(InstalledDesktop.RegistrationPath);
            bool startup=CommunityStartupSettings.Preference(record,root,sid);
            var store=new WindowsStore(Win32Installation.CodeRoot);
            var machine=store.ReadService();
            bool registered=machine.Exists&&machine.Owners.Contains(sid,StringComparer.Ordinal);
            bool incomplete=machine.Exists&&machine.Owners.Length==0;
            bool ready=registered&&startup&&Requested(record)&&CommunityStartupSettings.Trigger(record)==CommunityStartupSettings.TaskTrigger&&
                Contract.EarlyTask(store.ReadTask(sid),Win32Installation.CodeRoot,sid);
            string detail=registered
                ? ready ? "已登记。下次开机限时预读程序文件，登录后以普通权限进入桌面。"
                        : "Windows 早启动登记仍在；本账户入口已停用或未完成。可关闭后重试，普通启动入口保留。"
                : "一次管理员授权登记开机准备服务；桌面保持普通权限，不保证每台电脑都有相同提速。";
            if(incomplete)detail="发现尚未完成的早启动服务登记，当前没有账户使用。可关闭清理，或重新启用。";
            if(!registered&&!CommunityStartupSettings.HasLogonEntry())
            {
                var task=store.ReadTask(sid);
                if(!task.Exists||!task.Enabled||!Contract.OwnedTask(task,Win32Installation.CodeRoot,sid,false))
                    detail+=" 常规自启入口当前不可用，关闭早启动仍然可行；请修复安装后再开启普通自启。";
            }
            return new(registered||incomplete,ready,true,detail);
        }
        catch(Exception error)when(error is not OutOfMemoryException)
        { return new(false,false,false,"无法核验早启动实际状态："+error.Message); }
    }
    internal static bool RegisteredForCurrentUser()
    {
        using var account=WindowsIdentity.GetCurrent();
        var state=new WindowsStore(Win32Installation.CodeRoot).ReadService();
        return state.Exists&&(state.Owners.Length==0||state.Owners.Contains(account.User!.Value,StringComparer.Ordinal));
    }
    internal static bool KnownRegistrationForCurrentUser()
    {
        // An unrelated/forged service must not prevent the user from opting out
        // of normal profile startup. The early-start UI reports the real error.
        try { return RegisteredForCurrentUser(); }
        catch(Exception error)when(error is not OutOfMemoryException){return false;}
    }
    internal static void SetCurrent(string root,bool enabled)
    {
        if(!InstalledDesktop.IsCurrent(root)||!Win32Installation.IsUnpackaged)
            throw new InvalidOperationException("请在当前 Windows 安装版中设置早启动。");
        RequireComponents(Win32Installation.CodeRoot);
        Win32Installation.ValidateCode();
        using var account=WindowsIdentity.GetCurrent();
        string sid=account.User!.Value,path=InstalledDesktop.RegistrationPath;
        var before=InstalledDesktop.Read(path);
        bool startup=CommunityStartupSettings.Preference(before,root,sid);
        RunManager(enabled);
        var store=new WindowsStore(Win32Installation.CodeRoot);
        var state=store.ReadService();
        bool registered=state.Exists&&state.Owners.Contains(sid,StringComparer.Ordinal);
        if(registered!=enabled||enabled&&!Contract.EarlyTask(store.ReadTask(sid),Win32Installation.CodeRoot,sid))
            throw new IOException("Windows 返回的服务或登录入口状态与本次操作不符，未伪报保存成功。");
        var task=store.ReadTask(sid);
        var selection=SelectProfile(before,enabled,startup,task,CommunityStartupSettings.HasLogonEntry(),Win32Installation.CodeRoot,sid);
        try { SavePreference(path,root,sid,enabled,selection.Startup,selection.Trigger); }
        catch(Exception error)when(error is not OutOfMemoryException)
        {
            // Never reverse an already completed machine transaction under a new,
            // implicit UAC request. Surface actual Windows state for repair.
            throw new IOException("Windows 登记已"+(enabled?"启用":"关闭")+"，但账户启动设置未保存。请重新打开设置核对并重试。",error);
        }
    }
    internal static (string Trigger,bool Startup) SelectProfile(JsonElement before,bool early,bool startup,TaskRecord task,bool runAvailable,string codeRoot,string sid)
    {
        bool ordinaryTask=task.Exists&&Contract.OwnedTask(task,codeRoot,sid,false);
        bool taskSelected=early||ordinaryTask&&(CommunityStartupSettings.Trigger(before)==CommunityStartupSettings.TaskTrigger||!runAvailable);
        string trigger=taskSelected?CommunityStartupSettings.TaskTrigger:CommunityStartupSettings.RunTrigger;
        // Retain the ordinary task, including an explicit Windows disable.
        // An externally deleted/foreign task must not cause a Task->Run switch
        // that silently bypasses that opt-out. A pre-existing Run selection is
        // retained when its actual entry is still present.
        bool requested=early||startup&&(taskSelected?ordinaryTask:CommunityStartupSettings.Trigger(before)==CommunityStartupSettings.RunTrigger&&runAvailable);
        return (trigger,requested);
    }
    internal static ProcessStartInfo ManagerStart(string codeRoot,int callerPid,long callerCreated,bool enabled)
    {
        codeRoot=Contract.Root(codeRoot);
        if(callerPid<=0||callerCreated<=0)throw new InvalidDataException("设置窗口身份无效。");
        string script=Path.Combine(codeRoot,"Setup","EarlyStartup.ps1");
        string host=Path.Combine(Environment.SystemDirectory,"WindowsPowerShell","v1.0","powershell.exe");
        return new ProcessStartInfo(host)
        {
            UseShellExecute=true,Verb="runas",WindowStyle=ProcessWindowStyle.Hidden,WorkingDirectory=codeRoot,
            Arguments="-NoProfile -NonInteractive -ExecutionPolicy Bypass -WindowStyle Hidden -File \""+script+
                "\" -Mode "+(enabled?"Enable":"Disable")+" -CallerPid "+callerPid+
                " -CallerCreated "+callerCreated
        };
    }
    internal static void RunManager(bool enabled,Func<ProcessStartInfo,int>? execute=null)
    {
        // Recheck after the prompt and profile read, before any elevation.
        var codeRoot=Win32Installation.CodeRoot;
        using var verified=OpenVerifiedComponents(codeRoot) ?? throw new IOException(Repair);
        if(execute is null)WindowsStore.ValidateInstall(codeRoot,true);
        using var caller=Process.GetCurrentProcess();
        var start=ManagerStart(codeRoot,caller.Id,caller.StartTime.ToUniversalTime().ToFileTimeUtc(),enabled);
        try
        {
            if(execute is not null)
            {
                int result=execute(start);
                if(result!=0)throw new IOException(ManagerFailure(result));
                return;
            }
            using var process=Process.Start(start)??throw new IOException("Windows 未返回授权管理进程。");
            // This runs off the UI thread. Do not kill a manager mid-transaction,
            // or interpret a timeout/cancel as a successful service change.
            process.WaitForExit();
            if(process.ExitCode!=0)throw new IOException(ManagerFailure(process.ExitCode));
        }
        catch(Win32Exception error)when(error.NativeErrorCode==1223)
        { throw new OperationCanceledException("已取消管理员授权，早启动设置未更改。",error); }
    }
    internal static string ManagerFailure(int code)=>code switch
    {
        33=>"路径、账户或同名服务/任务归属未通过核验；未覆盖不明资源。请重新打开设置核对实际登记。",
        34=>"Windows 任务计划程序未完成登录入口操作；本次早启动未保存，请重新打开设置核对。",
        35=>"早启动登记或停止未完成；请保留安装文件并重试，普通启动入口仍可核对。",
        36=>"早启动操作失败，自动恢复也未完成。请保留安装文件并重新打开设置核对实际状态，不能按已恢复处理。",
        41=>"早启动管理程序没有获得管理员权限（41）。请从普通权限设置窗口重新申请授权。",
        42=>"安装位置、文件或目录保护未通过核验（42）。请检查安装位置或使用同版本安装包修复。",
        43=>"设置进程、账户或登录会话未通过核验（43）。请用普通权限重新打开社区版设置。",
        44=>"早启动登记锁或其所在目录未通过权限核验（44）。请检查安装目录保护。",
        45=>"已有早启动服务或其账户记录无法核验（45）。未覆盖同名服务。",
        46=>"现有登录任务无法读取或归属不符（46）。未覆盖同名任务。",
        47=>"早启动账户列表无效或已达上限（47）。未写入新登记。",
        48=>"创建早启动服务时权限或配置核验失败（48）。请重新打开设置核对登记。",
        49=>"写入登录任务时权限或归属核验失败（49）。请重新打开设置核对登记。",
        50=>"服务账户记录写入或权限核验失败（50）。请重新打开设置核对登记。",
        51=>"停止或移除早启动服务时核验失败（51）。请重新打开设置核对登记。",
        52=>"登记后的服务或登录任务未通过复核（52）。请重新打开设置核对登记。",
        _=>"Windows 未完成早启动登记（代码 "+code+"）。请重新打开设置核对实际状态后重试。"
    };
    internal static JsonObject WithPreference(JsonElement record,string root,string sid,bool early,bool startup,string trigger)
    {
        var result=CommunityStartupSettings.WithPreference(record,root,sid,startup);
        result["earlyStartupRequested"]=early;
        if(trigger is not (CommunityStartupSettings.TaskTrigger or CommunityStartupSettings.RunTrigger))
            throw new InvalidDataException("启动入口无效。");
        result["startupTrigger"]=trigger;
        return result;
    }
    internal static void SavePreference(string path,string root,string sid,bool early,bool startup,string trigger)
    {
        var after=WithPreference(InstalledDesktop.Read(path),root,sid,early,startup,trigger);
        StateStore.AtomicWrite(path,after.ToJsonString(),path+".early-startup.bak");
        var saved=InstalledDesktop.Read(path);
        if(Requested(saved)!=early||CommunityStartupSettings.Preference(saved,root,sid)!=startup||
            CommunityStartupSettings.Trigger(saved)!=trigger)
            throw new IOException("账户早启动设置回读失败。");
    }
}
