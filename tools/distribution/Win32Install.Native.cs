using System;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.IO.Pipes;
using System.Runtime.InteropServices;
using System.Runtime.InteropServices.ComTypes;
using System.Security.Principal;
using System.Text;

namespace MagicCommunity.Setup
{
    public sealed class ProcessIdentity
    {
        public int Id, Session;
        public long Created;
        public string Path, Sid;
    }
    public sealed class LinkIdentity
    {
        public string Target, Arguments, Directory, Icon, ParsingName;
    }
    public sealed class FileUser { public int Id, Session; public string Application; }
    // .NET Framework-compatible: setup runs this helper under Windows PowerShell
    // before our bundled runtime is installed. It never launches a link target.
    public static class InstallNative
    {
        [DllImport("kernel32.dll",CharSet=CharSet.Unicode)] private static extern uint GetDriveType(string root);
        [DllImport("kernel32.dll",CharSet=CharSet.Unicode)] private static extern uint QueryDosDevice(string name,StringBuilder target,int size);
        public static bool IsFixedVolumeRoot(string path) {
            if(path==null||path.Length!=3||!char.IsLetter(path[0])||path[1]!=':'||path[2]!='\\'||GetDriveType(path)!=3)return false;
            var target=new StringBuilder(32768);
            if(QueryDosDevice(path.Substring(0,2),target,target.Capacity)==0)return false;
            const string prefix=@"\Device\HarddiskVolume";string value=target.ToString();
            if(!value.StartsWith(prefix,StringComparison.OrdinalIgnoreCase)||value.Length==prefix.Length)return false;
            for(int i=prefix.Length;i<value.Length;i++)if(value[i]<'0'||value[i]>'9')return false;
            return true; // Reject SUBST, network drives and caller-controlled aliases.
        }
        [StructLayout(LayoutKind.Sequential)] private struct SecurityAttributes {
            public int Length;
            public IntPtr Descriptor;
            public int InheritHandle;
        }
        [DllImport("kernel32.dll",CharSet=CharSet.Unicode,SetLastError=true)]
        private static extern bool CreateDirectory(string path,ref SecurityAttributes attributes);
        public static void CreateProtectedDirectory(string path,byte[] descriptor) {
            var pinned=GCHandle.Alloc(descriptor,GCHandleType.Pinned);
            try {
                var attributes=new SecurityAttributes {Length=Marshal.SizeOf(typeof(SecurityAttributes)),Descriptor=pinned.AddrOfPinnedObject()};
                // Unlike Directory.CreateDirectory, a conflicting entry must
                // fail here, including one created after destination validation.
                if(!CreateDirectory(path,ref attributes))
                    throw new Win32Exception(Marshal.GetLastWin32Error(),"无法以预定权限创建专用安装目录："+path);
            } finally {pinned.Free();}
        }
        [StructLayout(LayoutKind.Sequential)] private struct RmProcess { public uint Id; public System.Runtime.InteropServices.ComTypes.FILETIME Created; }
        [StructLayout(LayoutKind.Sequential, CharSet=CharSet.Unicode)] private struct RmInfo {
            public RmProcess Process;
            [MarshalAs(UnmanagedType.ByValTStr,SizeConst=256)] public string Application;
            [MarshalAs(UnmanagedType.ByValTStr,SizeConst=64)] public string Service;
            public uint Type,Status,Session;
            [MarshalAs(UnmanagedType.Bool)] public bool Restartable;
        }
        [DllImport("rstrtmgr.dll",CharSet=CharSet.Unicode)] private static extern int RmStartSession(out uint session,uint flags,StringBuilder key);
        [DllImport("rstrtmgr.dll",CharSet=CharSet.Unicode)] private static extern int RmRegisterResources(uint session,uint files,[MarshalAs(UnmanagedType.LPArray,ArraySubType=UnmanagedType.LPWStr)] string[] names,uint processes,IntPtr process,uint services,IntPtr service);
        [DllImport("rstrtmgr.dll",CharSet=CharSet.Unicode)] private static extern int RmGetList(uint session,out uint needed,ref uint count,[In,Out] RmInfo[] info,out uint reasons);
        [DllImport("rstrtmgr.dll")] private static extern int RmEndSession(uint session);
        public static FileUser[] FileUsers(string[] files) {
            if(files==null||files.Length==0)return new FileUser[0];
            uint session;int code=RmStartSession(out session,0,new StringBuilder(33));
            if(code!=0)throw new System.ComponentModel.Win32Exception(code,"无法检查安装文件占用。");
            try {
                // The recursive install tree can contain more than 256 EXEs/
                // DLLs. Bound each registration, not the complete file set.
                // One session accumulates every batch before querying, so a
                // process using files in several batches is reported once.
                for(int offset=0;offset<files.Length;){
                    int length=Math.Min(256,files.Length-offset);
                    var batch=new string[length];Array.Copy(files,offset,batch,0,length);
                    code=RmRegisterResources(session,(uint)length,batch,0,IntPtr.Zero,0,IntPtr.Zero);
                    if(code!=0)throw new System.ComponentModel.Win32Exception(code,"无法注册安装文件占用检查。");
                    offset+=length;
                }
                uint needed=0,count=0,reasons=0;RmInfo[] entries=null;
                for(int attempt=0;attempt<4;attempt++){
                    code=RmGetList(session,out needed,ref count,entries,out reasons);
                    if(code==0){
                        if(count==0&&reasons!=0)throw new InvalidOperationException("系统组件仍占用安装文件，尚未开始替换。");
                        var result=new FileUser[count];
                        for(int i=0;i<count;i++)result[i]=new FileUser{Id=(int)entries[i].Process.Id,Session=(int)entries[i].Session,Application=entries[i].Application};
                        return result;
                    }
                    if(code!=234)throw new System.ComponentModel.Win32Exception(code,"安装文件占用检查失败。");
                    if(needed>1024)throw new InvalidOperationException("安装文件占用进程过多，未开始替换。");
                    count=needed;entries=new RmInfo[count];
                }
                throw new InvalidOperationException("安装文件占用状态持续变化，请在安装器重试。");
            }finally{RmEndSession(session);}
        }
        // Read the exported immutable identity as PE data. Never LoadLibrary an
        // installed DLL in an elevated setup process to inspect its identity.
        public static string ReadStartTapCommit(string path) {
            using(var file=new FileStream(path,FileMode.Open,FileAccess.Read,FileShare.Read)) {
                if(file.Length<256||file.Length>4*1024*1024)return null;
                var bytes=new byte[(int)file.Length];int at=0;
                while(at<bytes.Length){int n=file.Read(bytes,at,bytes.Length-at);if(n==0)return null;at+=n;}
                try{return new TapPe(bytes).Commit();}catch(InvalidDataException){return null;}
            }
        }
        private sealed class TapPe {
            readonly byte[] b; int table,count; uint image,headers;
            public TapPe(byte[] bytes){b=bytes;}
            void Span(long at,long length){if(at<0||length<0||at>b.Length-length)throw new InvalidDataException();}
            ushort U16(long at){Span(at,2);return BitConverter.ToUInt16(b,(int)at);}
            uint U32(long at){Span(at,4);return BitConverter.ToUInt32(b,(int)at);}
            int Rva(uint address,uint length,bool immutable) {
                int found=-1;
                for(int i=0;i<count;i++){
                    int s=table+i*40;uint va=U32(s+12),size=U32(s+16),raw=U32(s+20);
                    if(address<va)continue;ulong delta=(ulong)address-va;
                    if(delta>size||length>(ulong)size-delta)continue;
                    if(found>=0||immutable&&(U32(s+36)&0x80000000)!=0)throw new InvalidDataException();
                    long offset=(long)raw+(long)delta;Span(offset,length);found=(int)offset;
                }
                if(found<0)throw new InvalidDataException();return found;
            }
            string Ascii(uint address) {
                var text=new StringBuilder();
                for(uint n=0;n<128;n++){
                    if((ulong)address+n>uint.MaxValue)throw new InvalidDataException();
                    byte value=b[Rva(address+n,1,true)];if(value==0)return text.ToString();
                    if(value<32||value>126)throw new InvalidDataException();text.Append((char)value);
                }
                throw new InvalidDataException();
            }
            public string Commit(){
                if(U16(0)!=0x5a4d)return null;uint pe=U32(60);Span(pe,24);
                if(pe<64||U32(pe)!=0x4550||U16(pe+4)!=0x8664||(U16(pe+22)&0x2002)!=0x2002)return null;
                count=U16(pe+6);uint optional=pe+24;ushort size=U16(pe+20);Span(optional,size);
                if(count<1||count>96||size<240||U16(optional)!=0x20b||U32(optional+108)<1)return null;
                image=U32(optional+56);headers=U32(optional+60);long end=(long)optional+size+count*40;
                if(end>headers||headers>b.Length||image<=headers)return null;
                table=(int)optional+size;Span(table,count*40);
                for(int i=0;i<count;i++){
                    int sec=table+i*40;uint va=U32(sec+12),raw=U32(sec+20),rawSize=U32(sec+16);
                    ulong virtualSize=Math.Max(U32(sec+8),rawSize);
                    if(virtualSize>0&&(va<headers||(ulong)va+virtualSize>image))return null;
                    if(rawSize>0){if(raw<headers)return null;Span(raw,rawSize);}
                }
                uint export=U32(optional+112),exportSize=U32(optional+116);
                if(exportSize<40||(ulong)export+exportSize>image)return null;
                int directory=Rva(export,40,true);uint functions=U32(directory+20),names=U32(directory+24);
                if(functions<1||functions>1024||names<1||names>1024)return null;
                int f=Rva(U32(directory+28),functions*4,true),n=Rva(U32(directory+32),names*4,true),o=Rva(U32(directory+36),names*2,true);
                for(uint i=0;i<names;i++){
                    if(Ascii(U32(n+i*4))!="MagicWindowsStartStyleSourceCommit")continue;
                    ushort ordinal=U16(o+i*2);if(ordinal>=functions)return null;
                    uint source=U32(f+ordinal*4);if(source>=export&&(ulong)source<(ulong)export+exportSize)return null;
                    int start=Rva(source,82,true);var result=new StringBuilder(40);
                    for(int c=0;c<40;c++){ushort ch=U16(start+c*2);if(!((ch>='0'&&ch<='9')||(ch>='a'&&ch<='f')))return null;result.Append((char)ch);}
                    return U16(start+80)==0?result.ToString():null;
                }
                return null;
            }
        }
        [DllImport("advapi32.dll", SetLastError=true)] private static extern bool OpenProcessToken(IntPtr process, uint access, out IntPtr token);
        [DllImport("kernel32.dll", SetLastError=true)] private static extern bool CloseHandle(IntPtr handle);
        [DllImport("kernel32.dll", SetLastError=true)] private static extern IntPtr OpenProcess(uint access,bool inherit,int id);
        [DllImport("kernel32.dll", SetLastError=true)] private static extern uint GetProcessId(IntPtr process);
        [DllImport("kernel32.dll", SetLastError=true)] private static extern bool GetProcessTimes(IntPtr process,out long created,out long exited,out long kernel,out long user);
        [DllImport("advapi32.dll", SetLastError=true)] private static extern bool GetTokenInformation(IntPtr token,int kind,out uint value,int length,out int returned);
        [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)] private static extern bool QueryFullProcessImageName(IntPtr process, uint flags, StringBuilder path, ref int length);
        [DllImport("kernel32.dll", SetLastError=true)] private static extern bool GetNamedPipeServerProcessId(IntPtr pipe, out uint process);
        [DllImport("kernel32.dll", SetLastError=true)] private static extern bool GetNamedPipeServerSessionId(IntPtr pipe, out uint session);
        [DllImport("kernel32.dll", SetLastError=true)] private static extern uint WaitForSingleObject(IntPtr handle,uint milliseconds);
        private const uint ProcessQueryLimitedInformation = 0x1000;
        private const uint Synchronize = 0x00100000;
        private const uint WaitObject0 = 0;
        private const uint WaitTimeout = 258;
        private const int ErrorInvalidParameter = 87;
        private const uint ExitVerificationMilliseconds = 250;

