using System.IO;
using System.Runtime.InteropServices;
namespace MagicCommunity;

internal static partial class NativeSleepRequest
{
    internal const string ModernStandbyMethod="modern-standby-screen-off";
    // SYSTEM_POWER_CAPABILITIES is a stable 76-byte SDK ABI. BOOLEAN fields:
    // SystemS1/S2/S3 at 3/4/5, AoAc at 20 (also checked by the native fixture).
    private static byte[]? ReadCapabilities(){var value=new byte[76];return GetPwrCapabilities(value)?value:null;}
    internal static string Method(byte[]? capabilities)=>capabilities is {Length:>=76}&&capabilities[20]!=0&&capabilities[3]==0&&capabilities[4]==0&&capabilities[5]==0?ModernStandbyMethod:"suspend";
    private sealed class NoPrivilege:IDisposable {internal static readonly NoPrivilege Instance=new();public void Dispose(){} }
    private static bool RequestModernStandby(){
        // On S0-only machines, screen-off starts Windows' Modern Standby path.
        // Send the documented system command to our own hidden desktop window;
        // no broadcast, simulated input, service, driver or power-plan change.
        IntPtr owner=CreateSleepWindow(0x08000080,"STATIC","Magic S0 standby request",unchecked((int)0x80000000),-30000,-30000,1,1,IntPtr.Zero,IntPtr.Zero,IntPtr.Zero,IntPtr.Zero);
        if(owner==IntPtr.Zero)return false;
        bool accepted;int error;
        try{accepted=SendModernStandby(owner);error=Marshal.GetLastPInvokeError();}
        finally{DestroySleepWindow(owner);}
        if(!accepted)Marshal.SetLastPInvokeError(error);return accepted;
    }
    internal static bool SendModernStandby(IntPtr owner){
        GetSleepWindowProcess(owner,out uint pid);
        if(owner==IntPtr.Zero||pid!=Environment.ProcessId)throw new InvalidDataException("睡眠请求窗口不属于本进程。");
        // Acknowledges dispatch only; Windows owns quiescing/entering S0 and wake.
        return SendSleepCommand(owner,0x0112,new UIntPtr(0xf170),new IntPtr(2),0x22,2000,out _)!=IntPtr.Zero;
    }
    [DllImport("powrprof.dll",SetLastError=true)]
    [return:MarshalAs(UnmanagedType.U1)]private static extern bool GetPwrCapabilities([Out]byte[] capabilities);
    [DllImport("user32.dll",EntryPoint="CreateWindowExW",CharSet=CharSet.Unicode,SetLastError=true)]private static extern IntPtr CreateSleepWindow(uint ex,string cls,string name,int style,int x,int y,int width,int height,IntPtr parent,IntPtr menu,IntPtr instance,IntPtr data);
    [DllImport("user32.dll",EntryPoint="DestroyWindow")]private static extern bool DestroySleepWindow(IntPtr owner);
    [DllImport("user32.dll",EntryPoint="GetWindowThreadProcessId")]private static extern uint GetSleepWindowProcess(IntPtr owner,out uint pid);
    [DllImport("user32.dll",EntryPoint="SendMessageTimeoutW",SetLastError=true)]private static extern IntPtr SendSleepCommand(IntPtr owner,uint message,UIntPtr w,IntPtr l,uint flags,uint milliseconds,out UIntPtr result);
}
