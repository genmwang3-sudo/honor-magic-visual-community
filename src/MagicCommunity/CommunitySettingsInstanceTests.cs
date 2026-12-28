using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;

namespace MagicCommunity;

// Every process is our candidate, explicitly bound to this inactive desktop.
// Actions target only HWNDs whose PID belongs to the retained process handle.
internal static class CommunitySettingsInstanceTests
{
    internal static async Task Run(string fixture,string executable,Action<string,bool> check)
    {
        executable=Path.GetFullPath(executable);fixture=Path.GetFullPath(fixture);
        if(!executable.Contains("\\artifacts\\",StringComparison.OrdinalIgnoreCase)||Path.GetFileName(executable)!="MagicCommunity.exe"||!File.Exists(executable))throw new InvalidOperationException("Use the owned candidate apphost.");
        Directory.CreateDirectory(fixture);
        string desktop=Name(GetThreadDesktop(GetCurrentThreadId()));
        nint input=OpenInputDesktop(0,false,1);try{if(input==0||Name(input)==desktop)throw new InvalidOperationException("Instance checks require an inactive private desktop.");}finally{if(input!=0)CloseDesktop(input);}
        void Assert(string name,bool ok)=>check("settings instance: "+name,ok);
        async Task Until(Func<bool> ready,string name){for(int i=0;i<200;i++){if(ready())return;await Task.Delay(25);}throw new TimeoutException(name);}
        string Root(string name){string value=Path.Combine(fixture,name);Directory.CreateDirectory(Path.Combine(value,"data"));File.WriteAllText(Path.Combine(value,"data/ui-preferences.json"),"{\"WindowAnimations\":false}");return value;}
        Child Start(string root,params string[] options)=>Child.Start(executable,root,Name(GetProcessWindowStation())+"\\"+desktop,options);
        async Task Client(string root,params string[] options){using var p=Start(root,options);await Until(()=>p.Exited,"single-instance client exit");Assert("secondary "+string.Join(' ',options)+" exits normally",p.ExitCode==0);}
        string cold=Root("cold-settings");
        using(var primary=Start(cold,"--settings")){
            await Until(()=>Windows(primary.Pid).Any(w=>w.Settings&&w.Visible),"cold settings window");
            var first=Windows(primary.Pid).Single(w=>w.Settings&&w.Visible);
            Assert("cold --settings opens only real settings, with no developer MainWindow",Windows(primary.Pid).Count(w=>w.Visible&&!w.Tool)==1);
            await Client(cold,"--settings");Assert("actual named-pipe settings command retains the initial HWND",Windows(primary.Pid).Count(w=>w.Settings&&w.Visible)==1&&Windows(primary.Pid).Any(w=>w.Handle==first.Handle));
            Post(primary,first.Handle,0x112,0xf020);
            await Until(()=>IsIconic(first.Handle),"owned settings minimize");
            await Client(cold,"--settings");
            await Until(()=>!IsIconic(first.Handle),"single-instance restore");Assert("actual settings command restores the same minimized HWND",Windows(primary.Pid).Single(w=>w.Settings&&w.Visible).Handle==first.Handle);
            Post(primary,first.Handle,0x10,0);await Until(()=>primary.Exited,"settings-only cold process exits after its sole window closes");
            Assert("settings-only close leaves no empty resident process",primary.ExitCode==0);
        }
        using(var reopened=Start(cold,"--settings")){
            await Until(()=>Windows(reopened.Pid).Any(w=>w.Settings&&w.Visible),"cold reopen after process exit");
            Assert("persisted --settings intent can open again after the old process exited",Windows(reopened.Pid).Count(w=>w.Settings&&w.Visible)==1);
            await Client(cold,"--quit");await Until(()=>reopened.Exited,"owned quit");
        }
        string retained=Root("retained-main");
        using(var primary=Start(retained,"--settings")){
            await Until(()=>Windows(primary.Pid).Any(w=>w.Settings&&w.Visible),"retained initial settings");
            var original=Windows(primary.Pid).Single(w=>w.Settings&&w.Visible);
            await Client(retained); // The existing explicit show command owns Main's lifecycle.
            await Until(()=>Windows(primary.Pid).Count(w=>w.Visible&&!w.Tool)>=2,"explicit show MainWindow");
            Post(primary,original.Handle,0x10,0);
            await Until(()=>!Windows(primary.Pid).Any(w=>w.Settings),"settings close while explicit Main exists");
            Assert("an explicit show request preserves its existing Main lifecycle",!primary.Exited&&Windows(primary.Pid).Any(w=>w.Visible&&!w.Tool));
            await Client(retained,"--settings");await Until(()=>Windows(primary.Pid).Any(w=>w.Settings&&w.Visible),"named-pipe reopen after settings Closed");
            var replacement=Windows(primary.Pid).Single(w=>w.Settings&&w.Visible);
            Assert("settings reopens inside the same retained owner process",!primary.Exited&&replacement.Handle!=0);
            await Client(retained,"--settings");await Client(retained,"--settings");
            Assert("repeated actual settings commands do not create duplicate windows",Windows(primary.Pid).Count(w=>w.Settings&&w.Visible)==1&&Windows(primary.Pid).Single(w=>w.Settings&&w.Visible).Handle==replacement.Handle);
            await Client(retained,"--quit");await Until(()=>primary.Exited,"retained owned quit");Assert("existing quit route still exits the owned process",primary.ExitCode==0);
        }
    }
    private sealed class Child:IDisposable
    {
        private nint handle;internal readonly uint Pid;
        private Child(nint process,uint pid){handle=process;Pid=pid;}
        internal bool Exited=>WaitForSingleObject(handle,0)==0;
        internal uint ExitCode{get{if(!GetExitCodeProcess(handle,out uint value))throw new Win32Exception();return value;}}
        internal static Child Start(string executable,string root,string desktop,string[] args){
            var command=new StringBuilder(Quote(executable)+" --root "+Quote(root));foreach(string value in args)command.Append(' ').Append(Quote(value));
            var startup=new Startup{Size=Marshal.SizeOf<Startup>(),Desktop=desktop};
            if(!CreateProcess(executable,command,0,0,false,0x08000000,0,Path.GetDirectoryName(executable),ref startup,out var process))throw new Win32Exception(Marshal.GetLastWin32Error());
            CloseHandle(process.Thread);return new(process.Process,process.Pid);
        }
        public void Dispose(){if(handle==0)return;if(!Exited){TerminateProcess(handle,1);WaitForSingleObject(handle,2000);}CloseHandle(handle);handle=0;}
    }
    private sealed record OwnedWindow(nint Handle,bool Settings,bool Visible,bool Tool);
    private static List<OwnedWindow> Windows(uint pid){var result=new List<OwnedWindow>();EnumWindows((hwnd,_)=>{GetWindowThreadProcessId(hwnd,out uint owner);if(owner==pid)result.Add(new(hwnd,GetProp(hwnd,"MagicCommunity.SettingsWindow")==1,IsWindowVisible(hwnd),(GetWindowLongPtr(hwnd,-20).ToInt64()&0x80)!=0));return true;},0);return result;}
    private static void Post(Child owner,nint hwnd,uint message,nuint w){GetWindowThreadProcessId(hwnd,out uint pid);if(owner.Exited||pid!=owner.Pid)throw new InvalidOperationException("Owned test HWND changed.");if(!PostMessage(hwnd,message,w,0))throw new Win32Exception();}
    private static string Quote(string value){if(value.Contains('"'))throw new ArgumentException("Unexpected quote in fixture path.");return "\""+value+new string('\\',value.Length-value.TrimEnd('\\').Length)+"\"";}
    private static string Name(nint value){var text=new StringBuilder(256);if(!GetUserObjectInformation(value,2,text,text.Capacity*2,out _))throw new Win32Exception();return text.ToString();}
    private delegate bool WindowEnum(nint hwnd,nint context);
    [StructLayout(LayoutKind.Sequential,CharSet=CharSet.Unicode)]private struct Startup{public int Size;public string? Reserved,Desktop,Title;public uint X,Y,Width,Height,CharsX,CharsY,Fill,Flags;public ushort Show,ReservedCount;public nint ReservedBytes,Input,Output,Error;}
    [StructLayout(LayoutKind.Sequential)]private struct ProcessInfo{public nint Process,Thread;public uint Pid,Tid;}
    [DllImport("kernel32.dll",EntryPoint="CreateProcessW",CharSet=CharSet.Unicode,SetLastError=true)]private static extern bool CreateProcess(string app,StringBuilder command,nint security,nint threadSecurity,bool inherit,uint flags,nint environment,string? directory,ref Startup startup,out ProcessInfo process);
    [DllImport("kernel32.dll")]private static extern uint WaitForSingleObject(nint handle,uint time);
    [DllImport("kernel32.dll")]private static extern bool GetExitCodeProcess(nint process,out uint code);
    [DllImport("kernel32.dll")]private static extern bool TerminateProcess(nint process,uint code);
    [DllImport("kernel32.dll")]private static extern bool CloseHandle(nint handle);
    [DllImport("kernel32.dll")]private static extern uint GetCurrentThreadId();
    [DllImport("user32.dll")]private static extern nint GetThreadDesktop(uint thread);
    [DllImport("user32.dll")]private static extern nint GetProcessWindowStation();
    [DllImport("user32.dll")]private static extern nint OpenInputDesktop(uint flags,bool inherit,uint access);
    [DllImport("user32.dll")]private static extern bool CloseDesktop(nint desktop);
    [DllImport("user32.dll",EntryPoint="GetUserObjectInformationW",CharSet=CharSet.Unicode)]private static extern bool GetUserObjectInformation(nint handle,int index,StringBuilder value,int bytes,out int required);
    [DllImport("user32.dll")]private static extern bool EnumWindows(WindowEnum callback,nint context);
    [DllImport("user32.dll")]private static extern uint GetWindowThreadProcessId(nint hwnd,out uint pid);
    [DllImport("user32.dll",EntryPoint="GetPropW",CharSet=CharSet.Unicode)]private static extern nint GetProp(nint hwnd,string name);
    [DllImport("user32.dll")]private static extern bool IsWindowVisible(nint hwnd);
    [DllImport("user32.dll")]private static extern bool IsIconic(nint hwnd);
    [DllImport("user32.dll",EntryPoint="GetWindowLongPtrW")]private static extern nint GetWindowLongPtr(nint hwnd,int index);
    [DllImport("user32.dll",EntryPoint="PostMessageW",SetLastError=true)]private static extern bool PostMessage(nint hwnd,uint message,nuint w,nint l);
}
