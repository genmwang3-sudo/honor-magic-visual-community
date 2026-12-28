using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Interop;
using System.Windows.Threading;

namespace MagicCommunity;

// Only the private-desktop runner calls this observer. It records pre/post
// native messages from HWND creation, including transient geometry and Z order.
internal static class NativeHandoffFirstShowTests
{
    internal static void Run(string fixture, Action<string,bool> check)
    {
        string root=Path.Combine(fixture,"first-show");Directory.CreateDirectory(root);
        check("first-show runner uses the product PerMonitorV2 DPI context",AreDpiAwarenessContextsEqual(GetThreadDpiAwarenessContext(),new(-4)));
        var summaries=new List<object>();bool legacy=Environment.GetEnvironmentVariable("MAGIC_HANDOFF_FIRSTSHOW_BASELINE")=="1";
        foreach(bool raised in new[]{false,true})foreach(int x in new[]{160,-1800}) {
            string name=$"{(raised?"raised":"normal")}-{x}";
            string path=Path.Combine(root,name);Directory.CreateDirectory(path);
            using var origin=new HwndSource(new HwndSourceParameters("Owned card launch surface",800,600){
                WindowStyle=unchecked((int)0x90000000),ExtendedWindowStyle=0x08000080,PositionX=x,PositionY=160});
            origin.RootVisual=new System.Windows.Media.DrawingVisual();
            check(name+" origin is a visible card surface",SetWindowPos(origin.Handle,IntPtr.Zero,x,160,800,600,0x0010|0x0040)&&IsWindowVisible(origin.Handle));
            using var trace=new Trace(origin.Handle,path);
            NativeHandoffInputHost? host=null;int raiseAttempts=0;bool raiseSuccess=true;
            var controller=new AppController(path);var board=controller.State.Boards.First();
            var card=new DesktopCard{Type="system.handoff",Columns=4,Rows=2};
            card.Settings=NativeHandoffStorage.Write(JsonSerializer.SerializeToElement(new{}),[new("text","初次显示 English")],path,card.Id);
            board.Cards=[card];board.Grid??=new();board.Grid.Placements[DesktopCards.Key(card)]=new(0,0,4,2);
            string placements=JsonSerializer.Serialize(board.Grid.Placements);
            using var service=new NativeHandoffCards(controller,()=>{
                if(raised&&trace.Phase=="first open"&&host is {Visible:false}){++raiseAttempts;raiseSuccess&=SetWindowPos(origin.Handle,IntPtr.Zero,0,0,0,0,0x0010|0x0001|0x0002);trace.Sample("card raised before show");}
            },null,(source,directory)=> {
                var value=new NativeHandoffInputHost(source,directory);
                host=value;trace.Handle=value.Handle;
                value.Window.Loaded+=(_,_)=>trace.Sample("Loaded");
                value.Window.ContentRendered+=(_,_)=>trace.Sample("ContentRendered");
                trace.Sample("factory returns hidden HWND");return value;
            });
            trace.Phase="first open";Pump(service.Show(board.Id,card.Id,new(origin.Handle)));Settle();
            trace.Sample("first open settled");
            if(raised)check(name+" promoted the live card before first show",raiseAttempts>0&&raiseSuccess);
            var first=trace.Visible.FirstOrDefault();var end=Bounds(host!.Handle);
            check(name+" observes native first show",first is not null);
            check(name+" independent editor remains non-topmost and unowned",!Topmost(host.Handle)&&GetWindow(host.Handle,4)==IntPtr.Zero&&host.Window.Owner is null);
            check(name+" leaves the desktop card in place",placements==JsonSerializer.Serialize(board.Grid.Placements));
            check(name+(legacy?" reproduces initialized default geometry":" completes initialization at its first shown geometry"),legacy?trace.Initialized?.Bounds!=end:trace.Initialized?.Bounds==end);
            check(name+" first visible position stays stable",trace.Visible.Where(v=>v.Phase=="first open").All(v=>v.Bounds==end&&v.AboveOrigin&&!v.Topmost&&v.Owner==0));
            check(name+" hidden creation never activates the editor",trace.NoEarlyActivation);
            summaries.Add(new{name,legacy,first,end,initialized=trace.Initialized,visibleCoordinates=trace.Visible.Where(v=>v.Phase=="first open").Select(v=>v.Bounds).Distinct().ToArray(),behindOrigin=trace.Visible.Count(v=>!v.AboveOrigin)});
            trace.Phase="visible reuse";var before=Bounds(host.Handle);Pump(service.Show(board.Id,card.Id,new(origin.Handle)));Settle();
            check(name+" visible reuse keeps one editor and geometry",ReferenceEquals(host.Window,Application.Current.Windows.OfType<NativeHandoffEditorWindow>().Single())&&before==Bounds(host.Handle));
            trace.Phase="hide and show";host.Window.Hide();Pump(service.Show(board.Id,card.Id,new(origin.Handle)));Settle();
            trace.Sample("hidden reuse settled");
            check(name+(legacy?" reproduces hidden reuse staying hidden":" restores a hidden editor from the same card"),host.Visible!=legacy);
            if(!host.Visible)host.Show(new(origin.Handle));Settle();
            trace.Phase="minimized reuse";host.Window.WindowState=WindowState.Minimized;Settle();Pump(service.Show(board.Id,card.Id,new(origin.Handle)));Settle();
            trace.Sample("minimized reuse settled");
            if(!legacy)check(name+" restores minimized editor with native keyboard focus",host.Window.WindowState==WindowState.Normal&&((RichTextBox)host.Root.Children[0]).IsKeyboardFocused);
            host.Window.WindowState=WindowState.Normal;host.Window.WindowState=WindowState.Maximized;Settle();host.Window.WindowState=WindowState.Minimized;Settle();Pump(service.Show(board.Id,card.Id,new(origin.Handle)));Settle();
            trace.Sample("maximized reuse settled");
            if(!legacy)check(name+" restores maximized size after minimizing",host.Window.WindowState==WindowState.Maximized);
            host.Window.WindowState=WindowState.Normal;Settle();
            var blocker=new CommunityWindow{Title="Owned later application",ShowInTaskbar=false,Left=50,Top=50,Width=200,Height=200};
            try{blocker.Show();blocker.Activate();Settle();check(name+" yields activation to another ordinary application",GetActiveWindow()==new WindowInteropHelper(blocker).Handle&&!host.Window.IsActive&&!Topmost(host.Handle));}
            finally{blocker.Close();Settle();}
            trace.Phase="replace launch origin";
            origin.Dispose();check(name+" survives destruction of its unowned launch origin",host.Alive&&host.Visible);
            using(var replacement=new HwndSource(new HwndSourceParameters("Owned replacement card",800,600){WindowStyle=unchecked((int)0x90000000),PositionX=x+1200,PositionY=220})){
                host.Window.Hide();Pump(service.Show(board.Id,card.Id,new(replacement.Handle)));Settle();
                check(name+(legacy?" reproduces hidden reuse ignoring a new origin":" shows the existing editor using the current origin"),legacy?!host.Visible:host.Visible&&host.Placement.Window==replacement.Handle);
                check(name+" never attaches editor ownership to the replacement card",GetWindow(host.Handle,4)==IntPtr.Zero&&host.Window.Owner is null);
            }
            trace.Phase="close";host.Window.WindowState=WindowState.Normal;host.TryClose();Settle();
        }
        File.WriteAllText(Path.Combine(root,"summary.json"),JsonSerializer.Serialize(new{cases=summaries,legacy,scope="Actual WPF factory/Show/focus on private unswitched desktop; own origins, no pointer or clipboard change"},new JsonSerializerOptions{WriteIndented=true}));
    }
    private static void Pump(Task task) {
        while(!task.IsCompleted){var frame=new DispatcherFrame();Dispatcher.CurrentDispatcher.BeginInvoke(DispatcherPriority.Background,()=>frame.Continue=false);Dispatcher.PushFrame(frame);}
        task.GetAwaiter().GetResult();
    }
    private static void Settle()=>Dispatcher.CurrentDispatcher.Invoke(()=>{},DispatcherPriority.ContextIdle);
    private sealed record Rect(int Left,int Top,int Right,int Bottom);
    private static Rect Bounds(IntPtr window){GetWindowRect(window,out var r);return new(r.Left,r.Top,r.Right,r.Bottom);}
    private static bool Topmost(IntPtr window)=>(GetWindowLongPtr(window,-20).ToInt64()&8)!=0;
    private sealed record Observation(string Phase,string Site,double Ms,long Hwnd,uint Message,bool Visible,Rect Bounds,bool AboveOrigin,bool Topmost,long Owner,long Active,long Focus,int? X,int? Y,uint? Flags,long? After);
    private sealed class Trace : IDisposable {
        private readonly Callback before,after;private readonly IntPtr beforeHook,afterHook,origin;private readonly string path;
        private readonly Stopwatch clock=Stopwatch.StartNew();private readonly List<Observation> all=[];
        internal IntPtr Handle;internal string Phase="create";
        internal Observation? Initialized=>all.FirstOrDefault(o=>o.Hwnd==Handle.ToInt64()&&o.Site=="factory returns hidden HWND");
        internal bool NoEarlyActivation=>Initialized is {} ready&&!all.Any(o=>o.Hwnd==Handle.ToInt64()&&o.Ms<=ready.Ms&&(o.Message==7||o.Message==6&&o.Active==o.Hwnd));
        internal IEnumerable<Observation> Visible=>all.Where(o=>o.Hwnd==Handle.ToInt64()&&o.Visible&&o.Site!="before");
        internal Trace(IntPtr origin,string path){
            this.origin=origin;this.path=path;before=(c,w,l)=>Observe(c,w,l,false);after=(c,w,l)=>Observe(c,w,l,true);
            beforeHook=SetWindowsHookEx(4,before,IntPtr.Zero,GetCurrentThreadId());afterHook=SetWindowsHookEx(12,after,IntPtr.Zero,GetCurrentThreadId());
            if(beforeHook==IntPtr.Zero||afterHook==IntPtr.Zero)throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());
        }
        private IntPtr Observe(int code,IntPtr w,IntPtr l,bool post) {
            if(code>=0){
                var p=post?Marshal.PtrToStructure<Returned>(l).Call:Marshal.PtrToStructure<Call>(l);
                if(p.Message is 0x81 or 0x1 or 0x18 or 0x46 or 0x47 or 0x6 or 0x7 or 0xf) {
                    GetWindowThreadProcessId(p.Window,out uint pid);
                    if(pid==(uint)Environment.ProcessId){Position? pos=p.Message is 0x46 or 0x47&&p.L!=IntPtr.Zero?Marshal.PtrToStructure<Position>(p.L):null;Add(p.Window,p.Message,post?"after":"before",pos);}
                }
            }
            return CallNextHookEx(IntPtr.Zero,code,w,l);
        }
        private void Add(IntPtr h,uint message,string site,Position? pos=null) {
            bool above=false;for(var next=GetWindow(origin,3);next!=IntPtr.Zero;next=GetWindow(next,3)){if(next==h){above=true;break;}}
            all.Add(new(Phase,site,clock.Elapsed.TotalMilliseconds,h.ToInt64(),message,IsWindowVisible(h),Bounds(h),above,Topmost(h),GetWindow(h,4).ToInt64(),GetActiveWindow().ToInt64(),GetFocus().ToInt64(),pos?.X,pos?.Y,pos?.Flags,pos?.After.ToInt64()));
        }
        internal void Sample(string site)=>Add(Handle,0,site);
        public void Dispose(){UnhookWindowsHookEx(beforeHook);UnhookWindowsHookEx(afterHook);File.WriteAllText(Path.Combine(path,"show-trace.json"),JsonSerializer.Serialize(all.Where(o=>o.Hwnd==Handle.ToInt64()),new JsonSerializerOptions{WriteIndented=true}));GC.KeepAlive(before);GC.KeepAlive(after);}
    }
    private delegate IntPtr Callback(int code,IntPtr w,IntPtr l);
    [StructLayout(LayoutKind.Sequential)]private struct NativeRect{public int Left,Top,Right,Bottom;}
    [StructLayout(LayoutKind.Sequential)]private struct Position{public IntPtr Window,After;public int X,Y,Width,Height;public uint Flags;}
    [StructLayout(LayoutKind.Sequential)]private struct Call{public IntPtr L,W;public uint Message;public IntPtr Window;}
    [StructLayout(LayoutKind.Sequential)]private struct Returned{public IntPtr Result,L,W;public uint Message;public IntPtr Window;internal Call Call=>new(){L=L,W=W,Message=Message,Window=Window};}
    [DllImport("user32.dll",EntryPoint="SetWindowsHookExW",SetLastError=true)]private static extern IntPtr SetWindowsHookEx(int type,Callback callback,IntPtr module,uint thread);
    [DllImport("user32.dll")]private static extern bool UnhookWindowsHookEx(IntPtr hook);
    [DllImport("user32.dll")]private static extern IntPtr CallNextHookEx(IntPtr hook,int code,IntPtr w,IntPtr l);
    [DllImport("kernel32.dll")]private static extern uint GetCurrentThreadId();
    [DllImport("user32.dll")]private static extern uint GetWindowThreadProcessId(IntPtr window,out uint pid);
    [DllImport("user32.dll")]private static extern IntPtr GetWindow(IntPtr window,uint command);
    [DllImport("user32.dll")]private static extern bool IsWindowVisible(IntPtr window);
    [DllImport("user32.dll")]private static extern bool GetWindowRect(IntPtr window,out NativeRect rectangle);
    [DllImport("user32.dll",EntryPoint="GetWindowLongPtrW")]private static extern IntPtr GetWindowLongPtr(IntPtr window,int index);
    [DllImport("user32.dll")]private static extern bool SetWindowPos(IntPtr window,IntPtr after,int x,int y,int width,int height,uint flags);
    [DllImport("user32.dll")]private static extern IntPtr GetActiveWindow();
    [DllImport("user32.dll")]private static extern IntPtr GetFocus();
    [DllImport("user32.dll")]private static extern IntPtr GetThreadDpiAwarenessContext();
    [DllImport("user32.dll")]private static extern bool AreDpiAwarenessContextsEqual(IntPtr left,IntPtr right);
}