        // A process snapshot can outlive the running process. Null means Windows
        // confirmed that the candidate is gone, including an exited process with open handles.
        public static ProcessIdentity ReadProcess(int id)
        {
            IntPtr process = OpenProcess(ProcessQueryLimitedInformation | Synchronize, false, id);
            if (process == IntPtr.Zero)
            {
                int error = Marshal.GetLastWin32Error();
                if (id > 0 && error == ErrorInvalidParameter) return null;
                throw new Win32Exception(error, "打开组件进程失败");
            }
            try
            {
                if (HasExited(process, 0)) return null;
                ProcessIdentity identity;
                try
                {
                    identity = ReadProcess(process);
                }
                catch (Win32Exception)
                {
                    // Path or token information can disappear just before exit.
                    // Wait only on this handle so a recycled PID cannot affect the decision.
                    if (HasExited(process, ExitVerificationMilliseconds)) return null;
                    throw;
                }
                return HasExited(process, 0) ? null : identity;
            }
            finally { CloseHandle(process); }
        }

        private static bool HasExited(IntPtr process, uint milliseconds)
        {
            uint state = WaitForSingleObject(process, milliseconds);
            if (state == WaitObject0) return true;
            if (state == WaitTimeout) return false;
            throw new Win32Exception(Marshal.GetLastWin32Error(), "检查组件退出状态失败");
        }

