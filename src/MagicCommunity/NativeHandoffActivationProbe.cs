using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Text.Json;
using System.Windows;
using System.Windows.Input;
using System.Windows.Interop;

namespace MagicCommunity;

// Test-only, read-only observer for this thread's HWNDs. It never filters a
// message or requests activation; transient activation cannot evade the check
// merely by returning focus before the final snapshot.
internal sealed class NativeHandoffActivationProbe : IDisposable
{
    private sealed record Message(long Hwnd,long Root,uint Id,long W,double Ms,string Phase);
    private readonly List<Message> messages=[];
    private readonly List<object> samples=[];
    private readonly HashSet<IntPtr> windows=[];
    private readonly Stopwatch clock=Stopwatch.StartNew();
    private readonly Callback callback;
    private readonly IntPtr hook;
    private readonly string output;
    internal string Phase="prepare";
    internal NativeHandoffActivationProbe(string fixture){
        output=Path.Combine(fixture,"editor-activation.json");callback=Observe;
        hook=SetWindowsHookEx(4,callback,IntPtr.Zero,GetCurrentThreadId());
        if(hook==IntPtr.Zero)throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());
        Sample("before editor creation");
    }
    internal void Track(Window window){windows.Add(new WindowInteropHelper(window).Handle);Sample("editor constructed");}
    private IntPtr Observe(int code,IntPtr w,IntPtr l){
        if(code>=0){var value=Marshal.PtrToStructure<CallWindow>(l);
            if(value.Id is 0x6 or 0x7 or 0x8 or 0x18 or 0x1c or 0x81 or 0x82){
                GetWindowThreadProcessId(value.Window,out uint pid);
                if(pid==(uint)Environment.ProcessId)messages.Add(new(value.Window.ToInt64(),GetAncestor(value.Window,2).ToInt64(),value.Id,value.W.ToInt64(),clock.Elapsed.TotalMilliseconds,Phase));
            }
        }
        return CallNextHookEx(IntPtr.Zero,code,w,l);
    }
    private bool Owned(IntPtr window)=>windows.Contains(window)||windows.Contains(GetAncestor(window,2));
    private bool Owned(Message message)=>windows.Contains(new(message.Hwnd))||windows.Contains(new(message.Root));
    internal bool NoActivation=>!messages.Any(m=>Owned(m)&&(m.Id==0x6&&(m.W&0xffff)!=0||m.Id==0x1c&&m.W!=0||m.Id==0x7))&&
        !Owned(GetForegroundWindow())&&!Owned(GetActiveWindow())&&!Owned(GetFocus());
    internal bool ObservedCreation=>messages.Any(m=>Owned(m)&&m.Id==0x18&&m.W!=0);
    internal void Sample(string name){
        var foreground=GetForegroundWindow();GetWindowThreadProcessId(foreground,out uint pid);
        samples.Add(new{name,ms=clock.Elapsed.TotalMilliseconds,foreground=foreground.ToInt64(),foregroundPid=pid,active=GetActiveWindow().ToInt64(),focus=GetFocus().ToInt64(),ownForeground=Owned(foreground),ownActive=Owned(GetActiveWindow()),ownFocus=Owned(GetFocus()),keyboardFocus=Keyboard.FocusedElement?.GetType().Name});
    }
    public void Dispose(){
        Sample("observer disposed");UnhookWindowsHookEx(hook);
        File.WriteAllText(output,JsonSerializer.Serialize(new{processId=Environment.ProcessId,threadId=GetCurrentThreadId(),editorHandles=windows.Select(w=>w.ToInt64()),noOwnedActivation=NoActivation,observedCreation=ObservedCreation,ownedMessages=messages.Where(Owned),samples,scope="Read-only current-thread owned HWND messages, including transient activation and focus, on the runner's private unswitched desktop."},new JsonSerializerOptions{WriteIndented=true}));
        GC.KeepAlive(callback);
    }
    private delegate IntPtr Callback(int code,IntPtr w,IntPtr l);
    [StructLayout(LayoutKind.Sequential)]private struct CallWindow{public IntPtr L,W;public uint Id;public IntPtr Window;}
    [DllImport("user32.dll",EntryPoint="SetWindowsHookExW",SetLastError=true)]private static extern IntPtr SetWindowsHookEx(int type,Callback callback,IntPtr module,uint thread);
    [DllImport("user32.dll")]private static extern IntPtr CallNextHookEx(IntPtr hook,int code,IntPtr w,IntPtr l);
    [DllImport("user32.dll")]private static extern bool UnhookWindowsHookEx(IntPtr hook);
    [DllImport("kernel32.dll")]private static extern uint GetCurrentThreadId();
    [DllImport("user32.dll")]private static extern uint GetWindowThreadProcessId(IntPtr window,out uint pid);
    [DllImport("user32.dll")]private static extern IntPtr GetAncestor(IntPtr window,uint flag);
    [DllImport("user32.dll")]private static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")]private static extern IntPtr GetActiveWindow();
    [DllImport("user32.dll")]private static extern IntPtr GetFocus();
}
