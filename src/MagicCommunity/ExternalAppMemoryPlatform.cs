using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.Principal;
using Microsoft.Win32.SafeHandles;
using System.Text;

namespace MagicCommunity;

// Public working-set API only. All validation and the final action share one
// opened process handle; PID, HWND, session, SID and creation time are rechecked.
internal sealed class ExternalAppMemoryPlatform(string installation)
{
    private readonly string ownRoot = Path.GetFullPath(installation).TrimEnd('\\')+"\\";
    private readonly string windowsRoot = Environment.GetFolderPath(Environment.SpecialFolder.Windows).TrimEnd('\\')+"\\";
    private readonly string user = CurrentUser();
    private readonly uint session = CurrentSession();
    private static string CurrentUser(){using var identity=WindowsIdentity.GetCurrent();return identity.User!.Value;}
    private static uint CurrentSession(){using var process=Process.GetCurrentProcess();return (uint)process.SessionId;}
    internal bool UserIdle()
    {
        var value=new LastInput{Size=(uint)Marshal.SizeOf<LastInput>()};
        return GetLastInputInfo(ref value) && unchecked((uint)Environment.TickCount-value.Tick)>=15_000;
    }
    internal bool Excluded(ExternalMemoryTarget target)
    {
        if(target.Pid==Environment.ProcessId||target.Pid<=4||target.Created<=0||!Path.IsPathFullyQualified(target.Image)||target.Image.StartsWith(@"\\"))return true;
        string path=Path.GetFullPath(target.Image),name=Path.GetFileName(path);
        return path.StartsWith(ownRoot,StringComparison.OrdinalIgnoreCase)||path.StartsWith(windowsRoot,StringComparison.OrdinalIgnoreCase)||
            name.StartsWith("Magic",StringComparison.OrdinalIgnoreCase)||name.Equals("explorer.exe",StringComparison.OrdinalIgnoreCase);
    }
    private SafeProcessHandle? Open(ExternalMemoryTarget target)
    {
        if(Excluded(target))return null;
        var handle=OpenProcess(0x0400|0x0100|0x00100000,false,target.Pid);
        try {
            if(handle.IsInvalid||WaitForSingleObject(handle,0)!=258||!ProcessIdToSessionId((uint)target.Pid,out var sid)||sid!=session)return null;
            if(!GetProcessTimes(handle,out long created,out _,out _,out _)||created!=target.Created)return null;
            var path=new StringBuilder(32768);uint length=(uint)path.Capacity;
            if(!QueryFullProcessImageName(handle,0,path,ref length)||!path.ToString().Equals(target.Image,StringComparison.OrdinalIgnoreCase))return null;
            if(!IsProcessCritical(handle,out bool critical)||critical||!OpenProcessToken(handle,8,out var token))return null;
            using(token){
                using var identity=new WindowsIdentity(token.DangerousGetHandle());
                if(identity.User?.Value!=user||!GetTokenInformation(token,20,out int elevated,4,out _)||elevated!=0)return null;
            }
            if(!Background(target))return null;
            var result=handle;handle=null!;return result;
        } catch(Exception e) when(e is not OutOfMemoryException){return null;}
        finally {handle?.Dispose();}
    }
    private static bool Background(ExternalMemoryTarget target)
    {
        if(!IsWindow((nint)target.Window)||GetWindowThreadProcessId((nint)target.Window,out uint owner)==0||owner!=target.Pid)return false;
        GetWindowThreadProcessId(GetForegroundWindow(),out uint front);if(front==target.Pid)return false;
        bool found=false,safe=true;
        EnumWindows((window,_)=>{
            GetWindowThreadProcessId(window,out uint pid);
            if(pid==target.Pid&&IsWindowVisible(window)){found=true;if(!IsIconic(window)){safe=false;return false;}}
            return true;
        },0);
        return found&&safe;
    }
    internal ExternalMemorySample? Sample(ExternalMemoryTarget target)
    {
        using var process=Open(target);return process is null?null:Read(process);
    }
    private static ExternalMemorySample? Read(SafeProcessHandle process)
    {
        var memory=new Memory{Size=(uint)Marshal.SizeOf<Memory>()};
        if(!GetProcessTimes(process,out _,out _,out long kernel,out long cpu)||!GetProcessIoCounters(process,out var io)||!GetProcessMemoryInfo(process,ref memory,memory.Size))return null;
        return new((ulong)(kernel+cpu),io.ReadBytes+io.WriteBytes,(ulong)memory.WorkingSet,(ulong)memory.PrivateBytes,memory.Faults);
    }
    internal bool TryTrim(ExternalMemoryTarget target,ExternalMemorySample before,out ExternalMemorySample after)
        =>TryTrim(target,before,out after,out _);
    internal bool TryTrim(ExternalMemoryTarget target,ExternalMemorySample before,out ExternalMemorySample after,out string reason)
    {
        after=default;reason="identity-or-window-check";using var process=Open(target);if(process is null)return false;
        reason="sample-unavailable";if(Read(process) is not {} latest)return false;
        reason="cpu-or-io-active";if(!ExternalAppMemoryPolicy.Quiet(before,latest))return false;
        reason="restored-or-foreground";if(!Background(target))return false;
        // Never change quota limits, priority, execution state, services or caches.
        bool success=EmptyWorkingSet(process);int error=success?0:Marshal.GetLastWin32Error();var measured=Read(process);after=measured??latest;reason=success?(measured.HasValue?"trimmed":"trimmed-without-post-sample"):"win32-"+error;return success;
    }
    [StructLayout(LayoutKind.Sequential)] private struct LastInput {public uint Size,Tick;}
    [StructLayout(LayoutKind.Sequential)] private struct Io {public ulong Reads,Writes,Other,ReadBytes,WriteBytes,OtherBytes;}
    [StructLayout(LayoutKind.Sequential)] private struct Memory {public uint Size,Faults;public nuint PeakWorkingSet,WorkingSet,PeakPaged,Paged,PeakNonPaged,NonPaged,Pagefile,PeakPagefile,PrivateBytes;}
    private delegate bool WindowCallback(nint window,nint parameter);
    [DllImport("user32.dll")] private static extern bool GetLastInputInfo(ref LastInput input);
    [DllImport("user32.dll")] private static extern nint GetForegroundWindow();
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(nint window,out uint pid);
    [DllImport("user32.dll")] private static extern bool IsWindow(nint window);
    [DllImport("user32.dll")] private static extern bool IsWindowVisible(nint window);
    [DllImport("user32.dll")] private static extern bool IsIconic(nint window);
    [DllImport("user32.dll")] private static extern bool EnumWindows(WindowCallback callback,nint parameter);
    [DllImport("kernel32.dll",SetLastError=true)] private static extern SafeProcessHandle OpenProcess(uint access,bool inherit,int pid);
    [DllImport("kernel32.dll")] private static extern uint WaitForSingleObject(SafeProcessHandle process,uint ms);
    [DllImport("kernel32.dll")] private static extern bool ProcessIdToSessionId(uint pid,out uint session);
    [DllImport("kernel32.dll")] private static extern bool GetProcessTimes(SafeProcessHandle process,out long created,out long exited,out long kernel,out long user);
    [DllImport("kernel32.dll",CharSet=CharSet.Unicode)] private static extern bool QueryFullProcessImageName(SafeProcessHandle process,uint flags,StringBuilder path,ref uint length);
    [DllImport("kernel32.dll")] private static extern bool IsProcessCritical(SafeProcessHandle process,out bool critical);
    [DllImport("kernel32.dll")] private static extern bool GetProcessIoCounters(SafeProcessHandle process,out Io io);
    [DllImport("advapi32.dll",SetLastError=true)] private static extern bool OpenProcessToken(SafeProcessHandle process,uint access,out SafeAccessTokenHandle token);
    [DllImport("advapi32.dll")] private static extern bool GetTokenInformation(SafeAccessTokenHandle token,int kind,out int value,int size,out int returned);
    [DllImport("psapi.dll",SetLastError=true)] private static extern bool GetProcessMemoryInfo(SafeProcessHandle process,ref Memory memory,uint size);
    [DllImport("psapi.dll",SetLastError=true)] private static extern bool EmptyWorkingSet(SafeProcessHandle process);
}