        private static ProcessIdentity ReadProcess(IntPtr process)
        {
            var path=new StringBuilder(32768); int count=path.Capacity;
            if(!QueryFullProcessImageName(process,0,path,ref count))
                throw new Win32Exception(Marshal.GetLastWin32Error(), "读取组件路径失败");
            IntPtr token;
            if(!OpenProcessToken(process,8,out token))
                throw new Win32Exception(Marshal.GetLastWin32Error(), "读取组件账户失败");
            try {
                long created,exited,kernel,user;uint session;int returned;
                if(!GetProcessTimes(process,out created,out exited,out kernel,out user))
                    throw new Win32Exception(Marshal.GetLastWin32Error(), "读取组件启动时间失败");
                if(!GetTokenInformation(token,12,out session,4,out returned))
                    throw new Win32Exception(Marshal.GetLastWin32Error(), "读取组件会话失败");
                using(var identity=new WindowsIdentity(token)) return new ProcessIdentity {
                Id=(int)GetProcessId(process),Session=(int)session,Created=DateTime.FromFileTimeUtc(created).Ticks,
                Path=path.ToString(),Sid=identity.User.Value}; }
            finally {CloseHandle(token);}
        }
        private static bool Same(ProcessIdentity a,ProcessIdentity b)
        {return a.Id==b.Id&&a.Created==b.Created&&a.Session==b.Session&&a.Sid==b.Sid&&string.Equals(a.Path,b.Path,StringComparison.OrdinalIgnoreCase);}
        public static void RequestQuit(string pipeName,ProcessIdentity expected)
        {
            if(expected.Sid!=WindowsIdentity.GetCurrent().User.Value||expected.Session!=Process.GetCurrentProcess().SessionId)
                throw new InvalidOperationException("退出请求仅限发起安装的 Windows 账户和会话。");
            IntPtr process=OpenProcess(ProcessQueryLimitedInformation,false,expected.Id);
            if(process==IntPtr.Zero)throw new System.ComponentModel.Win32Exception();
            try
            {
                if(!Same(ReadProcess(process),expected))throw new InvalidOperationException("退出目标已变化。");
                using(var pipe=new NamedPipeClientStream(".",pipeName,PipeDirection.Out,PipeOptions.Asynchronous,TokenImpersonationLevel.Identification))
                {
                    pipe.Connect(2000);
                    uint id,session;
                    if(!GetNamedPipeServerProcessId(pipe.SafePipeHandle.DangerousGetHandle(),out id)||id!=expected.Id||
                        !GetNamedPipeServerSessionId(pipe.SafePipeHandle.DangerousGetHandle(),out session)||session!=expected.Session||
                        !Same(ReadProcess(process),expected))throw new InvalidOperationException("退出管道不属于已核验的社区版实例。");
                    var bytes=Encoding.UTF8.GetBytes("quit\n");
                    var write=pipe.BeginWrite(bytes,0,bytes.Length,null,null);
                    using(write.AsyncWaitHandle) {if(!write.AsyncWaitHandle.WaitOne(2000))throw new TimeoutException("退出请求发送超时。");pipe.EndWrite(write);}
                }
            }finally{CloseHandle(process);}
        }

