// Windows adapter shared by the installed UI and the elevated maintenance helper.
// Nothing executes on load. All changing entry points require an elevated token.
using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Security.AccessControl;
using System.Security.Principal;
using System.Text;
using System.Threading;
using Microsoft.Win32;

namespace MagicCommunity.EarlyStartup
{
    public sealed class WindowsStore : IStartupStore
    {
        public const string UninstallKey = @"SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\{80B5D4B1-E952-4B68-B38A-368DC145B09F}_is1";
        private const string ServiceKey = @"SYSTEM\CurrentControlSet\Services\MagicCommunityEarlyStartup\Parameters";
        private const uint ServiceRead = 0x20005, ServiceChange = 0xF01FF;
        private readonly string root;
        public WindowsStore(string codeRoot) { root = Contract.Root(codeRoot); }

        public static string RegisteredRoot()
        {
            using (var machine = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry64))
            using (var key = machine.OpenSubKey(UninstallKey))
            {
                if (key == null) return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles), "MagicCommunityDesktop");
                if (key.GetValueKind("InstallLocation") != RegistryValueKind.String) throw new InvalidDataException("安装位置记录无效。");
                return Contract.Root((string)key.GetValue("InstallLocation", null, RegistryValueOptions.DoNotExpandEnvironmentNames));
            }
        }
        public static void RequireAdministrator()
        {
            using (WindowsIdentity identity = WindowsIdentity.GetCurrent())
                if (!new WindowsPrincipal(identity).IsInRole(WindowsBuiltInRole.Administrator))
                    throw new UnauthorizedAccessException("登记或移除早启动服务需要本次管理员授权。");
        }
        public static void ValidateInstall(string root, bool registered)
        {
            root = Contract.Root(root);
            if (registered && !String.Equals(root, RegisteredRoot(), StringComparison.OrdinalIgnoreCase))
                throw new InvalidDataException("服务管理入口不属于当前安装目录。");
            var directory = new DirectoryInfo(root);
            for (DirectoryInfo item = directory; item != null; item = item.Parent) Protected(item, item.FullName != root);
            foreach (string name in new[] { "MagicCommunity.exe", "MagicNativeEntry.exe", Contract.ServiceFile })
                Protected(new FileInfo(Path.Combine(root, name)), false);
            Protected(new DirectoryInfo(Path.Combine(root,"Setup")), false);
            foreach (string name in new[] { "EarlyStartup.ps1", "EarlyStartup.Policy.cs", "EarlyStartup.Windows.cs" })
                Protected(new FileInfo(Path.Combine(root,"Setup",name)), false);
        }
        private static bool FixedRoot(string path)
        {
            if (path.Length != 3 || path[1] != ':' || path[2] != '\\' || Native.GetDriveType(path) != 3) return false;
            var text = new StringBuilder(32768);
            if (Native.QueryDosDevice(path.Substring(0, 2), text, text.Capacity) == 0) return false;
            const string prefix = @"\Device\HarddiskVolume";
            string value = text.ToString();
            return value.StartsWith(prefix, StringComparison.OrdinalIgnoreCase) && value.Length > prefix.Length &&
                value.Substring(prefix.Length).All(c => c >= '0' && c <= '9');
        }
        private static void Protected(FileSystemInfo file, bool ancestor)
        {
            file.Refresh();
            if (!file.Exists || (file.Attributes & FileAttributes.ReparsePoint) != 0)
                throw new InvalidDataException("安装入口不存在或含有链接：" + file.Name);
            FileSystemSecurity acl = file is DirectoryInfo ? (FileSystemSecurity)((DirectoryInfo)file).GetAccessControl() : ((FileInfo)file).GetAccessControl();
            uint writes = 0x400D0150u | (ancestor ? 0u : 6u);
            if (ancestor && FixedRoot(file.FullName)) writes = 0x100C0040u;
            if (!Contract.ProtectedDescriptor(acl.GetSecurityDescriptorSddlForm(AccessControlSections.Owner | AccessControlSections.Access), writes | 0x10000000u, null))
                throw new UnauthorizedAccessException("安装文件可被普通账户改写或所有者不可信：" + file.Name);
        }
        public static string ValidateCaller(string root, int pid, long created)
        {
            ValidateInstall(root, true);
            return Caller(root, pid, created);
        }
        private static string Caller(string root, int pid, long created)
        {
            IntPtr process = Native.OpenProcess(0x101000, false, pid);
            if (process == IntPtr.Zero) throw new Win32Exception(Marshal.GetLastWin32Error());
            IntPtr token = IntPtr.Zero;
            try
            {
                long actual, exit, kernel, user; uint session, ownSession;
                var path = new StringBuilder(32768); uint count = (uint)path.Capacity;
                if (!Native.GetProcessTimes(process, out actual, out exit, out kernel, out user) || actual != created ||
                    !Native.QueryFullProcessImageName(process, 0, path, ref count) ||
                    !String.Equals(path.ToString(), Path.Combine(root, "MagicCommunity.exe"), StringComparison.OrdinalIgnoreCase) ||
                    !Native.ProcessIdToSessionId((uint)pid, out session) || session == 0 ||
                    !Native.ProcessIdToSessionId((uint)Process.GetCurrentProcess().Id, out ownSession) || ownSession != session)
                    throw new InvalidDataException("原设置窗口已退出、身份变化或不属于本次交互会话。");
                if (!Native.OpenProcessToken(process, 8, out token)) throw new Win32Exception(Marshal.GetLastWin32Error());
                byte[] elevation = Token(token, 20); // TokenElevation: the desktop must remain ordinary-user.
                if (BitConverter.ToInt32(elevation, 0) != 0) throw new InvalidDataException("请从普通权限社区版设置中操作，不能提升整个桌面。");
                uint bytes = 0; Native.GetTokenInformationPointer(token, 1, IntPtr.Zero, 0, out bytes);
                if (bytes == 0 || bytes > 65536) throw new Win32Exception(Marshal.GetLastWin32Error());
                IntPtr userInfo = Marshal.AllocHGlobal((int)bytes);
                try
                {
                    if (!Native.GetTokenInformationPointer(token, 1, userInfo, bytes, out bytes))
                        throw new Win32Exception(Marshal.GetLastWin32Error());
                    string sid = new SecurityIdentifier(Marshal.ReadIntPtr(userInfo)).Value;
                    var identity = new CallerIdentity { Created=actual, Session=session, Image=path.ToString(), Sid=sid,
                        Elevated=BitConverter.ToInt32(elevation,0)!=0, Alive=Native.WaitForSingleObject(process,0)==258 };
                    if (!Contract.CallerMatches(identity,root,created,ownSession))
                        throw new InvalidDataException("原设置窗口身份已失效。");
                    return sid;
                }
                finally { Marshal.FreeHGlobal(userInfo); }
            }
            finally { if (token != IntPtr.Zero) Native.CloseHandle(token); Native.CloseHandle(process); }
        }
        private static byte[] Token(IntPtr handle, int kind)
        {
            uint count = 0; Native.GetTokenInformation(handle, kind, null, 0, out count);
            if (count == 0 || count > 65536) throw new Win32Exception(Marshal.GetLastWin32Error());
            byte[] bytes = new byte[count];
            if (!Native.GetTokenInformation(handle, kind, bytes, count, out count)) throw new Win32Exception(Marshal.GetLastWin32Error());
            return bytes;
        }
        public static IDisposable Lease(string root)
        {
            RequireAdministrator();
            var setup = new DirectoryInfo(Path.Combine(Contract.Root(root), "Setup")); Protected(setup, false);
            string path = Path.Combine(setup.FullName, "early-startup.lock");
            if (File.Exists(path)) Protected(new FileInfo(path), false);
            IntPtr descriptor;
            if(!Native.ConvertStringSecurityDescriptorToSecurityDescriptor("O:BAG:BAD:P(A;;FA;;;SY)(A;;FA;;;BA)(A;;FR;;;BU)",1,out descriptor,IntPtr.Zero))
                throw new Win32Exception(Marshal.GetLastWin32Error());
            var attributes=new Native.SecurityAttributes { Size=Marshal.SizeOf(typeof(Native.SecurityAttributes)), Descriptor=descriptor };
            Microsoft.Win32.SafeHandles.SafeFileHandle lease;
            try { lease=Native.CreateFile(path,0xC0000000,0,ref attributes,4,0x00200080,IntPtr.Zero); }
            finally { Native.LocalFree(descriptor); }
            if(lease.IsInvalid){int error=Marshal.GetLastWin32Error();lease.Dispose();throw new Win32Exception(error);}
            try { Protected(new FileInfo(path), false); return lease; }
            catch { lease.Dispose(); throw; }
        }
        public static void Configure(string root, int callerPid, long created, bool enabled)
        {
            int stage = 41;
            try
            {
                RequireAdministrator();
                stage = 42;
                ValidateInstall(root, true);
                stage = 43;
                string sid = Caller(root, callerPid, created);
                stage = 44;
                using (Lease(root)) Changes.Set(new WindowsStore(root), root, sid, enabled, ref stage);
            }
            catch (Exception error)
            {
                if (error is UnauthorizedAccessException || error is InvalidDataException)
                    error.Data["MagicEarlyStartupStage"] = stage;
                throw;
            }
        }
        public static void Maintenance(string root, string mode)
        {
            RequireAdministrator();
            var store = new WindowsStore(root);
            // The installer has already validated its target. This read never creates a service.
            var before = store.ReadService();
            if (!before.Exists) return;
            using (Lease(root))
            {
                before = store.ReadService();
                if (!before.Exists) return;
                if (mode == "Stop") store.StopService();
                else if (mode == "Remove") Changes.Remove(store, root);
                else if (mode == "Verify")
                {
                    ValidateInstall(root, false);
                    foreach (string sid in before.Owners)
                        if (!Contract.OwnedTask(store.ReadTask(sid), root, sid, false))
                            throw new InvalidDataException("升级未覆盖归属不符的登录任务。");
                    // Do not enable a task that its owner disabled/deleted in Windows.
                }
                else throw new ArgumentException("未知早启动维护操作。");
            }
        }

        private static IntPtr Manager(uint access)
        {
            IntPtr result = Native.OpenSCManager(null, null, access);
            if (result == IntPtr.Zero) throw new Win32Exception(Marshal.GetLastWin32Error());
            return result;
        }
        private static IntPtr Service(IntPtr manager, uint access, bool missing)
        {
            IntPtr result = Native.OpenService(manager, Contract.ServiceName, access);
            if (result == IntPtr.Zero)
            {
                int error = Marshal.GetLastWin32Error();
                if (missing && error == 1060) return result;
                throw new Win32Exception(error);
            }
            return result;
        }
        private static IntPtr Info(IntPtr service, int level, bool config)
        {
            uint needed;
            if (config) Native.QueryServiceConfig(service, IntPtr.Zero, 0, out needed);
            else Native.QueryServiceConfig2(service, level, IntPtr.Zero, 0, out needed);
            if (needed == 0 || needed > 65536) throw new Win32Exception(Marshal.GetLastWin32Error());
            IntPtr buffer = Marshal.AllocHGlobal((int)needed);
            bool ok = config ? Native.QueryServiceConfig(service, buffer, needed, out needed) :
                Native.QueryServiceConfig2(service, level, buffer, needed, out needed);
            if (!ok) { int error = Marshal.GetLastWin32Error(); Marshal.FreeHGlobal(buffer); throw new Win32Exception(error); }
            return buffer;
        }
        private static string Text(IntPtr value) { return value == IntPtr.Zero ? "" : Marshal.PtrToStringUni(value); }
        private static void CheckService(IntPtr service, string root)
        {
            var identity = new ServiceIdentity();
            IntPtr config = Info(service, 0, true);
            try
            {
                var c = (Native.Config)Marshal.PtrToStructure(config, typeof(Native.Config));
                identity.Type=c.Type; identity.Start=c.Start; identity.Error=c.Error;
                identity.Binary=Text(c.Binary); identity.Account=Text(c.Account);
                identity.Group=Text(c.Group); identity.Dependencies=Text(c.Dependencies);
            }
            finally { Marshal.FreeHGlobal(config); }
            IntPtr description = Info(service, 1, false), delayed = IntPtr.Zero, privileges = IntPtr.Zero, failure = IntPtr.Zero;
            try
            {
                identity.Description=Text(Marshal.ReadIntPtr(description));
                delayed=Info(service,3,false); identity.Delayed=Marshal.ReadInt32(delayed)!=0;
                privileges=Info(service,6,false); IntPtr names=Marshal.ReadIntPtr(privileges);
                identity.RequiredPrivilege=Text(names);
                identity.ExtraPrivilege=names!=IntPtr.Zero && Marshal.ReadInt16(names,(identity.RequiredPrivilege.Length+1)*2)!=0;
                failure=Info(service,2,false);
                var actions=(Native.FailureActions)Marshal.PtrToStructure(failure,typeof(Native.FailureActions));
                identity.FailureActionCount=actions.Count; identity.FailureCommand=Text(actions.Command);
                uint size=0; Native.QueryServiceObjectSecurity(service,5,null,0,out size);
                if(size==0||size>65536)throw new Win32Exception(Marshal.GetLastWin32Error());
                byte[] security=new byte[size];
                if(!Native.QueryServiceObjectSecurity(service,5,security,size,out size))throw new Win32Exception(Marshal.GetLastWin32Error());
                identity.Security=new RawSecurityDescriptor(security,0).GetSddlForm(AccessControlSections.Owner|AccessControlSections.Access);
                if(!Contract.OwnedService(identity,root))
                    throw new InvalidDataException("同名服务的路径、账户、权限、启动方式或失败命令不属于社区版。");
            }
            finally
            {
                Marshal.FreeHGlobal(description);
                if(delayed!=IntPtr.Zero)Marshal.FreeHGlobal(delayed);
                if(privileges!=IntPtr.Zero)Marshal.FreeHGlobal(privileges);
                if(failure!=IntPtr.Zero)Marshal.FreeHGlobal(failure);
            }
        }
        private static RegistryKey Parameters(bool write)
        {
            using (var machine = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry64))
            {
                var key = machine.OpenSubKey(ServiceKey, write);
                if (key == null) throw new InvalidDataException("早启动服务缺少受保护的账户记录。");
                try
                {
                    if (!Contract.ProtectedDescriptor(key.GetAccessControl().GetSecurityDescriptorSddlForm(AccessControlSections.Owner | AccessControlSections.Access),
                        0x500D0006u, null)) throw new UnauthorizedAccessException("早启动账户记录可被普通账户改写。");
                    return key;
                }
                catch { key.Dispose(); throw; }
            }
        }
        public ServiceRecord ReadService()
        {
            IntPtr manager = Manager(1), service = IntPtr.Zero;
            try
            {
                service = Service(manager, ServiceRead, true);
                if (service == IntPtr.Zero) return new ServiceRecord();
                CheckService(service, root);
                using (var key = Parameters(false))
                {
                    if ((string)key.GetValue("Protocol") != Contract.ServiceMarker ||
                        !String.Equals((string)key.GetValue("CodeRoot"),root,StringComparison.OrdinalIgnoreCase) || key.GetValueKind("Owners") != RegistryValueKind.MultiString)
                        throw new InvalidDataException("早启动服务的安装记录不匹配。");
                    return new ServiceRecord { Exists = true, Owners = Contract.Owners((string[])key.GetValue("Owners")) };
                }
            }
            finally { if (service != IntPtr.Zero) Native.CloseServiceHandle(service); Native.CloseServiceHandle(manager); }
        }
        public void CreateService()
        {
            RequireAdministrator(); ValidateInstall(root, false);
            IntPtr manager = Manager(3), service = IntPtr.Zero;
            try
            {
                service = Service(manager, ServiceRead, true);
                if (service != IntPtr.Zero) throw new IOException("服务在准备期间已出现，未覆盖。");
                service = Native.CreateService(manager, Contract.ServiceName, "Magic 视界社区版 · 早启动准备", ServiceChange,
                    16, 2, 1, Contract.Command(root), null, IntPtr.Zero, null, Contract.LocalService, null);
                if (service == IntPtr.Zero) throw new Win32Exception(Marshal.GetLastWin32Error());
                try
                {
                    SetStringInfo(service, 1, Contract.ServiceMarker);
                    SetStringInfo(service, 6, "SeChangeNotifyPrivilege\0");
                    IntPtr security;
                    if (!Native.ConvertStringSecurityDescriptorToSecurityDescriptor("O:BAG:BAD:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;CCLCRC;;;BU)", 1, out security, IntPtr.Zero))
                        throw new Win32Exception(Marshal.GetLastWin32Error());
                    try { if (!Native.SetServiceObjectSecurity(service, 5, security)) throw new Win32Exception(Marshal.GetLastWin32Error()); }
                    finally { Native.LocalFree(security); }
                    using (var machine = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry64))
                    {
                        using(var created=machine.CreateSubKey(ServiceKey,true)) { }
                        using(var key=machine.OpenSubKey(ServiceKey,RegistryKeyPermissionCheck.ReadWriteSubTree,RegistryRights.FullControl))
                        {
                        var acl = new RegistrySecurity();
                        acl.SetOwner(new SecurityIdentifier("S-1-5-32-544")); acl.SetAccessRuleProtection(true, false);
                        foreach (string sid in new[] { "S-1-5-18", "S-1-5-32-544" })
                            acl.AddAccessRule(new RegistryAccessRule(new SecurityIdentifier(sid), RegistryRights.FullControl, AccessControlType.Allow));
                        acl.AddAccessRule(new RegistryAccessRule(new SecurityIdentifier("S-1-5-32-545"), RegistryRights.ReadKey, AccessControlType.Allow));
                        key.SetAccessControl(acl);
                        key.SetValue("Protocol", Contract.ServiceMarker, RegistryValueKind.String);
                        key.SetValue("CodeRoot", root, RegistryValueKind.String);
                        key.SetValue("Owners", new string[0], RegistryValueKind.MultiString);
                        }
                    }
                    CheckService(service, root);
                }
                catch { Native.DeleteService(service); throw; }
            }
            finally { if (service != IntPtr.Zero) Native.CloseServiceHandle(service); Native.CloseServiceHandle(manager); }
            // No StartService call: preparation starts at the next Windows boot.
        }
        private static void SetStringInfo(IntPtr service, int level, string text)
        {
            IntPtr value = Marshal.StringToHGlobalUni(text), info = Marshal.AllocHGlobal(IntPtr.Size);
            try
            {
                Marshal.WriteIntPtr(info, value);
                if (!Native.ChangeServiceConfig2(service, level, info)) throw new Win32Exception(Marshal.GetLastWin32Error());
            }
            finally { Marshal.FreeHGlobal(info); Marshal.FreeHGlobal(value); }
        }
        public void WriteOwners(string[] owners)
        {
            RequireAdministrator(); ReadService();
            using (var key = Parameters(true)) key.SetValue("Owners", Contract.Owners(owners), RegistryValueKind.MultiString);
        }
        public void StopService()
        {
            RequireAdministrator(); if (!ReadService().Exists) return;
            IntPtr manager = Manager(1), service = IntPtr.Zero;
            try
            {
                service = Service(manager, ServiceRead | 0x20, false); CheckService(service, root);
                Native.Status status = Status(service);
                if (status.State == 1) return;
                Native.Status ignored;
                if (status.State != 3 && !Native.ControlService(service, 1, out ignored) && Marshal.GetLastWin32Error() != 1062)
                    throw new Win32Exception(Marshal.GetLastWin32Error());
                var clock = Stopwatch.StartNew();
                while (Status(service).State != 1)
                {
                    if (clock.ElapsedMilliseconds >= 4000) throw new IOException("早启动准备未在期限内停止；未覆盖或卸载文件。");
                    Thread.Sleep(25);
                }
            }
            finally { if (service != IntPtr.Zero) Native.CloseServiceHandle(service); Native.CloseServiceHandle(manager); }
        }
        private static Native.Status Status(IntPtr service)
        {
            Native.Status status; uint needed;
            if (!Native.QueryServiceStatusEx(service, 0, out status, (uint)Marshal.SizeOf(typeof(Native.Status)), out needed))
                throw new Win32Exception(Marshal.GetLastWin32Error());
            return status;
        }
        public void DeleteService()
        {
            RequireAdministrator(); if (!ReadService().Exists) return;
            IntPtr manager = Manager(1), service = IntPtr.Zero;
            try
            {
                service = Service(manager, ServiceRead | 0x10000, false); CheckService(service, root);
                if (Status(service).State != 1) throw new IOException("只能移除已停止的自有早启动服务。");
                if (!Native.DeleteService(service)) throw new Win32Exception(Marshal.GetLastWin32Error());
            }
            finally { if (service != IntPtr.Zero) Native.CloseServiceHandle(service); Native.CloseServiceHandle(manager); }
            var clock = Stopwatch.StartNew();
            while (true)
            {
                manager = Manager(1); service = Native.OpenService(manager, Contract.ServiceName, ServiceRead);
                int error = Marshal.GetLastWin32Error();
                if (service != IntPtr.Zero) Native.CloseServiceHandle(service);
                Native.CloseServiceHandle(manager);
                if (service == IntPtr.Zero && error == 1060) return;
                if (service == IntPtr.Zero && error != 1072) throw new Win32Exception(error);
                if (clock.ElapsedMilliseconds >= 2000) throw new IOException("服务仍等待 Windows 释放句柄，请重试；未强制结束其他进程。");
                Thread.Sleep(25);
            }
        }

        private static void Release(object value) { if (value != null && Marshal.IsComObject(value)) Marshal.ReleaseComObject(value); }
        private static object Find(dynamic folder, string name)
        {
            try { return folder.GetTask(name); }
            catch (Exception e) { if (e.HResult == unchecked((int)0x80070002)) return null; throw; }
        }
        private static T WithFolder<T>(Func<dynamic, T> action)
        {
            object service = null, folder = null;
            try
            {
                service = Activator.CreateInstance(Type.GetTypeFromProgID("Schedule.Service", true));
                ((dynamic)service).Connect(); folder = ((dynamic)service).GetFolder("\\");
                return action(folder);
            }
            finally { Release(folder); Release(service); }
        }
        public TaskRecord ReadTask(string sid)
        {
            if (!Contract.UserSid(sid)) throw new InvalidDataException("任务账户无效。");
            return WithFolder<TaskRecord>(folder =>
            {
                object task = Find(folder, Contract.TaskPrefix + sid);
                try
                {
                    if (task == null) return new TaskRecord();
                    return new TaskRecord { Exists = true, Xml = (string)((dynamic)task).Xml,
                        Security = (string)((dynamic)task).GetSecurityDescriptor(5), Enabled = (bool)((dynamic)task).Enabled };
                }
                finally { Release(task); }
            });
        }
        public void WriteTask(string sid, TaskRecord task)
        {
            RequireAdministrator();
            WithFolder<int>(folder =>
            {
                TaskRecord current = ReadTask(sid);
                if (!Contract.OwnedTask(current, root, sid, true) || !Contract.OwnedTask(task, root, sid, true))
                    throw new InvalidDataException("拒绝覆盖或恢复归属不符的任务。");
                string name = Contract.TaskPrefix + sid;
                if (!task.Exists) { if (current.Exists) folder.DeleteTask(name, 0); return 0; }
                object registered = null;
                try
                {
                    registered = folder.RegisterTask(name, task.Xml, current.Exists ? 6 : 2, sid, null, 3, task.Security);
                    if (registered == null) throw new IOException("任务计划程序未返回登录入口。");
                    ((dynamic)registered).Enabled = task.Enabled;
                }
                finally { Release(registered); }
                TaskRecord actual = ReadTask(sid);
                if (!Contract.OwnedTask(actual, root, sid, true) || !actual.Exists || actual.Enabled != task.Enabled)
                    throw new IOException("登录任务的保存或权限回读失败。");
                return 0;
            });
        }

        private static class Native
        {
            [StructLayout(LayoutKind.Sequential)] internal struct SecurityAttributes
            { public int Size; public IntPtr Descriptor; [MarshalAs(UnmanagedType.Bool)] public bool Inherit; }
            [DllImport("kernel32.dll",EntryPoint="CreateFileW",CharSet=CharSet.Unicode,SetLastError=true)]
            internal static extern Microsoft.Win32.SafeHandles.SafeFileHandle CreateFile(string path,uint access,uint share,ref SecurityAttributes attributes,uint creation,uint flags,IntPtr template);
            [StructLayout(LayoutKind.Sequential)] internal struct Config
            { public uint Type, Start, Error; public IntPtr Binary, Group; public uint Tag; public IntPtr Dependencies, Account, Display; }
            [StructLayout(LayoutKind.Sequential)] internal struct Status
            { public uint Type, State, Controls, Win32, Specific, Checkpoint, Hint, Pid, Flags; }
            [StructLayout(LayoutKind.Sequential)] internal struct FailureActions
            { public uint Reset; public IntPtr Reboot, Command; public uint Count; public IntPtr Actions; }
            [DllImport("advapi32.dll", CharSet=CharSet.Unicode, SetLastError=true)] internal static extern IntPtr OpenSCManager(string machine,string database,uint access);
            [DllImport("advapi32.dll", CharSet=CharSet.Unicode, SetLastError=true)] internal static extern IntPtr OpenService(IntPtr manager,string name,uint access);
            [DllImport("advapi32.dll", CharSet=CharSet.Unicode, SetLastError=true)] internal static extern IntPtr CreateService(IntPtr manager,string name,string display,uint access,uint type,uint start,uint error,string binary,string group,IntPtr tag,string dependencies,string account,string password);
            [DllImport("advapi32.dll", SetLastError=true)] internal static extern bool CloseServiceHandle(IntPtr handle);
            [DllImport("advapi32.dll", CharSet=CharSet.Unicode, SetLastError=true)] internal static extern bool QueryServiceConfig(IntPtr service,IntPtr buffer,uint size,out uint needed);
            [DllImport("advapi32.dll", CharSet=CharSet.Unicode, SetLastError=true)] internal static extern bool QueryServiceConfig2(IntPtr service,int level,IntPtr buffer,uint size,out uint needed);
            [DllImport("advapi32.dll", CharSet=CharSet.Unicode, SetLastError=true)] internal static extern bool ChangeServiceConfig2(IntPtr service,int level,IntPtr info);
            [DllImport("advapi32.dll", SetLastError=true)] internal static extern bool QueryServiceObjectSecurity(IntPtr service,uint info,byte[] buffer,uint size,out uint needed);
            [DllImport("advapi32.dll", SetLastError=true)] internal static extern bool SetServiceObjectSecurity(IntPtr service,uint info,IntPtr descriptor);
            [DllImport("advapi32.dll", SetLastError=true)] internal static extern bool QueryServiceStatusEx(IntPtr service,int level,out Status status,uint size,out uint needed);
            [DllImport("advapi32.dll", SetLastError=true)] internal static extern bool ControlService(IntPtr service,uint control,out Status status);
            [DllImport("advapi32.dll", SetLastError=true)] internal static extern bool DeleteService(IntPtr service);
            [DllImport("advapi32.dll", CharSet=CharSet.Unicode, SetLastError=true)] internal static extern bool ConvertStringSecurityDescriptorToSecurityDescriptor(string text,uint version,out IntPtr descriptor,IntPtr size);
            [DllImport("kernel32.dll")] internal static extern IntPtr LocalFree(IntPtr value);
            [DllImport("kernel32.dll", CharSet=CharSet.Unicode)] internal static extern uint GetDriveType(string root);
            [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)] internal static extern uint QueryDosDevice(string name,StringBuilder buffer,int size);
            [DllImport("kernel32.dll", SetLastError=true)] internal static extern IntPtr OpenProcess(uint access,bool inherit,int pid);
            [DllImport("kernel32.dll", SetLastError=true)] internal static extern bool CloseHandle(IntPtr handle);
            [DllImport("kernel32.dll", SetLastError=true)] internal static extern bool GetProcessTimes(IntPtr process,out long created,out long exit,out long kernel,out long user);
            [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)] internal static extern bool QueryFullProcessImageName(IntPtr process,uint flags,StringBuilder name,ref uint length);
            [DllImport("kernel32.dll", SetLastError=true)] internal static extern bool ProcessIdToSessionId(uint pid,out uint session);
            [DllImport("kernel32.dll")] internal static extern uint WaitForSingleObject(IntPtr handle,uint milliseconds);
            [DllImport("advapi32.dll", SetLastError=true)] internal static extern bool OpenProcessToken(IntPtr process,uint access,out IntPtr token);
            [DllImport("advapi32.dll", SetLastError=true)] internal static extern bool GetTokenInformation(IntPtr token,int kind,byte[] buffer,uint length,out uint needed);
            [DllImport("advapi32.dll", EntryPoint="GetTokenInformation", SetLastError=true)] internal static extern bool GetTokenInformationPointer(IntPtr token,int kind,IntPtr buffer,uint length,out uint needed);
        }
    }
}
