using System.ComponentModel;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;
namespace MagicCommunity;

internal static partial class NativeSleepRequest
{
    private static int pending;
    internal static string Sleep(){
        string method=Method(ReadCapabilities());
        try{
            if(method==ModernStandbyMethod)Invoke(RequestModernStandby,()=>NoPrivilege.Instance);
            else Invoke(()=>SetSuspendState(false,false,false),ShutdownPrivilege.Acquire);
            return method;
        }catch(Exception error){error.Data["MagicSleepMethod"]=method;throw;}
    }
    // No retry or forced suspension. Test callers provide owned delegates and
    // never invoke the real power API.
    internal static void Invoke(Func<bool> suspend,Func<IDisposable> privilege){
        if(Interlocked.CompareExchange(ref pending,1,0)!=0)throw new InvalidOperationException("已有睡眠请求正在处理，请稍候。");
        try{using var scope=privilege();if(!suspend())throw Failure(Marshal.GetLastPInvokeError());}
        finally{Volatile.Write(ref pending,0);}
    }
    internal static Win32Exception Failure(int error){
        string detail=error==0?"Windows 未提供错误码":$"Windows 错误 {error}：{new Win32Exception(error).Message}";
        var failure=new Win32Exception(error==0?31:error,$"睡眠请求未完成（{detail}）。请检查电源设置。");
        failure.Data["MagicSleepRawWin32Error"]=error;return failure;
    }
    [DllImport("powrprof.dll",SetLastError=true)]
    [return:MarshalAs(UnmanagedType.U1)]private static extern bool SetSuspendState([MarshalAs(UnmanagedType.U1)]bool hibernate,[MarshalAs(UnmanagedType.U1)]bool force,[MarshalAs(UnmanagedType.U1)]bool disableWake);

    // Adjust only the current thread's token, restore its exact previous state,
    // and leave any pre-existing impersonation intact. No UAC/elevation request.
    private sealed class ShutdownPrivilege:IDisposable
    {
        private SafeAccessTokenHandle? token;private bool impersonated,changed;private TokenPrivileges before;
        internal static IDisposable Acquire(){
            var lease=new ShutdownPrivilege();
            try{
                if(!OpenThreadToken(GetCurrentThread(),0x28,true,out lease.token)){
                    int error=Marshal.GetLastPInvokeError();if(error!=1008)throw new Win32Exception(error);
                    if(!ImpersonateSelf(2))throw new Win32Exception();lease.impersonated=true;
                    if(!OpenThreadToken(GetCurrentThread(),0x28,true,out lease.token))throw new Win32Exception();
                }
                if(!LookupPrivilegeValue(null,"SeShutdownPrivilege",out var luid))throw new Win32Exception();
                var request=new TokenPrivileges{Count=1,Luid=luid,Attributes=2};
                if(!AdjustTokenPrivileges(lease.token,false,ref request,Marshal.SizeOf<TokenPrivileges>(),out lease.before,out _))throw new Win32Exception();
                int result=Marshal.GetLastPInvokeError();lease.changed=lease.before.Count>0;
                if(result!=0)throw new Win32Exception(result,"当前账户没有可用的睡眠权限。");
                return lease;
            }catch{lease.Dispose();throw;}
        }
        public void Dispose(){
            var current=Interlocked.Exchange(ref token,null);if(current is null&&!impersonated)return;int error=0;
            try{if(current is not null&&changed){bool restored=RestoreTokenPrivileges(current,false,ref before,0,IntPtr.Zero,IntPtr.Zero);int result=Marshal.GetLastPInvokeError();if(!restored||result!=0)error=result==0?31:result;}}
            finally{current?.Dispose();if(impersonated&&!RevertToSelf())error=Marshal.GetLastPInvokeError();impersonated=false;changed=false;}
            if(error!=0)throw new Win32Exception(error,"睡眠权限恢复失败。");
        }
        [StructLayout(LayoutKind.Sequential)]private struct Luid{public uint Low;public int High;}
        [StructLayout(LayoutKind.Sequential)]private struct TokenPrivileges{public uint Count;public Luid Luid;public uint Attributes;}
        [DllImport("kernel32.dll")]private static extern IntPtr GetCurrentThread();
        [DllImport("advapi32.dll",SetLastError=true)]private static extern bool OpenThreadToken(IntPtr thread,uint access,bool openAsSelf,out SafeAccessTokenHandle token);
        [DllImport("advapi32.dll",SetLastError=true)]private static extern bool ImpersonateSelf(int level);
        [DllImport("advapi32.dll",SetLastError=true)]private static extern bool RevertToSelf();
        [DllImport("advapi32.dll",SetLastError=true,CharSet=CharSet.Unicode)]private static extern bool LookupPrivilegeValue(string? system,string name,out Luid luid);
        [DllImport("advapi32.dll",SetLastError=true)]private static extern bool AdjustTokenPrivileges(SafeAccessTokenHandle token,bool disableAll,ref TokenPrivileges privileges,int length,out TokenPrivileges before,out int returned);
        [DllImport("advapi32.dll",SetLastError=true,EntryPoint="AdjustTokenPrivileges")]private static extern bool RestoreTokenPrivileges(SafeAccessTokenHandle token,bool disableAll,ref TokenPrivileges privileges,int length,IntPtr before,IntPtr returned);
    }
}