        [ComImport,Guid("000214F9-0000-0000-C000-000000000046"),InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
        private interface IShellLink
        {
            void GetPath([Out,MarshalAs(UnmanagedType.LPWStr)]StringBuilder path,int size,IntPtr data,uint flags);
            void GetIDList(out IntPtr id);void SetIDList(IntPtr id);
            void GetDescription([Out,MarshalAs(UnmanagedType.LPWStr)]StringBuilder value,int size);void SetDescription([MarshalAs(UnmanagedType.LPWStr)]string value);
            void GetWorkingDirectory([Out,MarshalAs(UnmanagedType.LPWStr)]StringBuilder value,int size);void SetWorkingDirectory([MarshalAs(UnmanagedType.LPWStr)]string value);
            void GetArguments([Out,MarshalAs(UnmanagedType.LPWStr)]StringBuilder value,int size);void SetArguments([MarshalAs(UnmanagedType.LPWStr)]string value);
            void GetHotkey(out short value);void SetHotkey(short value);void GetShowCmd(out int value);void SetShowCmd(int value);
            void GetIconLocation([Out,MarshalAs(UnmanagedType.LPWStr)]StringBuilder value,int size,out int index);void SetIconLocation([MarshalAs(UnmanagedType.LPWStr)]string value,int index);
            void SetRelativePath([MarshalAs(UnmanagedType.LPWStr)]string path,uint reserved);void Resolve(IntPtr window,uint flags);void SetPath([MarshalAs(UnmanagedType.LPWStr)]string path);
        }
        [DllImport("shell32.dll")]private static extern int SHGetNameFromIDList(IntPtr id,uint kind,out IntPtr value);
        private static object NewLink(){return Activator.CreateInstance(Type.GetTypeFromCLSID(new Guid("00021401-0000-0000-C000-000000000046"),true));}
        public static LinkIdentity ReadLink(string file)
        {
            object obj=NewLink();IntPtr id=IntPtr.Zero,name=IntPtr.Zero;
            try {
                ((IPersistFile)obj).Load(file,0);var link=(IShellLink)obj;
                var target=new StringBuilder(32768);var args=new StringBuilder(32768);var directory=new StringBuilder(32768);var icon=new StringBuilder(32768);int index;
                link.GetPath(target,target.Capacity,IntPtr.Zero,4);link.GetArguments(args,args.Capacity);link.GetWorkingDirectory(directory,directory.Capacity);link.GetIconLocation(icon,icon.Capacity,out index);
                link.GetIDList(out id);string parsing="";
                if(id!=IntPtr.Zero&&SHGetNameFromIDList(id,0x80028000,out name)>=0)parsing=Marshal.PtrToStringUni(name)??"";
                return new LinkIdentity{Target=target.ToString(),Arguments=args.ToString(),Directory=directory.ToString(),Icon=icon.ToString(),ParsingName=parsing};
            } finally {if(name!=IntPtr.Zero)Marshal.FreeCoTaskMem(name);if(id!=IntPtr.Zero)Marshal.FreeCoTaskMem(id);Marshal.FinalReleaseComObject(obj);}
        }
        public static void SaveLink(string file,string target,string arguments,string directory)
        {
            object obj=NewLink();
            try {var link=(IShellLink)obj;link.SetPath(target);link.SetArguments(arguments);link.SetWorkingDirectory(directory);link.SetIconLocation(target,0);link.SetShowCmd(1);((IPersistFile)obj).Save(file,true);}
            finally {Marshal.FinalReleaseComObject(obj);}
        }
        public static void ReplaceLink(string temporary,string destination){File.Replace(temporary,destination,null);}
    }
}
