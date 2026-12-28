using System.Runtime.InteropServices;
using System.Text;

namespace MagicCommunity;

// TrackPopupMenu normally dismisses on outside clicks only when its owner is
// foreground. Observe for this one native menu loop, including denied focus;
// never swallow a click or call back into menu tracking from the hook.
internal sealed class NativeMenuDismissScope : IDisposable
{
    private readonly nint owner;
    private readonly uint thread;
    private readonly MouseProc callback;
    private nint hook;
    private bool queued;
    internal bool Active=>hook!=0;
    internal int Error {get;}
    internal NativeMenuDismissScope(nint owner)
    {
        this.owner=owner;thread=GetWindowThreadProcessId(owner,out uint pid);
        if(thread!=GetCurrentThreadId()||pid!=Environment.ProcessId)throw new InvalidOperationException("Native menu owner is not on this worker thread.");
        callback=Mouse;hook=SetWindowsHookEx(14,callback,GetModuleHandle(null),0);
        if(hook==0)Error=Marshal.GetLastWin32Error();
    }
    internal void Pointer(int x,int y)
    {
        if(!Active||queued)return;
        nint window=WindowFromPoint(new Point(x,y));
        if(window!=0&&GetWindowThreadProcessId(window,out _)==thread){
            var name=new StringBuilder(80);GetClassName(window,name,name.Capacity);
            if(name.ToString()=="#32768")return; // Root and every native submenu.
        }
        queued=PostMessage(owner,0x1f,0,0); // WM_CANCELMODE, processed by User32.
    }
    private nint Mouse(int code,nuint message,nint data)
    {
        if(code==0&&data!=0&&message is 0x201 or 0x204 or 0x207 or 0x20b){
            try{var point=Marshal.PtrToStructure<Point>(data);Pointer(point.X,point.Y);}catch(Exception e)when(e is not OutOfMemoryException){}
        }
        return CallNextHookEx(0,code,message,data);
    }
    public void Dispose(){if(hook!=0){UnhookWindowsHookEx(hook);hook=0;}GC.KeepAlive(callback);}
    [StructLayout(LayoutKind.Sequential)]private readonly record struct Point(int X,int Y);
    private delegate nint MouseProc(int code,nuint message,nint data);
    [DllImport("user32.dll",SetLastError=true,EntryPoint="SetWindowsHookExW")]private static extern nint SetWindowsHookEx(int kind,MouseProc callback,nint module,uint thread);
    [DllImport("user32.dll")]private static extern bool UnhookWindowsHookEx(nint hook);
    [DllImport("user32.dll")]private static extern nint CallNextHookEx(nint hook,int code,nuint message,nint data);
    [DllImport("user32.dll")]private static extern nint WindowFromPoint(Point point);
    [DllImport("user32.dll",CharSet=CharSet.Unicode,EntryPoint="GetClassNameW")]private static extern int GetClassName(nint window,StringBuilder name,int count);
    [DllImport("user32.dll")]private static extern uint GetWindowThreadProcessId(nint window,out uint pid);
    [DllImport("kernel32.dll")]private static extern uint GetCurrentThreadId();
    [DllImport("kernel32.dll",CharSet=CharSet.Unicode,EntryPoint="GetModuleHandleW")]private static extern nint GetModuleHandle(string? name);
    [DllImport("user32.dll",EntryPoint="PostMessageW")]private static extern bool PostMessage(nint window,uint message,nint w,nint l);
}
