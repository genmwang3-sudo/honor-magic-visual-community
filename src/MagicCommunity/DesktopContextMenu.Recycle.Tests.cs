using System.IO;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;
namespace MagicCommunity;
public sealed partial class DesktopContextMenu
{
    // Explicit review runner only, on an inactive private desktop. Every command
    // provider here is owned; actual Recycle Bin queries live in the read-only probe.
    internal static void CheckRecycleMenu(string root,Action<string,bool> check)
    {
        void Expect(string name,bool ok)=>check(name,ok);
        void Reject(string name,Action action){bool refused=false;try{action();}catch(Exception error)when(error is InvalidDataException or ArgumentException or COMException or UnauthorizedAccessException){refused=true;}Expect(name,refused);}
        string[] names=["open","pintohome","empty","PinToStartScreen","link","rename","properties","OwnedThirdParty"];
        int queries=0,empties=0,renames=0;bool? full=true;
        DesktopContextMenu Lease(out OwnedRecycleProvider provider,out string id,bool disabled=false,string? selected=null){
            provider=new(names);id=Guid.NewGuid().ToString("N");
            var menu=new DesktopContextMenu(()=>{queries++;return full;},()=>empties++,()=>{renames++;return true;}){active=id,target=selected??ShellClipboardCommands.RecycleBinTarget,targets=[selected??ShellClipboardCommands.RecycleBinTarget],popup=CreatePopupMenu(),context=provider};
            for(int i=0;i<names.Length;i++)if(!RecycleAppendMenu(menu.popup,disabled?1u:0u,(nuint)(i+1),"Owned label "+i))throw new IOException("Owned menu creation failed.");
            menu.PrepareStartPin(menu.targets);
            return menu;
        }
        using(var menu=Lease(out _,out var id)){
            var all=menu.Children(id,[]);var compact=RecyclePrimary(all);
            Expect("all seven queried stock capabilities promoted",compact.Select(row=>row.Key).SequenceEqual(new[]{"rename","open","empty-bin","link","pintohome","pintostartscreen","properties"}));
            Expect("PinToStartScreen case keeps original verb and command ID",compact.Single(row=>row.Key=="pintostartscreen") is {Index:3,Verb:"PinToStartScreen"});
            Expect("unknown provider remains in More without invented key",all.Any(row=>row.Verb=="OwnedThirdParty")&&!compact.Any(row=>row.Verb=="OwnedThirdParty"));
            Expect("single Recycle Bin rename is enabled",all.Single(row=>row.Key=="rename").Disabled==false);
        }
        foreach(int command in new[]{0,1,3,4,6,7}){
            using var menu=Lease(out var provider,out var id);menu.Invoke(id,[command]);
            Expect("only offered Shell ordinal dispatched "+names[command],provider.Invoked.SequenceEqual(new[]{command}));
        }
        using(var menu=Lease(out var provider,out var id)){menu.Invoke(id,[5]);Expect("Recycle rename routes to namespace adapter, not Explorer inline verb",renames==1&&provider.Invoked.Count==0);}
        using(var menu=Lease(out var provider,out var id)){menu.Invoke(id,[2]);Expect("Recycle empty routes to protected independent adapter",empties==1&&provider.Invoked.Count==0);}
        using(var menu=Lease(out var provider,out var id)){
            full=true;Expect("full bin offers empty",!menu.Children(id,[]).Single(row=>row.Key=="empty-bin").Disabled);
            full=false;menu.Invoke(id,[2]);Expect("fresh empty-bin state prevents stale click",empties==1&&provider.Invoked.Count==0);
        }
        full=null;using(var menu=Lease(out _,out var id)){Expect("unknown state retains Shell canInvoke",!menu.Children(id,[]).Single(row=>row.Key=="empty-bin").Disabled);}
        full=null;using(var menu=Lease(out var provider,out var id,true)){menu.Invoke(id,[2]);Expect("unknown empty state retains Shell disabled gate",empties==1&&provider.Invoked.Count==0);}
        full=true;
        foreach(int command in Enumerable.Range(0,7).Where(value=>value!=2)){
            using var menu=Lease(out var provider,out var id,true);Reject("Shell disabled gate "+names[command],()=>menu.Invoke(id,[command]));Expect("disabled command has no side effect "+names[command],provider.Invoked.Count==0);
        }
        using(var menu=Lease(out var provider,out var id)){
            Reject("stale menu identity rejected",()=>menu.Invoke(Guid.NewGuid().ToString("N"),[5]));
            Reject("empty command path rejected",()=>menu.Invoke(id,[]));Reject("out of bounds command rejected",()=>menu.Invoke(id,[99]));
            menu.Dismiss(id);Reject("dismissed lease cannot rename",()=>menu.Invoke(id,[5]));Expect("stale paths invoke nothing",provider.Invoked.Count==0&&renames==1);
        }
        using(var menu=Lease(out _,out var id,selected:"::{20D04FE0-3AEA-1069-A2D8-08002B30309D}")){
            Expect("other virtual namespace rename remains blocked",menu.Children(id,[]).Single(row=>row.Key=="rename").Disabled);
            Reject("other namespace cannot reach rename adapter",()=>menu.Invoke(id,[5]));
        }
        using(var menu=Lease(out _,out var id)){menu.targets=[ShellClipboardCommands.RecycleBinTarget,"::{20D04FE0-3AEA-1069-A2D8-08002B30309D}"];Expect("multi selection keeps rename restriction",menu.Children(id,[]).Single(row=>row.Key=="rename").Disabled);}
        int confirmations=0;
        RecycleBinCommand.EmptyIfNeeded(()=>false,()=>{confirmations++;return 0;});Expect("already empty skips confirmation",confirmations==0);
        RecycleBinCommand.EmptyIfNeeded(()=>true,()=>{confirmations++;return unchecked((int)0x800704c7);});Expect("confirmation cancel is success",confirmations==1);
        var states=new Queue<bool?>([true,false]);RecycleBinCommand.EmptyIfNeeded(()=>states.Dequeue(),()=>unchecked((int)0x8000ffff));Expect("other client emptied E_UNEXPECTED is rechecked",states.Count==0);
        Reject("E_UNEXPECTED with contents is still error",()=>RecycleBinCommand.EmptyIfNeeded(()=>true,()=>unchecked((int)0x8000ffff)));
        Reject("unverified E_UNEXPECTED is still error",()=>RecycleBinCommand.EmptyIfNeeded(()=>null,()=>unchecked((int)0x8000ffff)));
        Reject("access failure is still error",()=>RecycleBinCommand.EmptyIfNeeded(()=>true,()=>unchecked((int)0x80070005)));
        CheckRecycleDialog(root,Expect);
        CheckRecycleDockScope(root,Expect,Reject);
        string owned=Path.Combine(root,"owned-shell-rename");Directory.CreateDirectory(owned);string source=Path.Combine(owned,"before");Directory.CreateDirectory(source);
        var rename=typeof(ShellDesktop).GetMethod("RenameShellItem",BindingFlags.Static|BindingFlags.NonPublic)!;
        rename.Invoke(null,[source,null,IntPtr.Zero]);rename.Invoke(null,[source,"after",IntPtr.Zero]);
        Expect("real SetNameOf verified only on owned filesystem fixture",!Directory.Exists(source)&&Directory.Exists(Path.Combine(owned,"after")));
        Expect("all dynamic state reads use owned adapter",queries>0);
    }
    private sealed class OwnedRecycleProvider(string[] verbs):IContextMenu
    {
        internal readonly List<int> Invoked=[];
        public int QueryContextMenu(IntPtr menu,uint index,uint first,uint last,uint flags)=>0;
        public int InvokeCommand(ref InvokeInfo info){Invoked.Add(info.Verb.ToInt32());return 0;}
        public int GetCommandString(UIntPtr id,uint flags,IntPtr reserved,IntPtr text,uint size){
            int index=checked((int)id.ToUInt64());if(index<0||index>=verbs.Length||flags!=4)return unchecked((int)0x80004001);
            char[] value=(verbs[index]+"\0").ToCharArray();if(value.Length>size)return unchecked((int)0x80070057);Marshal.Copy(value,0,text,value.Length);return 0;
        }
    }
    [DllImport("user32.dll",EntryPoint="AppendMenuW",CharSet=CharSet.Unicode)]private static extern bool RecycleAppendMenu(IntPtr menu,uint flags,nuint id,string text);
    private static void CheckRecycleDialog(string root,Action<string,bool> check)
    {
        check("matches transient worker without WPF Application",Application.Current is null);int writes=0;
        void Run(string label,Action<RecycleBinRename> action,Action<string,IntPtr>? save=null){
            var editor=new RecycleBinRename(()=>"Owned recycle name",save??((_,_)=>writes++));editor.Window.AppearanceRoot=root;
            Exception? failure=null;editor.Window.Loaded+=(_,_)=>editor.Window.Dispatcher.BeginInvoke(DispatcherPriority.ApplicationIdle,new Action(()=>{try{action(editor);}catch(Exception error){failure=error;editor.Window.Close();}}));
            editor.Window.ShowDialog();if(failure is not null)throw failure;check(label+" closes owned editor",!editor.Window.IsVisible);
        }
        Run("cancel changed edit",e=>{e.Input.Text="changed";e.Window.Close();});check("close does not save",writes==0);
        Run("focus loss",e=>{e.Input.Text="changed";((StackPanel)((StackPanel)e.Window.Content).Children[3]).Children[0].Focus();check("focus loss does not save",writes==0);e.Window.Close();});
        Run("unchanged save",e=>e.Submit());check("unchanged name skips Shell write",writes==0);
        Run("invalid name",e=>{e.Input.Text="bad/name";check("invalid submit stays open",!e.Submit()&&e.Window.IsVisible&&!e.Input.IsReadOnly&&e.Error.Text.Length>0);e.Window.Close();});check("invalid input never saves",writes==0);
        Run("explicit save",e=>{e.Input.Text="Changed name";check("save succeeds",e.Submit());});check("explicit save writes once",writes==1);
        Run("Shell failure",e=>{e.Input.Text="changed";check("Shell failure stays editable",!e.Submit()&&e.Window.IsVisible&&!e.Input.IsReadOnly&&e.Error.Text.Length>0);e.Window.Close();},(_,_)=>throw new COMException("owned failure",unchecked((int)0x80070005)));
        RecycleBinRename? current=null;
        Run("reentrant save",e=>{current=e;e.Input.Text="changed";e.Submit();},(_,_)=>{writes++;check("reentrant submit is coalesced",current is not null&&!current.Submit());check("owned prompt is local, never Topmost",current is not null&&!current.Window.Topmost);});
        check("second explicit save writes once",writes==2);
    }
    private static void CheckRecycleDockScope(string root,Action<string,bool> check,Action<string,Action> reject)
    {
        var controller=new AppController(Path.Combine(root,"controller"));
        var screen=new Display("owned-board","Owned","DISPLAY-owned",-2000,-400,2000,1200,false){Dpi=144};
        typeof(AppController).GetProperty("Screens")!.SetValue(controller,new List<Display>{screen});
        var bridge=(DesktopBridge)RuntimeHelpers.GetUninitializedObject(typeof(DesktopBridge));
        void Set(string field,object value)=>typeof(DesktopBridge).GetField(field,BindingFlags.NonPublic|BindingFlags.Instance)!.SetValue(bridge,value);
        Set("controller",controller);Set("compositionRenderer",true);Set("nativeShellGeometry",JsonSerializer.SerializeToElement(new{monitors=new[]{new{id="DISPLAY-owned",dock=true}},dock=new{left=Array.Empty<object>(),center=new[]{new{nativeModule="magic.recycle",key="recycle-key"}},right=Array.Empty<object>()}}));
        var select=typeof(DesktopBridge).GetMethod("ContextMenuSelection",BindingFlags.NonPublic|BindingFlags.Instance)!;
        string[]? Call(string route,object data){try{return (string[]?)select.Invoke(bridge,[route,JsonSerializer.SerializeToElement(data)]);}catch(TargetInvocationException e){throw e.InnerException!;}}
        object Body(string key="recycle-key",string monitor="DISPLAY-owned",string board="owned-board")=>new{monitorId=board,recycleMonitor=monitor,recycleDockKey=key};
        foreach(string route in new[]{"/desktop-context-open","/desktop-context-prefetch","/desktop-context-native-open","/desktop-context-locate"})check(route+" pins canonical identity",Call(route,Body())!.SequenceEqual(new[]{ShellClipboardCommands.RecycleBinTarget}));
        check("invoke uses existing authenticated lease without rebinding",Call("/desktop-context-invoke",Body()) is null);
        reject("wrong current module rejected",()=>Call("/desktop-context-open",Body("other")));
        reject("wrong device rejected",()=>Call("/desktop-context-open",Body(monitor:"other")));
        reject("wrong board rejected",()=>Call("/desktop-context-open",Body(board:"other")));
        reject("client file selection cannot override recycle identity",()=>Call("/desktop-context-open",new{monitorId="owned-board",recycleMonitor="DISPLAY-owned",recycleDockKey="recycle-key",itemId="forged"}));
        reject("folder scope cannot override recycle identity",()=>Call("/desktop-context-open",new{monitorId="owned-board",recycleMonitor="DISPLAY-owned",recycleDockKey="recycle-key",folder="forged"}));
        Set("compositionRenderer",false);reject("old web adapter cannot use Dock scope",()=>Call("/desktop-context-open",Body()));
    }
}
