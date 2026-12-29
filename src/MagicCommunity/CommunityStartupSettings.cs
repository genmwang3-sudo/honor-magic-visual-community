using System.IO;
using System.Security.Principal;
using System.Text.Json;
using System.Text.Json.Nodes;
using Microsoft.Win32;

namespace MagicCommunity;

// Select one trigger per profile. The native entry checks this selection
// before either the task or the machine-wide compatibility Run can start it.
internal static class CommunityStartupSettings
{
    internal const string RunTrigger = "run";
    internal const string TaskTrigger = "task";
    internal sealed record Status(bool Enabled,bool CanChange,string Detail,bool Scheduled=false);
    internal static Status ReadCurrent(string root)
    {
        if(!InstalledDesktop.IsCurrent(root))return new(false,false,"请在安装版中设置开机自启。");
        if(!Win32Installation.IsUnpackaged)return new(false,false,"此旧包版的启动项由 Windows 管理，请使用下方入口。");
        try {
            using var account = WindowsIdentity.GetCurrent();
            var record = InstalledDesktop.Read(InstalledDesktop.RegistrationPath);
            bool enabled = Preference(record, root, account.User!.Value);
            bool scheduled = Trigger(record) == TaskTrigger;
            string detail = scheduled
                ? "使用当前账户的 Windows 登录任务自动进入社区版。"
                : "目前使用 Windows 启动应用入口。启用时优先配置登录任务。";
            if(enabled){try{string path=Path.Combine(Path.GetDirectoryName(InstalledDesktop.RegistrationPath)!,"startup-last.json");if(File.Exists(path)&&new FileInfo(path).Length<=4096)detail+=StartupResultDetail(InstalledDesktop.Read(path));}catch(Exception e)when(e is IOException or JsonException or UnauthorizedAccessException){}}
            return new(enabled,true,detail,scheduled);
        }
        catch(Exception e)when(e is not OutOfMemoryException){return new(false,false,"暂时无法读取启动设置："+e.Message);}
    }
    internal static void SetCurrent(string root,bool enabled)
    {
        if(!InstalledDesktop.IsCurrent(root)||!Win32Installation.IsUnpackaged)throw new InvalidOperationException("请在当前安装版中更改开机自启。");
        using var account = WindowsIdentity.GetCurrent();
        string sid = account.User!.Value, path = InstalledDesktop.RegistrationPath;
        var before = InstalledDesktop.Read(path);
        _ = Preference(before, root, sid);
        string trigger = Trigger(before);
        bool early=CommunityEarlyStartup.KnownRegistrationForCurrentUser();
        if(!enabled&&early)
        {
            DisableWhileRegistered(path,root,sid,trigger);
            return;
        }
        if(enabled)
        {
            if(early&&!CommunityEarlyStartup.CurrentComponentsAvailable())
                CommunityEarlyStartup.RequireRetainedTrigger(trigger,HasLogonEntry,
                    ()=>new EarlyStartup.WindowsStore(Win32Installation.CodeRoot).ReadTask(sid),Win32Installation.CodeRoot,sid);
            else trigger=early?TaskTrigger:SelectTrigger(sid,trigger==TaskTrigger);
        }
        SavePreference(path, root, sid, enabled, trigger);
        if (!enabled && trigger == TaskTrigger)
        {
            // The profile blocks both launchers even if Windows refuses to
            // disable the task while its current instance is running.
            DisableTask(sid);
        }
    }
    internal static void DisableWhileRegistered(string path,string root,string sid,string trigger)
    {
        if(CommunityEarlyStartup.CurrentComponentsAvailable())
            throw new InvalidOperationException("请先关闭当前账户的早启动服务登记，再关闭开机自启。");
        // The native Run and scheduled entry both gate on startupRequested.
        // Leave the machine registration and its protected task intact for repair.
        SavePreference(path,root,sid,false,trigger);
    }

    internal static int MigrateInstalled()
    {
        try
        {
            if (!Win32Installation.IsUnpackaged) return 0;
            string path = InstalledDesktop.RegistrationPath;
            if (!File.Exists(path)) return 0;
            Win32Installation.ValidateCode();
            using var account = WindowsIdentity.GetCurrent();
            string sid = account.User!.Value;
            var before = InstalledDesktop.Read(path);
            if (!before.TryGetProperty("packageFamily", out var family) ||
                family.ValueKind != JsonValueKind.String || family.GetString() != Win32Installation.Family) return 0;
            string root = before.GetProperty("dataRoot").GetString()!;
            if (!Preference(before, root, sid) || Trigger(before) == TaskTrigger || !LegacyApprovalAllowsMigration()) return 0;
            if (SelectTrigger(sid, false) != TaskTrigger) return 1;
            if (InstalledDesktop.Read(path).GetRawText() == before.GetRawText())
                SavePreference(path, root, sid, true, TaskTrigger);
            return 0;
        }
        catch (Exception error) when (error is not OutOfMemoryException) { return 1; }
    }

    internal static string Trigger(JsonElement record) =>
        record.TryGetProperty("startupTrigger", out var value) && value.ValueKind == JsonValueKind.String &&
        value.GetString() == TaskTrigger ? TaskTrigger : RunTrigger;

