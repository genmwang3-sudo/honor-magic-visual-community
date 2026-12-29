// Shared by the installed settings UI, the elevated Windows PowerShell helper,
// and isolated fixtures. Keep this file compatible with the Windows C# compiler.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Security.AccessControl;
using System.Security.Principal;
using System.Text.RegularExpressions;
using System.Xml;
using System.Xml.Linq;

namespace MagicCommunity.EarlyStartup
{
    public sealed class ServiceIdentity
    {
        public uint Type=16, Start=2, Error=1;
        public string Binary="", Account=Contract.LocalService, Description=Contract.ServiceMarker;
        public string Group="", Dependencies="", RequiredPrivilege="SeChangeNotifyPrivilege", FailureCommand="", Security="";
        public bool Delayed, ExtraPrivilege;
        public uint FailureActionCount;
    }
    public sealed class CallerIdentity
    {
        public long Created;
        public uint Session;
        public string Image="", Sid="";
        public bool Elevated, Alive;
    }
    public sealed class ServiceRecord
    {
        public bool Exists;
        public string[] Owners = new string[0];
    }
    public sealed class TaskRecord
    {
        public bool Exists;
        public string Xml = "";
        public string Security = "";
        public bool Enabled;
    }
    public interface IStartupStore
    {
        ServiceRecord ReadService(); // Implementations reject foreign/unprotected service identities.
        TaskRecord ReadTask(string sid); // Includes the task security descriptor.
        void CreateService();
        void WriteOwners(string[] owners);
        void WriteTask(string sid, TaskRecord task);
        void StopService();
        void DeleteService();
    }
    public static class Contract
    {
        public const string ServiceName = "MagicCommunityEarlyStartup";
        public const string ServiceMarker = "MagicCommunity.EarlyStartup/1";
        public const string ServiceFile = "MagicEarlyStartupService.exe";
        public const string TaskPrefix = "MagicCommunityDesktop.Logon.";
        public const string TaskSource = "MagicCommunity.LogonTask/1";
        public const string Arguments = "--logon --scheduled-logon";
        public const string LocalService = @"NT AUTHORITY\LocalService";
        public const int MaxOwners = 64;
        public static readonly XNamespace Schema = "http://schemas.microsoft.com/windows/2004/02/mit/task";

