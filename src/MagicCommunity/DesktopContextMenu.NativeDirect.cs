using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;
namespace MagicCommunity;

public sealed partial class DesktopContextMenu
{
    private IntPtr directOwner,directPrevious;
    private NativeWindowProc? directCallback;
    private const uint NativeFirst=1,NativeLast=0x6fff;
    // Independent query lease: no Read, icon extraction, modern scan, canonical
    // verb enumeration or recursive command-path resolution before displaying it.
    public object OpenNativeDirect(string requestId,string[]? values=null,bool extended=false)
    {
        ValidateId(requestId);
        if(cancelled.Contains(requestId))return new{requestId,cancelled=true,nativeReady=false};
        var selection=values is {Length:>0}?ShellDesktop.ValidateSelection(values):[];
        BackgroundFailures.Clear();
        object Attempt(int source)
        {
            Dismiss();verbs.Clear();initialized.Clear();newItemSite=null;active=requestId;targets=selection;target=selection.FirstOrDefault();BackgroundSource=selection.Length==0?source:-1;
            PrepareStartPin(selection);
            var clock=System.Diagnostics.Stopwatch.StartNew();
            try
            {
                QueryStage="native-owner";
                directOwner=CreateWindowEx(0x80,"STATIC","Magic direct Windows menu",unchecked((int)0x80000000),-30000,-30000,1,1,IntPtr.Zero,IntPtr.Zero,IntPtr.Zero,IntPtr.Zero);
                if(directOwner==IntPtr.Zero)throw new Win32Exception();
                directCallback=(hwnd,msg,w,l)=>{
                    try{
                        if(msg is 0x117 or 0x2b or 0x2c or 0x120){
                            if(context is IContextMenu3 third&&third.HandleMenuMsg2(msg,w,l,out var value)==0)return value;
                            if(msg!=0x120&&context is IContextMenu2 second&&second.HandleMenuMsg(msg,w,l)==0)return IntPtr.Zero;
                        }
                    }catch(Exception error)when(error is not OutOfMemoryException){Trace?.Invoke("native-message-failed "+error.GetType().Name);}
                    return CallWindowProc(directPrevious,hwnd,msg,w,l);
                };
                directPrevious=SetWindowLongPtr(directOwner,-4,Marshal.GetFunctionPointerForDelegate(directCallback));
                if(directPrevious==IntPtr.Zero)throw new Win32Exception();
                QueryStage="native-bind";Trace?.Invoke("native-bind-start");
                context=selection.Length>0?(IContextMenu)ShellDesktop.ContextObjects(selection,typeof(IContextMenu).GUID,unowned:true,owner:directOwner):source==1?(IContextMenu)ShellDesktop.BackgroundContext(typeof(IContextMenu).GUID,directOwner):DesktopBackground(source);
                double bindMs=clock.Elapsed.TotalMilliseconds;
                popup=CreatePopupMenu();if(popup==IntPtr.Zero)throw new Win32Exception();
                QueryStage="native-query";Trace?.Invoke("native-query-start");
                uint flags=(selection.Length==1?0x10u:0u)|(extended?0x100u:0u);
                using(var budget=new ShellExplorerCommands.QueryCallBudget(1500))Marshal.ThrowExceptionForHR(context.QueryContextMenu(popup,0,NativeFirst,NativeLast,flags));
                int count=GetMenuItemCount(popup);if(count<=0)throw new InvalidOperationException("Windows 没有提供可显示的菜单，请在资源管理器中操作。");
                QueryStage="native-ready";Trace?.Invoke("native-query-ready");
                return new{requestId,cancelled=false,nativeReady=true,direct=true,rootCount=count,selectionCount=selection.Length,timings=new{bindMs,queryMs=clock.Elapsed.TotalMilliseconds-bindMs,totalMs=clock.Elapsed.TotalMilliseconds,backgroundSource=BackgroundSource}};
            }
            catch(Exception error){if(selection.Length==0)BackgroundFailures.Add(new(source,QueryStage,error.HResult,error.GetType().Name));Dismiss();throw;}
        }
        return selection.Length==0?TryBackgroundSources(Attempt):Attempt(0);
    }
    internal static uint NativeOrdinal(uint selected)
    {
        if(selected<NativeFirst||selected>NativeLast)throw new InvalidDataException("Windows 菜单命令超出本次范围。");
        return selected-NativeFirst;
    }
    private object TrackNativeDirect(string requestId,int x,int y)
    {
        ValidateId(requestId);
        if(active!=requestId||context is null||popup==IntPtr.Zero||directOwner==IntPtr.Zero||Math.Abs((long)x)>65536||Math.Abs((long)y)>65536)throw new InvalidDataException("Menu expired.");
        QueryStage="native-track";Trace?.Invoke("native-track-start");
        try{
            SetWindowPosDirect(directOwner,IntPtr.Zero,x,y,1,1,0x14);
            uint selected=TrackNativeMenu(directOwner,x,y);
            if(selected==0)return new{ok=true,cancelled=true,direct=true,createdPath=(string?)null};
            uint ordinal=NativeOrdinal(selected);
            // Only the chosen command may request its canonical name, after the
            // native menu has closed. Failure here never prevents invocation.
            string? verb=null;try{using var budget=new ShellExplorerCommands.QueryCallBudget(600);verb=Verb(selected);}catch(Exception error)when(error is not OutOfMemoryException){Trace?.Invoke("native-selected-verb-unavailable "+error.GetType().Name);}
            QueryStage="native-invoke";Trace?.Invoke("native-invoke-start");
            if(IsRecycleRoot&&string.Equals(verb,"empty",StringComparison.OrdinalIgnoreCase)){recycleEmpty();return new{ok=true,cancelled=false,direct=true,createdPath=(string?)null};}
            if(IsRecycleRoot&&string.Equals(verb,"rename",StringComparison.OrdinalIgnoreCase)){bool renamed=recycleRename();return new{ok=true,cancelled=!renamed,direct=true,createdPath=(string?)null};}
            if(verb=="properties"&&targets.Length>0){ShellProperties.Show(targets);return new{ok=true,cancelled=false,direct=true,createdPath=(string?)null};}
            if(targets.Length==0)try{newItemSite=ShellNewItemSite.Attach(context);}catch(COMException){}
            void InvokeOrdinal(){
                IntPtr memory=Marshal.AllocHGlobal(Marshal.SizeOf<NativeInvokeInfo>());
                try{
                    var info=new NativeInvokeInfo{Size=Marshal.SizeOf<NativeInvokeInfo>(),Mask=0x20004100,Window=directOwner,Verb=new IntPtr(ordinal),VerbW=new IntPtr(ordinal),Show=1,PointX=x,PointY=y};
                    Marshal.StructureToPtr(info,memory,false);Marshal.ThrowExceptionForHR(((INativeContextInvoke)context!).InvokeCommand(memory));
                }finally{Marshal.FreeHGlobal(memory);}
            }
            if(verb=="extract"&&targets.Length==1&&Path.GetExtension(targets[0]).Equals(".zip",StringComparison.OrdinalIgnoreCase))
                ShellProperties.RunWindowCommand(InvokeOrdinal,true,"Windows 未显示解压窗口，请在资源管理器中操作。");
            else if(!InvokeStartPin(verb,InvokeOrdinal))InvokeOrdinal();
            if(verb is "copy" or "cut" or "copyaspath")FlushClipboard();
            uint cutSequence=verb=="cut"?DesktopClipboard.Sequence:0;
            Trace?.Invoke("native-invoke-done");return new{ok=true,cancelled=false,direct=true,createdPath=CreatedPath,cutSequence,startPin=StartPin};
        }
        finally{Dismiss();ShellCommandLifetime.DrainZipTasks();}
    }
    private void ReleaseDirectOwner()
    {
        if(directOwner!=IntPtr.Zero){if(directPrevious!=IntPtr.Zero)SetWindowLongPtr(directOwner,-4,directPrevious);DestroyWindow(directOwner);directOwner=IntPtr.Zero;directPrevious=IntPtr.Zero;}
        GC.KeepAlive(directCallback);directCallback=null;
    }
    [StructLayout(LayoutKind.Sequential)]private struct NativeInvokeInfo
    {
        public int Size;public uint Mask;public IntPtr Window,Verb,Parameters,Directory;public int Show;public uint HotKey;public IntPtr Icon,Title,VerbW,ParametersW,DirectoryW,TitleW;public int PointX,PointY;
    }
    [ComImport,Guid("000214E4-0000-0000-C000-000000000046"),InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]private interface INativeContextInvoke
    {
        [PreserveSig]int QueryContextMenu(IntPtr menu,uint index,uint first,uint last,uint flags);
        [PreserveSig]int InvokeCommand(IntPtr info);
    }
    [DllImport("user32.dll",EntryPoint="SetWindowPos")]private static extern bool SetWindowPosDirect(IntPtr window,IntPtr after,int x,int y,int width,int height,uint flags);
}