    internal static string SelectTrigger(string sid, bool alreadyScheduled)
    {
        string codeRoot = Win32Installation.CodeRoot;
        if ((alreadyScheduled || LegacyApprovalAllowsMigration()) &&
            TryTaskChange(() => Win32LogonTask.Enable(codeRoot, sid))) return TaskTrigger;
        if (HasLogonEntry()) return RunTrigger;
        throw new IOException("无法配置登录任务，安装版启动应用入口也不可用。");
    }

    internal static void DisableTask(string sid) =>
        _ = TryTaskChange(() => Win32LogonTask.Disable(Win32Installation.CodeRoot, sid));

    private static bool TryTaskChange(Action operation)
    {
        try { Task.Run(operation).WaitAsync(TimeSpan.FromSeconds(3)).GetAwaiter().GetResult(); return true; }
        catch (Exception error) when (error is not OutOfMemoryException) { return false; }
    }

    private static bool LegacyApprovalAllowsMigration()
    {
        // Preserve an OS-level opt-out. The approval data is read-only and
        // unknown formats keep the legacy launcher under Windows' control.
        foreach (var hive in new[] { RegistryHive.CurrentUser, RegistryHive.LocalMachine })
        {
            using var baseKey = RegistryKey.OpenBaseKey(hive, RegistryView.Registry64);
            using var approvals = baseKey.OpenSubKey(@"Software\Microsoft\Windows\CurrentVersion\Explorer\StartupApproved\Run");
            if (!ApprovalAllowsMigration(approvals?.GetValue("MagicCommunityDesktop"))) return false;
        }
        return true;
    }

    internal static bool ApprovalAllowsMigration(object? value) =>
        value is null || value is byte[] { Length: 12 } bytes && bytes[0] is 2 or 6;

    internal static bool HasLogonEntry()
    {
        using var machine=RegistryKey.OpenBaseKey(RegistryHive.LocalMachine,RegistryView.Registry64);
        using var run=machine.OpenSubKey(@"Software\Microsoft\Windows\CurrentVersion\Run");
        string expected="\""+Path.Combine(Win32Installation.CodeRoot,"MagicNativeEntry.exe")+"\" --logon";
        return run?.GetValue("MagicCommunityDesktop",null,RegistryValueOptions.DoNotExpandEnvironmentNames) is string command&&
            string.Equals(command.Trim(),expected,StringComparison.OrdinalIgnoreCase);
    }
    internal static bool Preference(JsonElement record,string root,string sid)
    {
        static string Text(JsonElement record,string name)=>record.TryGetProperty(name,out var value)&&value.ValueKind==JsonValueKind.String?value.GetString()!:"";
        string dataRoot=Text(record,"dataRoot");
        if(Text(record,"protocol")!=InstalledDesktop.Protocol||Text(record,"state")!="installed"||
            Text(record,"ownerSid")!=sid||Text(record,"packageFamily")!=Win32Installation.Family||Text(record,"installKind")!="win32"||
            !Guid.TryParseExact(Text(record,"installId"),"N",out _)||!Path.IsPathFullyQualified(dataRoot)||
            !string.Equals(Path.GetFullPath(dataRoot).TrimEnd('\\'),Path.GetFullPath(root).TrimEnd('\\'),StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException("启动设置不属于当前账户或当前数据目录。");
        if(!record.TryGetProperty("startupRequested",out var requested))return false;
        if(requested.ValueKind is not JsonValueKind.True and not JsonValueKind.False)throw new InvalidDataException("启动设置格式无效。");
        return requested.GetBoolean();
    }
    internal static string StartupResultDetail(JsonElement record){
        if(record.ValueKind!=JsonValueKind.Object||!record.TryGetProperty("protocol",out var protocol)||protocol.ValueKind!=JsonValueKind.String||protocol.GetString()!="Magic.StartupReceipt/1"||!record.TryGetProperty("stage",out var stage)||stage.ValueKind!=JsonValueKind.String)return "";
        string reason=stage.GetString() switch{"shell-not-ready"=>"Windows 桌面尚未就绪","data-volume-not-ready"=>"原数据磁盘尚未就绪","launch-failed"=>"程序未能启动","invalid-installation"=>"安装文件权限或位置未通过检查","profile-unreadable" or "profile-too-large"=>"启动配置未能读取","application-exited"=>"程序已退出","entry-failed"=>"入口执行失败",_=>""};
        if(reason.Length==0||!record.TryGetProperty("code",out var code)||code.ValueKind!=JsonValueKind.Number||!code.TryGetUInt32(out uint value)||value==0)return "";
        return $" 上次登录启动未完成：{reason}（错误 {value}）。";
    }
    internal static JsonObject WithPreference(JsonElement record,string root,string sid,bool enabled)
    {
        _=Preference(record,root,sid);
        var result=JsonNode.Parse(record.GetRawText())!.AsObject();
        result["startupRequested"]=enabled;result["startupConfigured"]=true;
        return result;
    }
    // Also exercised with owned installation records by the isolated check.
    internal static void SavePreference(string path, string root, string sid, bool enabled, string trigger)
    {
        if (trigger is not (RunTrigger or TaskTrigger)) throw new InvalidDataException("启动触发方式无效。");
        var after = WithPreference(InstalledDesktop.Read(path), root, sid, enabled);
        after["startupTrigger"] = trigger;
        StateStore.AtomicWrite(path, after.ToJsonString(), path + ".startup.bak");
        var saved = InstalledDesktop.Read(path);
        if (Preference(saved, root, sid) != enabled || Trigger(saved) != trigger)
            throw new IOException("启动设置未成功保存，请重试。");
    }
}