        public static bool UserSid(string sid)
        {
            if (sid == null || sid.Length > 184 ||
                !Regex.IsMatch(sid, @"^S-1-(?:5-21-\d+-\d+-\d+-\d+|12-1-\d+-\d+-\d+-\d+)$")) return false;
            try { return new SecurityIdentifier(sid).Value == sid; } catch (ArgumentException) { return false; }
        }
        public static bool AccountMatches(string value, string sid, Func<string,string> resolve)
        {
            if (!UserSid(sid) || String.IsNullOrEmpty(value) || value.Length > 256 || value.IndexOf('\0') >= 0) return false;
            if (value.StartsWith("S-", StringComparison.Ordinal)) return value == sid;
            try { return resolve(value) == sid; }
            catch (IdentityNotMappedException) { return false; }
            catch (System.Security.SecurityException) { return false; }
            catch (ArgumentException) { return false; }
        }
        private static bool AccountMatches(string value, string sid)
        {
            return AccountMatches(value, sid, name => ((SecurityIdentifier)new NTAccount(name).Translate(typeof(SecurityIdentifier))).Value);
        }
        public static string Root(string value)
        {
            if (String.IsNullOrWhiteSpace(value) || value.Length > 240 || value.Length < 4 ||
                !Char.IsLetter(value[0]) || value[1] != ':' || value[2] != '\\' ||
                value.IndexOfAny(new[] { '%', '"', '\r', '\n', '\0' }) >= 0)
                throw new InvalidDataException("早启动仅支持受保护的本机安装目录。");
            string full = Path.GetFullPath(value).TrimEnd('\\');
            if (!String.Equals(full, value.TrimEnd('\\'), StringComparison.OrdinalIgnoreCase))
                throw new InvalidDataException("安装目录不是规范的绝对路径。");
            return full;
        }
        public static string Command(string root) { return "\"" + Path.Combine(Root(root), ServiceFile) + "\" --service"; }
        public static bool OwnedService(ServiceIdentity value, string root)
        {
            return value!=null && value.Type==16 && value.Start==2 && value.Error==1 &&
                value.Binary==Command(root) && String.Equals(value.Account,LocalService,StringComparison.OrdinalIgnoreCase) &&
                value.Description==ServiceMarker && !value.Delayed && value.Group=="" && value.Dependencies=="" &&
                value.RequiredPrivilege=="SeChangeNotifyPrivilege" && !value.ExtraPrivilege &&
                value.FailureActionCount==0 && value.FailureCommand=="" &&
                ProtectedDescriptor(value.Security,0x500D0172u,null);
        }
        public static bool CallerMatches(CallerIdentity value,string root,long created,uint managerSession)
        {
            return value!=null && value.Created==created && created>0 && managerSession!=0 &&
                value.Session==managerSession && value.Alive && !value.Elevated && UserSid(value.Sid) &&
                String.Equals(value.Image,Path.Combine(Root(root),"MagicCommunity.exe"),StringComparison.OrdinalIgnoreCase);
        }
        public static string[] Owners(IEnumerable<string> values)
        {
            string[] result = values.ToArray();
            if (result.Length > MaxOwners || result.Any(s => !UserSid(s)) ||
                result.Distinct(StringComparer.Ordinal).Count() != result.Length)
                throw new InvalidDataException("早启动账户记录无效，未更改系统。");
            return result.OrderBy(s => s, StringComparer.Ordinal).ToArray();
        }
        public static bool Privileged(string sid)
        {
            return sid == "S-1-5-18" || sid == "S-1-5-32-544" ||
                sid == "S-1-5-80-956008885-3418522649-1831038044-1853292631-2271478464";
        }
        public static bool ProtectedDescriptor(string sddl, uint writeMask, string allowedUser)
        {
            try
            {
                var descriptor = new RawSecurityDescriptor(sddl);
                if (descriptor.Owner == null || (!Privileged(descriptor.Owner.Value) && descriptor.Owner.Value != allowedUser) ||
                    descriptor.DiscretionaryAcl == null) return false;
                foreach (GenericAce item in descriptor.DiscretionaryAcl)
                {
                    var ace = item as CommonAce;
                    if (ace == null || ace.IsCallback) return false;
                    if ((ace.AceFlags & AceFlags.InheritOnly) != 0) continue;
                    if (ace.AceQualifier == AceQualifier.AccessDenied) continue;
                    if (ace.AceQualifier != AceQualifier.AccessAllowed) return false;
                    string sid = ace.SecurityIdentifier.Value;
                    if ((unchecked((uint)ace.AccessMask) & writeMask) != 0 && !Privileged(sid) && sid != allowedUser) return false;
                }
                return true;
            }
            catch (ArgumentException) { return false; }
        }
        public static string TaskDefinition(string root, string sid, bool early, bool enabled)
        {
            root = Root(root);
            if (!UserSid(sid)) throw new InvalidDataException("登录账户 SID 无效。");
            Func<string, object, XElement> n = (name, value) => new XElement(Schema + name, value);
            return new XElement(Schema + "Task", new XAttribute("version", "1.2"),
                n("RegistrationInfo", new[] { n("Source", TaskSource), n("Description", "Magic 视界社区版 · 登录启动") }),
                n("Triggers", n("LogonTrigger", new[] { n("Enabled", true), n("UserId", sid) })),
                n("Principals", new XElement(Schema + "Principal", new XAttribute("id", "Account"),
                    n("UserId", sid), n("LogonType", "InteractiveToken"), n("RunLevel", "LeastPrivilege"))),
                n("Settings", new[] { n("MultipleInstancesPolicy", "IgnoreNew"),
                    n("DisallowStartIfOnBatteries", false), n("StopIfGoingOnBatteries", false),
                    n("ExecutionTimeLimit", "PT0S"), n("Enabled", enabled), n("Priority", early ? 6 : 7) }),
                new XElement(Schema + "Actions", new XAttribute("Context", "Account"),
                    n("Exec", new[] { n("Command", Path.Combine(root, "MagicNativeEntry.exe")),
                        n("Arguments", Arguments), n("WorkingDirectory", root) })))
                .ToString(SaveOptions.DisableFormatting);
        }
        public static bool OwnedTask(TaskRecord record, string root, string sid, bool allowOldRoot)
        {
            if (!record.Exists) return true;
            if (!UserSid(sid) || record.Xml.Length > 65536 || record.Security.Length > 32768 ||
                !ProtectedDescriptor(record.Security, 0x500D0136u, sid)) return false;
            try
            {
                using (var reader = XmlReader.Create(new StringReader(record.Xml),
                    new XmlReaderSettings { DtdProcessing = DtdProcessing.Prohibit, XmlResolver = null, MaxCharactersInDocument = 65536 }))
                {
                    XElement task = XDocument.Load(reader).Root;
                    if (task == null || task.Name != Schema + "Task" ||
                        (string)task.Element(Schema + "RegistrationInfo").Element(Schema + "Source") != TaskSource) return false;
                    XElement[] principals = task.Element(Schema + "Principals").Elements().ToArray();
                    XElement[] actions = task.Element(Schema + "Actions").Elements().ToArray();
                    XElement[] triggers = task.Element(Schema + "Triggers").Elements().ToArray();
                    if (principals.Length != 1 || actions.Length != 1 || triggers.Length != 1 ||
                        principals[0].Name != Schema + "Principal" || actions[0].Name != Schema + "Exec" ||
                        triggers[0].Name != Schema + "LogonTrigger") return false;
                    XElement p = principals[0], a = actions[0], t = triggers[0];
                    string level = (string)p.Element(Schema + "RunLevel"), delay = (string)t.Element(Schema + "Delay");
                    if (!AccountMatches((string)p.Element(Schema + "UserId"), sid) || (string)p.Element(Schema + "LogonType") != "InteractiveToken" ||
                        (level != null && level != "LeastPrivilege") || !AccountMatches((string)t.Element(Schema + "UserId"), sid) ||
                        (delay != null && delay != "PT0S") || (string)a.Element(Schema + "Arguments") != Arguments) return false;
                    string command = (string)a.Element(Schema + "Command"), working = (string)a.Element(Schema + "WorkingDirectory");
                    if (command == null || !String.Equals(Path.GetFileName(command), "MagicNativeEntry.exe", StringComparison.OrdinalIgnoreCase)) return false;
                    string oldRoot = Root(Path.GetDirectoryName(command));
                    if (!String.Equals(working, oldRoot, StringComparison.OrdinalIgnoreCase)) return false;
                    // Migration rewrites a verified, same-account legacy action; it never executes it.
                    return allowOldRoot || String.Equals(oldRoot, Root(root), StringComparison.OrdinalIgnoreCase);
                }
            }
            catch (ArgumentException) { return false; }
            catch (XmlException) { return false; }
            catch (NullReferenceException) { return false; }
            catch (IOException) { return false; }
        }
        public static bool EarlyTask(TaskRecord task, string root, string sid)
        {
            if (!task.Exists || !task.Enabled || !OwnedTask(task, root, sid, false)) return false;
            var document = XDocument.Parse(task.Xml);
            var settings = document.Root.Element(Schema + "Settings");
            var trigger = document.Root.Element(Schema + "Triggers").Element(Schema + "LogonTrigger");
            var active = (string)trigger.Element(Schema + "Enabled");
            return (active == null || active == "true" || active == "1") &&
                settings != null && (string)settings.Element(Schema + "Priority") == "6";
        }
    }
    // No SCM, registry, UAC, files or task registration in this transaction layer.
    public static class Changes
    {
        private static void CheckTask(TaskRecord task, string root, string sid, bool legacy)
        {
            if (!Contract.OwnedTask(task, root, sid, legacy)) throw new InvalidDataException("同名登录任务的路径、账户或权限不属于社区版。");
        }
        private static void Restore(IStartupStore store, ServiceRecord before, IDictionary<string, TaskRecord> tasks)
        {
            if (before.Exists)
            {
                if (!store.ReadService().Exists) store.CreateService();
                store.WriteOwners(before.Owners);
            }
            foreach (var item in tasks) store.WriteTask(item.Key, item.Value);
            if (!before.Exists && store.ReadService().Exists) { store.StopService(); store.DeleteService(); }
        }
        public static void Set(IStartupStore store, string root, string sid, bool enabled)
        {
            int stage = 0;
            Set(store, root, sid, enabled, ref stage);
        }
        // Only the numeric stage crosses the consent boundary. Do not forward
        // exception text, paths, task XML or account identifiers to the UI.
        internal static void Set(IStartupStore store, string root, string sid, bool enabled, ref int stage)
        {
            stage = 42;
            root = Contract.Root(root);
            stage = 43;
            if (!Contract.UserSid(sid)) throw new InvalidDataException("不能为系统或其他类型账户登记登录启动。");
            stage = 45;
            ServiceRecord before = store.ReadService();
            before.Owners = Contract.Owners(before.Owners);
            stage = 46;
            TaskRecord prior = store.ReadTask(sid);
            bool ownedTask = Contract.OwnedTask(prior, root, sid, true);
            if (enabled) CheckTask(prior, root, sid, true);
            bool participant = before.Owners.Contains(sid);
            // A retry after a profile-save failure must not rewrite a working
            // machine registration. A legacy path alone is not sufficient.
            if (enabled && before.Exists && participant && Contract.EarlyTask(prior, root, sid)) return;
            // An interrupted first registration may leave a verified empty
            // service. It can be removed without touching any normal task.
            if (!enabled && !participant && (!before.Exists || before.Owners.Length != 0)) return;
            var owners = new HashSet<string>(before.Owners, StringComparer.Ordinal);
            if (enabled) owners.Add(sid); else owners.Remove(sid);
            stage = 47;
            string[] after = Contract.Owners(owners);
            var tasks = new Dictionary<string, TaskRecord>();
            if (ownedTask && (enabled || participant)) tasks.Add(sid, prior);
            try
            {
                stage = 48;
                if (enabled && !before.Exists) store.CreateService();
                stage = 49;
                // Set the normal-user entry before publishing the machine opt-in.
                if (enabled)
                    store.WriteTask(sid, new TaskRecord { Exists = true, Enabled = true,
                        Xml = Contract.TaskDefinition(root, sid, true, true), Security = TaskSecurity(sid) });
                else if (prior.Exists && ownedTask && participant)
                    store.WriteTask(sid, new TaskRecord { Exists = true, Enabled = prior.Enabled,
                        Xml = Contract.TaskDefinition(root, sid, false, prior.Enabled), Security = prior.Security });
                stage = 50;
                if (before.Exists || enabled) store.WriteOwners(after);
                stage = 51;
                if (!enabled && after.Length == 0) { store.StopService(); store.DeleteService(); }
                stage = 52;
                ServiceRecord saved = store.ReadService();
                if (enabled && (!saved.Exists || !Contract.Owners(saved.Owners).SequenceEqual(after) ||
                    !Contract.EarlyTask(store.ReadTask(sid), root, sid)))
                    throw new IOException("Windows 未确认早启动服务与当前账户登录入口。");
                if (!enabled && (saved.Exists && saved.Owners.Contains(sid)))
                    throw new IOException("Windows 未确认关闭早启动。");
            }
            catch (Exception failure)
            {
                try { Restore(store, before, tasks); }
                catch (Exception recovery) { throw new AggregateException("早启动未完成，自动恢复也未完成；请重新打开设置核对实际状态。", failure, recovery); }
                throw;
            }
        }
        public static void Remove(IStartupStore store, string root)
        {
            ServiceRecord before = store.ReadService();
            if (!before.Exists) return;
            before.Owners = Contract.Owners(before.Owners);
            var tasks = new Dictionary<string, TaskRecord>();
            foreach (string sid in before.Owners)
            {
                TaskRecord task = store.ReadTask(sid); CheckTask(task, root, sid, false); tasks.Add(sid, task);
            }
            try
            {
                store.StopService(); // Failure prevents uninstall, rather than leaving a mapped service image.
                foreach (string sid in tasks.Keys) store.WriteTask(sid, new TaskRecord());
                store.DeleteService();
                if (store.ReadService().Exists) throw new IOException("早启动服务仍存在，卸载尚未开始。");
            }
            catch (Exception failure)
            {
                try { Restore(store, before, tasks); }
                catch (Exception recovery) { throw new AggregateException("早启动卸载准备失败，需保留安装文件并核对恢复结果。", failure, recovery); }
                throw;
            }
        }
        public static string TaskSecurity(string sid)
        {
            if (!Contract.UserSid(sid)) throw new InvalidDataException("账户 SID 无效。");
            // Ordinary interactive token only; its own user can later disable the task.
            return "O:BAG:BAD:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GA;;;" + sid + ")";
        }
    }
}
