using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace MagicCommunity;

public sealed partial class DesktopMenuHost
{
    // Explicit CLI fixture only. Never called by the desktop or the menu worker.
    internal static object CheckOwnedDeletion(string checkout,string fixture,string renderer)
    {
        checkout=Path.GetFullPath(checkout);fixture=Path.GetFullPath(fixture);renderer=Path.GetFullPath(renderer);
        string scope=Path.Combine(checkout,"artifacts","ui-v078-shift-delete")+Path.DirectorySeparatorChar;
        if(!File.Exists(Path.Combine(checkout,".git"))||!fixture.StartsWith(scope,StringComparison.OrdinalIgnoreCase)||Directory.Exists(fixture)||
           !renderer.StartsWith(Path.Combine(checkout,"artifacts")+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase)||!File.Exists(renderer))throw new InvalidOperationException("Use a fresh UI-owned deletion fixture and isolated renderer.");
        string desktop=DeleteFixtureDesktop(GetThreadDesktop(GetCurrentThreadId()));
        if(desktop==DeleteFixtureInputDesktop())throw new InvalidOperationException("Deletion checks require an inactive private desktop.");
        var checks=new List<object>();var dialogs=new List<object>();bool pass=false;string? error=null;string prefix="magic-shiftdelete-"+Guid.NewGuid().ToString("N")+"-";
        Directory.CreateDirectory(fixture);File.WriteAllText(Path.Combine(fixture,"owned-marker.txt"),prefix);
        void Check(string name,bool ok){checks.Add(new{name,pass=ok});File.AppendAllText(Path.Combine(fixture,"progress.jsonl"),JsonSerializer.Serialize(new{name,pass=ok})+"\n");if(!ok)throw new InvalidOperationException(name);}
        var owned=new Dictionary<string,FileIdentity>(StringComparer.OrdinalIgnoreCase);
        string OwnFile(string name){string path=Path.Combine(fixture,prefix+name);File.WriteAllText(path,"Owned deletion fixture "+name);owned.Add(path,ManagedDesktopFiles.NativeIdentity(path));return path;}
        string OwnFolder(string name){string path=Path.Combine(fixture,prefix+name);Directory.CreateDirectory(path);File.WriteAllText(Path.Combine(path,"nested.txt"),"Owned nested data");owned.Add(path,ManagedDesktopFiles.NativeIdentity(path));return path;}
        string OwnLink(string name,string target){string path=Path.Combine(fixture,prefix+name+".lnk");dynamic shell=Activator.CreateInstance(Type.GetTypeFromProgID("WScript.Shell")!)!;object? link=null;try{link=shell.CreateShortcut(path);((dynamic)link!).TargetPath=target;((dynamic)link!).Save();}finally{if(link is not null)Marshal.ReleaseComObject(link);Marshal.ReleaseComObject(shell);}owned.Add(path,ManagedDesktopFiles.NativeIdentity(path));return path;}
        void AssertOwned(IEnumerable<string> paths){
            foreach(string path in paths){string full=Path.GetFullPath(path);Check("fixture allowlist: "+Path.GetFileName(full),full.StartsWith(fixture+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase)&&owned.TryGetValue(full,out var identity)&&identity==ManagedDesktopFiles.NativeIdentity(full));
                for(string? parent=full;parent is not null;parent=Path.GetDirectoryName(parent)){Check("no reparse escape: "+Path.GetFileName(parent),(File.GetAttributes(parent)&FileAttributes.ReparsePoint)==0);if(StringComparer.OrdinalIgnoreCase.Equals(parent,checkout))break;}}
        }
        try{
            string kept=OwnFile("shortcut-target.txt");
            var cases=new Dictionary<string,string[]>(StringComparer.Ordinal){
                ["file-delete"]=[OwnFile("normal.txt")],["file-shift"]=[OwnFile("permanent.txt")],
                ["multi-delete"]=[OwnFile("normal-a.txt"),OwnFile("normal-b.txt")],
                ["multi-shift"]=[OwnFile("permanent-a.txt"),OwnFile("permanent-b.txt")],
                ["directory-shift"]=[OwnFolder("directory")],["shortcut-shift"]=[OwnLink("shortcut",kept)],
                ["file-shift-no"]=[OwnFile("no.txt")],["file-shift-escape"]=[OwnFile("escape.txt")],
                ["multi-shift-no"]=[OwnFile("no-a.txt"),OwnFile("no-b.txt")],
                ["multi-shift-escape"]=[OwnFile("escape-a.txt"),OwnFile("escape-b.txt")],
                ["files-folders-links-shift"]=[OwnFile("mixed-file.txt"),OwnFolder("mixed-directory"),OwnLink("mixed-link",kept)]
            };
            string native=Path.Combine(fixture,"native");Directory.CreateDirectory(native);var replay=new JsonObject();
            foreach(var pair in cases){
                AssertOwned(pair.Value);using var menu=new DesktopContextMenu();var open=JsonSerializer.SerializeToElement(menu.Open(Guid.NewGuid().ToString("N"),itemTargets:pair.Value,includeIcons:false),Wire);
                var deletion=open.GetProperty("compact").EnumerateArray().Single(row=>row.TryGetProperty("key",out var key)&&key.GetString()=="delete"&&!row.GetProperty("disabled").GetBoolean());
                Check(pair.Key+" has an actual canonical Shell delete command",deletion.GetProperty("verb").GetString()=="delete");replay[pair.Key]=JsonNode.Parse(deletion.GetRawText());
            }
            File.WriteAllText(Path.Combine(native,"delete-menu-replies.json"),replay.ToJsonString());
            var start=new ProcessStartInfo(renderer){UseShellExecute=false,CreateNoWindow=true};start.ArgumentList.Add("--mixed-selection-checks");start.ArgumentList.Add(native);
            using(var process=Process.Start(start)??throw new InvalidOperationException("Owned native replay did not start.")){if(!process.WaitForExit(30000)){process.Kill();throw new TimeoutException("Owned native replay timed out.");}Check("actual native key/request replay passes",process.ExitCode==0);}
            using var packetDocument=JsonDocument.Parse(File.ReadAllText(Path.Combine(native,"delete-keys.json")));
            var packets=packetDocument.RootElement.GetProperty("packets").EnumerateArray().ToDictionary(row=>row.GetProperty("name").GetString()!,row=>row.GetProperty("request").Clone(),StringComparer.Ordinal);
            var recycled=new HashSet<string>(StringComparer.OrdinalIgnoreCase);var permanentNames=new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach(var pair in cases){
                var request=packets[pair.Key];bool permanent=request.GetProperty("permanentDelete").GetBoolean(),cancel=pair.Key.EndsWith("-no",StringComparison.Ordinal)||pair.Key.EndsWith("-escape",StringComparison.Ordinal);
                Check(pair.Key+" preserves the whole native selection",request.GetProperty("keys").GetArrayLength()==pair.Value.Length);
                string id=request.GetProperty("requestId").GetString()!;using var host=new DesktopMenuHost(fixture,reuseQueries:false);
                var openBody=JsonSerializer.SerializeToElement(new{monitorId="owned-delete",requestId=id});
                var live=JsonSerializer.SerializeToElement(host.Route("/desktop-context-open",openBody,CancellationToken.None,targets:pair.Value).GetAwaiter().GetResult(),Wire);
                var row=live.GetProperty("compact").EnumerateArray().Single(r=>r.TryGetProperty("key",out var key)&&key.GetString()=="delete");
                Check(pair.Key+" raw native path matches this fresh Shell lease",request.GetProperty("path").GetArrayLength()==1&&request.GetProperty("path")[0].GetInt32()==row.GetProperty("index").GetInt32()&&!row.GetProperty("disabled").GetBoolean());
                var invokeBody=JsonSerializer.SerializeToElement(CompositionDesktopRuntime.ContextInvocation("owned-delete",id,request),Wire);
                Check(pair.Key+" production runtime forwarding retains intent",invokeBody.GetProperty("permanentDelete").GetBoolean()==permanent);
                AssertOwned(pair.Value);Process worker=host.worker?.Child??throw new InvalidOperationException("Owned Shell worker missing");int workerId=worker.Id;
                using var responder=new DeleteFixtureResponder(worker,permanent?(pair.Key.EndsWith("-escape",StringComparison.Ordinal)?"escape":cancel?"n":"y"):null);
                bool cancelled=false;try{host.Route("/desktop-context-invoke",invokeBody,CancellationToken.None).GetAwaiter().GetResult();}catch(OperationCanceledException){cancelled=true;}
                responder.Finish();dialogs.Add(new{name=pair.Key,worker=workerId,permanent,responder.Dialogs,responder.Response,responder.Error});
                Check(pair.Key+" confirmation is native and keyboard response completed",permanent?responder.Dialogs==1&&responder.Error is null:responder.Dialogs==0&&responder.Error is null);
                Check(pair.Key+" cancellation result matches the user's answer",cancelled==cancel);
                Check(pair.Key+" source state matches the native answer",pair.Value.All(path=>(File.Exists(path)||Directory.Exists(path))==cancel));
                if(cancel)AssertOwned(pair.Value);else foreach(string path in pair.Value)(permanent?permanentNames:recycled).Add(Path.GetFileName(path));
                Check(pair.Key+" shortcut targets remain unchanged",File.Exists(kept)&&File.ReadAllText(kept)=="Owned deletion fixture shortcut-target.txt");
            }
            var bin=DeleteFixtureRecycleNames(prefix);
            bool InBin(string name)=>bin.Contains(name)||bin.Contains(Path.GetFileNameWithoutExtension(name));
            Check("normal Delete fixtures are in Recycle Bin",recycled.All(InBin));Check("affirmed Shift+Delete fixtures are absent from Recycle Bin",permanentNames.All(name=>!InBin(name)));
            uint flags=ShellFileMove.DeleteOperationFlags([],true);Check("permanent flags retain the native nuke warning only",flags==0x4000);Check("ordinary flags retain undo and recycle",(ShellFileMove.DeleteOperationFlags([kept],false)&0x20080040)==0x20080040);
            var bad=JsonNode.Parse(packets["file-shift"].GetRawText())!.AsObject();bad["keys"]=new JsonArray("item:0","card:other");bool rejected=false;try{CompositionDesktopRuntime.ContextInvocation("owned-delete",Guid.NewGuid().ToString("N"),JsonSerializer.SerializeToElement(bad));}catch(InvalidDataException){rejected=true;}Check("mixed card/file intent is rejected before Shell",rejected);
            rejected=false;try{ShellFileMove.DeleteMany([kept,Path.Combine(fixture,"missing.txt")],true);}catch(LayoutEditException){rejected=true;}Check("missing batch member rejects before any deletion",rejected&&File.Exists(kept));
            rejected=false;try{ShellFileMove.DeleteMany([ShellClipboardCommands.RecycleBinTarget],true);}catch(LayoutEditException){rejected=true;}Check("system namespace cannot become permanent file deletion",rejected);
            // Exercise the actual runtime selection extraction and invoke
            // forwarding. These requests never enter a Shell worker.
            foreach(int count in new[]{100,101,ShellDesktop.MaximumSelection,ShellDesktop.MaximumSelection+1})foreach(bool permanent in new[]{false,true}){
                var boundary=JsonNode.Parse(packets["file-shift"].GetRawText())!.AsObject();var keys=new JsonArray();for(int i=0;i<count;i++)keys.Add("item:owned-"+i);boundary["keys"]=keys;boundary["permanentDelete"]=permanent;
                var raw=JsonSerializer.SerializeToElement(boundary);bool accepted=false;int forwarded=0;
                try{var ids=CompositionDesktopRuntime.ContextItemIds(raw);var body=JsonSerializer.SerializeToElement(CompositionDesktopRuntime.ContextInvocation("owned-delete",raw.GetProperty("requestId").GetString()!,raw),Wire);forwarded=ids.Length;accepted=body.GetProperty("permanentDelete").GetBoolean()==permanent;}
                catch(InvalidDataException){ }
                Check($"{(permanent?"Shift+Delete":"Delete")} {count} selection boundary before Shell",count<=ShellDesktop.MaximumSelection?accepted&&forwarded==count:!accepted&&forwarded==0);
            }
            using(var menu=new DesktopContextMenu()){
                string id=Guid.NewGuid().ToString("N");var data=JsonSerializer.SerializeToElement(menu.Open(id,itemTargets:[kept],includeIcons:false),Wire);var row=data.GetProperty("compact").EnumerateArray().First(r=>r.GetProperty("key").GetString()=="delete");int[] path=[row.GetProperty("index").GetInt32()];
                rejected=false;try{menu.Invoke(Guid.NewGuid().ToString("N"),path,true);}catch(InvalidDataException){rejected=true;}Check("stale request identity rejects without deletion",rejected&&File.Exists(kept));menu.Dismiss(id);
                rejected=false;try{menu.Invoke(id,path,true);}catch(InvalidDataException){rejected=true;}Check("dismissed lease rejects without deletion",rejected&&File.Exists(kept));
            }
            pass=true;
        }catch(Exception e){error=e.ToString();}
        return new{allPass=pass,checks,dialogs,error,fixture,renderer,rendererSha256=Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(File.ReadAllBytes(renderer))),desktop,inputDesktop=DeleteFixtureInputDesktop(),inputDesktopNeverSelected=desktop!=DeleteFixtureInputDesktop(),scope="Actual native HWND messages and final request bytes; production forwarding and two-process menu lease/worker; real IFileOperation and native Y/N/Escape dialog on allowlisted owned files only. No user file, original Recycle Bin item, layout or installed desktop modified."};
    }

    private sealed class DeleteFixtureResponder:IDisposable
    {
        private readonly Process process;private readonly string? answer;private readonly Thread monitor;private readonly ManualResetEventSlim done=new();private int dialogs;private string? response,error;
        internal int Dialogs=>dialogs;internal string? Response=>response;internal string? Error=>error;
        internal DeleteFixtureResponder(Process process,string? answer){this.process=Process.GetProcessById(process.Id);_ = this.process.Handle;if(this.process.StartTime!=process.StartTime)throw new InvalidOperationException("Owned worker identity changed");this.answer=answer;monitor=new Thread(Observe){IsBackground=true,Name="Owned deletion confirmation observer"};monitor.Start();}
        private void Observe(){
            var seen=new HashSet<IntPtr>();var clock=Stopwatch.StartNew();
            try{while(!done.IsSet&&clock.ElapsedMilliseconds<15000&&!process.HasExited){
                DeleteFixtureEnumWindows((hwnd,_)=>{
                    GetWindowThreadProcessId(hwnd,out uint pid);if(pid!=process.Id||!DeleteFixtureVisible(hwnd)||seen.Contains(hwnd))return true;
                    var text=new StringBuilder(4096);text.Append(DeleteFixtureWindowText(hwnd));IntPtr yes=IntPtr.Zero,no=IntPtr.Zero;var controls=new List<object>();
                    DeleteFixtureEnumChildren(hwnd,(child,_)=>{string caption=DeleteFixtureWindowText(child);text.Append(' ').Append(caption);var cls=new StringBuilder(128);DeleteFixtureClassName(child,cls,cls.Capacity);
                        if(controls.Count<32)controls.Add(new{id=DeleteFixtureControlId(child),caption,windowClass=cls.ToString()});
                        string plain=caption.Replace("&","",StringComparison.Ordinal);if(cls.ToString().Equals("Button",StringComparison.OrdinalIgnoreCase)){if(plain.StartsWith("是",StringComparison.Ordinal)||plain.StartsWith("Yes",StringComparison.OrdinalIgnoreCase))yes=child;if(plain.StartsWith("否",StringComparison.Ordinal)||plain.StartsWith("No",StringComparison.OrdinalIgnoreCase))no=child;}return text.Length<8192;},IntPtr.Zero);
                    if(!text.ToString().Contains("永久",StringComparison.Ordinal)&&!text.ToString().Contains("permanent",StringComparison.OrdinalIgnoreCase))return true;
                    seen.Add(hwnd);Interlocked.Increment(ref dialogs);
                    if(answer is null){error="Ordinary delete unexpectedly requested permanent confirmation";DeleteFixturePost(hwnd,0x100,new(0x1b),IntPtr.Zero);return true;}
                    response=JsonSerializer.Serialize(new{text=text.ToString(),controls});
                    if(yes==IntPtr.Zero||no==IntPtr.Zero){error="Permanent dialog does not expose native Yes/No buttons";DeleteFixturePost(hwnd,0x100,new(0x1b),IntPtr.Zero);return true;}
                    // Match ordinary keyboard routing: messages target the
                    // dialog thread's focused child, then its real modal loop
                    // performs TranslateMessage/IsDialogMessage. Posting a
                    // bare WM_CHAR to the top dialog bypasses that routing.
                    uint thread=GetWindowThreadProcessId(hwnd,out uint ignoredPid);var gui=new DeleteFixtureGui{Size=(uint)Marshal.SizeOf<DeleteFixtureGui>()};
                    IntPtr target=DeleteFixtureGuiThread(thread,ref gui)&&gui.Focus!=IntPtr.Zero?gui.Focus:yes;
                    int key=answer=="escape"?0x1b:answer=="n"?'N':'Y';long scan=DeleteFixtureMapKey((uint)key,0)<<16;
                    DeleteFixturePost(target,0x100,new(key),new(scan|1));DeleteFixturePost(target,0x101,new(key),new(unchecked((long)(0xc0000001u|(uint)scan))));return true;
                },IntPtr.Zero);done.Wait(15);
            }if(!done.IsSet&&!process.HasExited){error="Owned confirmation deadline exceeded";DeleteFixtureEnumWindows((hwnd,_)=>{GetWindowThreadProcessId(hwnd,out uint pid);if(pid==process.Id)DeleteFixturePost(hwnd,0x100,new(0x1b),IntPtr.Zero);return true;},IntPtr.Zero);}}
            catch(Exception e){error=e.ToString();}
        }
        internal void Finish(){done.Set();monitor.Join(2000);}
        public void Dispose(){Finish();done.Dispose();process.Dispose();}
    }
    private static HashSet<string> DeleteFixtureRecycleNames(string prefix){var result=new HashSet<string>(StringComparer.OrdinalIgnoreCase);dynamic shell=Activator.CreateInstance(Type.GetTypeFromProgID("Shell.Application")!)!;object? bin=null,items=null;try{bin=shell.NameSpace(10);items=((dynamic)bin!).Items();foreach(object item in (System.Collections.IEnumerable)items){try{string name=(string)((dynamic)item).Name;if(name.StartsWith(prefix,StringComparison.Ordinal))result.Add(name);}finally{Marshal.ReleaseComObject(item);}}}finally{if(items is not null)Marshal.ReleaseComObject(items);if(bin is not null)Marshal.ReleaseComObject(bin);Marshal.ReleaseComObject(shell);}return result;}
    private static string DeleteFixtureWindowText(IntPtr hwnd){var text=new StringBuilder(2048);DeleteFixtureGetText(hwnd,text,text.Capacity);return text.ToString();}
    private static string DeleteFixtureDesktop(IntPtr desktop){var name=new StringBuilder(256);if(!DeleteFixtureObjectName(desktop,2,name,512,out _))throw new Win32Exception();return name.ToString();}
    private static string DeleteFixtureInputDesktop(){var desktop=DeleteFixtureOpenInput(0,false,1);if(desktop==IntPtr.Zero)throw new Win32Exception();try{return DeleteFixtureDesktop(desktop);}finally{DeleteFixtureCloseDesktop(desktop);}}
    private delegate bool DeleteFixtureWindowCallback(IntPtr window,IntPtr value);
    [DllImport("user32.dll",EntryPoint="EnumWindows")]private static extern bool DeleteFixtureEnumWindows(DeleteFixtureWindowCallback callback,IntPtr value);
    [DllImport("user32.dll",EntryPoint="EnumChildWindows")]private static extern bool DeleteFixtureEnumChildren(IntPtr parent,DeleteFixtureWindowCallback callback,IntPtr value);
    [DllImport("user32.dll",EntryPoint="GetWindowTextW",CharSet=CharSet.Unicode)]private static extern int DeleteFixtureGetText(IntPtr hwnd,StringBuilder text,int count);
    [DllImport("user32.dll")]private static extern uint GetWindowThreadProcessId(IntPtr hwnd,out uint pid);
    [DllImport("user32.dll",EntryPoint="IsWindowVisible")]private static extern bool DeleteFixtureVisible(IntPtr hwnd);
    [DllImport("user32.dll",EntryPoint="GetClassNameW",CharSet=CharSet.Unicode)]private static extern int DeleteFixtureClassName(IntPtr hwnd,StringBuilder text,int count);
    [DllImport("user32.dll",EntryPoint="GetDlgCtrlID")]private static extern int DeleteFixtureControlId(IntPtr hwnd);
    [StructLayout(LayoutKind.Sequential)]private struct DeleteFixtureGui{public uint Size,Flags;public IntPtr Active,Focus,Capture,MenuOwner,MoveSize,Caret;public int Left,Top,Right,Bottom;}
    [DllImport("user32.dll",EntryPoint="GetGUIThreadInfo")]private static extern bool DeleteFixtureGuiThread(uint thread,ref DeleteFixtureGui info);
    [DllImport("user32.dll",EntryPoint="MapVirtualKeyW")]private static extern uint DeleteFixtureMapKey(uint key,uint kind);
    [DllImport("user32.dll",EntryPoint="PostMessageW")]private static extern bool DeleteFixturePost(IntPtr hwnd,uint message,IntPtr w,IntPtr l);
    [DllImport("kernel32.dll")]private static extern uint GetCurrentThreadId();
    [DllImport("user32.dll")]private static extern IntPtr GetThreadDesktop(uint thread);
    [DllImport("user32.dll",EntryPoint="GetUserObjectInformationW",CharSet=CharSet.Unicode,SetLastError=true)]private static extern bool DeleteFixtureObjectName(IntPtr value,int index,StringBuilder text,uint size,out uint needed);
    [DllImport("user32.dll",EntryPoint="OpenInputDesktop",SetLastError=true)]private static extern IntPtr DeleteFixtureOpenInput(uint flags,bool inherit,uint access);
    [DllImport("user32.dll",EntryPoint="CloseDesktop")]private static extern bool DeleteFixtureCloseDesktop(IntPtr desktop);
}
