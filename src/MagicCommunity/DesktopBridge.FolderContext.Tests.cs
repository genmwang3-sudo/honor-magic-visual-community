using System.IO;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Runtime.InteropServices.ComTypes;
using System.Text.Json;

namespace MagicCommunity;

public sealed partial class DesktopBridge
{
    // Called only by the private-desktop review runner. No takeover guard is
    // started: the lease/tracker are inert sentinels, not real Explorer owners.
    internal static async Task CheckFolderContexts(string output,Action<string,bool> check)
    {
        Directory.CreateDirectory(output);var receipts=new List<object>();
        void Assert(string name,bool pass)=>check(name,pass);
        void Reject(string name,Action action){try{action();throw new Exception("Accepted: "+name);}catch(Exception e)when(e is LayoutEditException or IOException or InvalidDataException or UnauthorizedAccessException or System.ComponentModel.Win32Exception){Assert(name,true);}}
        async Task RejectAsync(string name,Func<Task> action){try{await action();throw new Exception("Accepted: "+name);}catch(Exception e)when(e is LayoutEditException or IOException or InvalidDataException or InvalidOperationException or UnauthorizedAccessException or System.ComponentModel.Win32Exception){Assert(name,true);}}
        static void Field(object instance,string field,object? value)=>instance.GetType().GetField(field,BindingFlags.Instance|BindingFlags.NonPublic)!.SetValue(instance,value);
        static JsonElement Json(object value)=>JsonSerializer.SerializeToElement(value);
        foreach(string kind in new[]{"virtual","directory","shortcut"}){
            string fixture=Path.Combine(output,kind),backing=Path.Combine(fixture,"backing"),other=Path.Combine(fixture,"other");
            Directory.CreateDirectory(backing);Directory.CreateDirectory(other);File.WriteAllText(Path.Combine(backing,"kept.bin"),"owned original");
            var box=new Box{Id="owned-"+kind,Name="当前文件夹 "+kind,SourceDirectory=kind=="virtual"?null:backing};
            if(kind=="shortcut")box.SourceShortcut=new(){Target=CreateContextLink(Path.Combine(fixture,"directory.lnk"),backing),Name="directory.lnk"};
            var state=new LayoutState{SchemaVersion=12,Revision=100,Boards=[new(){Id="owned-board",Name="Owned",Boxes=[box],Grid=new(){Columns=6,Rows=4,NativeInitialized=true,Bounded=true}}]};
            state.Boards[0].Grid!.Placements[DesktopGridActions.FolderKey(box)]=new(1,1,2,2);
            var snapshot=DesktopFolderContext.Capture(state,"owned-board",box.Id,100);
            var target=DesktopFolderContext.Resolve(snapshot,backing);
            Assert(kind+" resolves the actual backing directory, never the .lnk",target.Directory==backing&&target.Virtual==(kind=="virtual"));
            using(var pinned=target.Hold())Reject(kind+" pins the directory identity while executing",()=>Directory.Move(backing,backing+"-unexpected-move"));
            var controller=new AppController(Path.Combine(fixture,"controller"));
            typeof(AppController).GetProperty("State")!.SetValue(controller,state);controller.Store.Save(state);
            using var host=new DesktopMenuHost(controller.Root,reuseQueries:false);
            var bridge=(DesktopBridge)RuntimeHelpers.GetUninitializedObject(typeof(DesktopBridge));
            var tracker=(NativeDesktopTracker)RuntimeHelpers.GetUninitializedObject(typeof(NativeDesktopTracker));Field(tracker,"disposed",true);
            var leases=new Dictionary<string,FolderMenuLease>(StringComparer.Ordinal);
            var monitors=new Dictionary<string,string>{{"owned-monitor","owned-board"}};
            using var files=new SemaphoreSlim(1);using var clipboard=new SemaphoreSlim(1);using var stop=new CancellationTokenSource();
            Field(bridge,"controller",controller);Field(bridge,"contextMenu",host);Field(bridge,"nativeDesktop",tracker);
            Field(bridge,"nativeLease",RuntimeHelpers.GetUninitializedObject(typeof(NativeDesktopLease)));
            Field(bridge,"folderMenuLeases",leases);Field(bridge,"monitorBoards",monitors);Field(bridge,"fileOperations",files);Field(bridge,"clipboardCommands",clipboard);Field(bridge,"stopping",stop);
            long epoch=host.CaptureEpoch();
            string Start(bool seedVirtual=true){
                string id=Guid.NewGuid().ToString("N");
                if(kind=="virtual"&&seedVirtual){var s=DesktopFolderContext.Capture(controller.State,"owned-board",box.Id,controller.State.Revision);leases.Add(id,new("owned-monitor",epoch,DesktopFolderContext.Resolve(s,backing),DateTime.UtcNow));}
                return id;
            }
            JsonElement Body(string id,string? action=null,int[]? path=null)=>Json(new{monitorId="owned-monitor",requestId=id,folder=box.Id,menuRevision=controller.State.Revision,action,path=path??Array.Empty<int>(),target=other,destination=other});
            async Task<JsonElement> Call(string route,JsonElement body)=>Json(await bridge.RouteFolderMenu(route,body,epoch,CancellationToken.None));
            async Task Open(string id){var reply=await Call("/desktop-context-open",Body(id));Assert(kind+" real Shell folder-background query returns a menu",reply.TryGetProperty("compact",out var rows)&&rows.ValueKind==JsonValueKind.Array);}
            string first=Start();await Open(first);
            Assert(kind+" empty selection uses scoped route",bridge.HandlesFolderMenu("/desktop-context-open",Body(first)));
            Assert(kind+" selected-file context retains existing route",!bridge.HandlesFolderMenu("/desktop-context-open",Json(new{folder=box.Id,itemIds=new[]{"selected-file"}})));
            var switched=Json(new{monitorId="owned-monitor",requestId=first,folder=box.Id,menuRevision=controller.State.Revision,itemIds=new[]{"selected-file"}});
            Assert(kind+" existing background ID cannot bypass scope through selected-file route",bridge.HandlesFolderMenu("/desktop-context-open",switched));
            await RejectAsync(kind+" background session refuses selected-target replacement",async()=>{await Call("/desktop-context-open",switched);});
            Assert(kind+" stripped folder cannot silently downgrade an active scope",bridge.HandlesFolderMenu("/desktop-create-item",Json(new{requestId=first})));
            await RejectAsync(kind+" rejects a stripped folder on invoke",async()=>{await Call("/desktop-create-item",Json(new{requestId=first,monitorId="owned-monitor",action="text"}));});
            foreach(string action in new[]{"text","folder"}){
                string id=action=="text"?first:Start();if(action!="text")await Open(id);
                var reply=await Call("/desktop-create-item",Body(id,action));
                string path=reply.GetProperty("stages").GetProperty("createdPath").GetString()!;
                Assert(kind+" "+action+" creates directly in captured directory",Path.GetDirectoryName(path)==backing&&(action=="text"?File.Exists(path):Directory.Exists(path)));
                Assert(kind+" "+action+" reports captured folder and exact result key",reply.GetProperty("folder").GetString()==box.Id&&reply.GetProperty("keys").GetArrayLength()==1&&reply.GetProperty("page").GetString()=="");
                for(int attempt=0;attempt<100&&!controller.State.Boards[0].Boxes[0].Items.Any(item=>item.Target==path);attempt++)await Task.Delay(10);
                Assert(kind+" "+action+" reaches the same Box through production completion",controller.State.Boards[0].Boxes[0].Items.Any(item=>item.Target==path)&&!controller.State.Boards.Any(board=>board.RootItems.Any(item=>item.Target==path)));
                Assert(kind+" "+action+" keeps original directory/shortcut association",controller.State.Boards[0].Boxes[0].SourceDirectory==box.SourceDirectory&&controller.State.Boards[0].Boxes[0].SourceShortcut?.Target==box.SourceShortcut?.Target);
                Assert(kind+" "+action+" leaves unrelated directory untouched",!Directory.EnumerateFileSystemEntries(other).Any()&&File.ReadAllText(Path.Combine(backing,"kept.bin"))=="owned original");
                await RejectAsync(kind+" "+action+" consumed command cannot be replayed",async()=>{await Call("/desktop-create-item",Body(id,action));});
                StateStore.Validate(controller.State);Assert(kind+" "+action+" saves a valid layout",JsonSerializer.Serialize(controller.Store.Load(),StateStore.Json)==JsonSerializer.Serialize(controller.State,StateStore.Json));
                receipts.Add(new{kind,action,path,result=reply});
            }
            string shellNew=Start();var shellMenu=await Call("/desktop-context-open",Body(shellNew));
            var newCommand=shellMenu.GetProperty("compact").EnumerateArray().Single(row=>row.TryGetProperty("key",out var key)&&key.GetString()=="new");
            int newIndex=newCommand.GetProperty("index").GetInt32();
            var shellTypes=await Call("/desktop-context-items",Body(shellNew,path:[newIndex]));
            var textCommand=shellTypes.GetProperty("items").EnumerateArray().Single(row=>row.TryGetProperty("key",out var key)&&key.GetString()=="new-text");
            int shellPid=((System.Diagnostics.Process)typeof(DesktopMenuHost).GetField("worker",BindingFlags.Instance|BindingFlags.NonPublic)!.GetValue(host)!).Id;
            var shellCreated=await Call("/desktop-context-invoke",Body(shellNew,path:[newIndex,textCommand.GetProperty("index").GetInt32()]));
            string trace=Path.Combine(Path.GetTempPath(),"magic-menu-trace-"+shellPid+".log");if(File.Exists(trace))File.Copy(trace,Path.Combine(fixture,"shell-new-trace.log"),false);
            string shellPath=shellCreated.GetProperty("stages").GetProperty("createdPath").GetString()!;
            Assert(kind+" actual Windows New submenu reports its exact file in scope",Path.GetDirectoryName(shellPath)==backing&&File.Exists(shellPath)&&shellCreated.GetProperty("folder").GetString()==box.Id);
            for(int attempt=0;attempt<100&&!controller.State.Boards[0].Boxes[0].Items.Any(item=>item.Target==shellPath);attempt++)await Task.Delay(10);
            Assert(kind+" Shell submenu completion stays in current Box",controller.State.Boards[0].Boxes[0].Items.Any(item=>item.Target==shellPath)&&controller.State.Boards.All(board=>board.RootItems.All(item=>item.Target!=shellPath)));
            receipts.Add(new{kind,action="shell-new-text",path=shellPath,result=shellCreated});
            if(kind=="virtual"){
                string speculative=Start();await Open(speculative);var speculativeResult=await Call("/desktop-context-prefetch",Body(speculative));
                Assert("virtual speculative worker cannot lose the collection New policy",speculativeResult.GetProperty("cancelled").GetBoolean());
                string catalogId=Start();var menu=await Call("/desktop-context-open",Body(catalogId));
                int rootIndex=menu.GetProperty("compact").EnumerateArray().Single(row=>row.TryGetProperty("key",out var k)&&k.GetString()=="new").GetProperty("index").GetInt32();
                var types=await Call("/desktop-context-items",Body(catalogId,path:[rootIndex]));
                var virtualTypes=types.GetProperty("items").EnumerateArray().Select(row=>(row.GetProperty("label").GetString(),row.GetProperty("key").GetString(),row.GetProperty("disabled").GetBoolean())).ToArray();
                using(var ordinary=new DesktopContextMenu()){
                    string ordinaryId=Guid.NewGuid().ToString("N");ordinary.Open(ordinaryId,backing,folderBackground:true);
                    var root=ordinary.Children(ordinaryId,[]).Single(row=>row.Key=="new");
                    var ordinaryTypes=ordinary.Children(ordinaryId,[root.Index]).Select(row=>((string?)row.Label,row.Key,row.Disabled)).ToArray();
                    Assert("virtual New catalog matches the live Windows directory catalog including all registered templates",virtualTypes.SequenceEqual(ordinaryTypes));
                    Assert("virtual catalog includes the live Shortcut command without launching a wizard",virtualTypes.Any(row=>row.Item2=="new-shortcut"));
                    File.WriteAllText(Path.Combine(fixture,"live-windows-new-catalog.json"),JsonSerializer.Serialize(types,new JsonSerializerOptions{WriteIndented=true}));
                }
                await Call("/menu-dismiss",Body(catalogId));
                await RejectAsync("virtual raw native menu cannot bypass collection ownership",async()=>{await Call("/desktop-context-native-open",Body(Start()));});
            }else{
                string direct=Start();var ready=await Call("/desktop-context-native-open",Body(direct));
                Assert(kind+" native query initializes the same directory background",ready.GetProperty("nativeReady").GetBoolean()&&ready.GetProperty("folder").GetString()==box.Id);
                await Call("/menu-dismiss",Body(direct));
            }
            string expired=Start();await Open(expired);leases[expired]=leases[expired] with{Opened=DateTime.UtcNow-TimeSpan.FromMinutes(6)};
            await RejectAsync(kind+" expired menu rejects before file creation",async()=>{await Call("/desktop-create-item",Body(expired,"text"));});
            string epochChanged=Start();await Open(epochChanged);leases[epochChanged]=leases[epochChanged] with{Epoch=epoch-1};
            await RejectAsync(kind+" previous lease generation cannot invoke a command",async()=>{await Call("/desktop-create-item",Body(epochChanged,"text"));});
            Reject(kind+" empty folder ID rejected",()=>DesktopFolderContext.Capture(controller.State,"owned-board","",controller.State.Revision));
            Reject(kind+" unknown folder ID rejected",()=>DesktopFolderContext.Capture(controller.State,"owned-board","unknown-folder",controller.State.Revision));
            string stale=Start();await Open(stale);var staleBody=Body(stale,"text");controller.State.Revision++;controller.Store.Save(controller.State);
            int count=Directory.EnumerateFileSystemEntries(backing).Count();
            await RejectAsync(kind+" stale menuRevision rejects before Shell creates a file",async()=>{await Call("/desktop-create-item",staleBody);});
            Assert(kind+" stale command leaves directory unchanged",Directory.EnumerateFileSystemEntries(backing).Count()==count);
            string rebound=Start();await Open(rebound);
            await RejectAsync(kind+" wrong monitor cannot retarget menu",async()=>{await Call("/desktop-create-item",Json(new{monitorId="forged-monitor",requestId=rebound,folder=box.Id,menuRevision=controller.State.Revision,action="text"}));});
            string removed=Start();await Open(removed);Directory.Move(backing,backing+"-preserved");
            await RejectAsync(kind+" removed destination rejects without desktop fallback",async()=>{await Call("/desktop-create-item",Body(removed,"text"));});
            Directory.Move(backing+"-preserved",backing);
            string replaced=Start();await Open(replaced);Directory.Move(backing,backing+"-old-identity");Directory.CreateDirectory(backing);
            await RejectAsync(kind+" replacement at same path rejects different file identity",async()=>{await Call("/desktop-create-item",Body(replaced,"text"));});
            Assert(kind+" replacement remains empty and original contents preserved",!Directory.EnumerateFileSystemEntries(backing).Any()&&File.ReadAllText(Path.Combine(backing+"-old-identity","kept.bin"))=="owned original");
            Directory.Move(backing,backing+"-empty-replacement");Directory.Move(backing+"-old-identity",backing);
            if(kind=="shortcut"){
                string relink=Start();await Open(relink);CreateContextLink(box.SourceShortcut!.Target,other);
                await RejectAsync("shortcut retarget rejects without writing either directory",async()=>{await Call("/desktop-create-item",Body(relink,"text"));});
                Assert("shortcut retarget did not create a file in the new target",!Directory.EnumerateFileSystemEntries(other).Any());
                CreateContextLink(box.SourceShortcut.Target,backing);
            }
            var current=DesktopFolderContext.Capture(controller.State,"owned-board",box.Id,controller.State.Revision);
            Reject(kind+" read-only layout blocks write",()=>DesktopFolderContext.ValidateState(controller.State,current,true,true,false));
            Reject(kind+" active file transaction blocks write",()=>DesktopFolderContext.ValidateState(controller.State,current,true,false,true));
            Assert(kind+" read-only may still query a menu",DesktopFolderContext.ValidateState(controller.State,current,false,true,false).Id==box.Id);
            var fresh=DesktopFolderContext.Resolve(current,backing);var before=DesktopFolderContext.Existing(fresh);
            Reject(kind+" new receipt cannot adopt a preexisting file",()=>DesktopFolderContext.Results(fresh,[Path.Combine(backing,"kept.bin")],before));
            Reject(kind+" result outside captured directory rejected",()=>DesktopFolderContext.Results(fresh,[Path.Combine(fixture,"directory.lnk")],before));
            Assert(kind+" cancel/empty result has no fabricated item",DesktopFolderContext.Results(fresh,[],before).Length==0);
            string empty=Path.Combine(fixture,"empty-destination");Directory.CreateDirectory(empty);
            var emptyBox=new Box{Id="empty-owned",Name="Empty",SourceDirectory=kind=="virtual"?null:empty};
            if(kind=="shortcut")emptyBox.SourceShortcut=new(){Target=CreateContextLink(Path.Combine(fixture,"empty.lnk"),empty),Name="empty.lnk"};
            var emptyState=new LayoutState{Boards=[new(){Id="empty-board",Boxes=[emptyBox]}]};
            var emptyTarget=DesktopFolderContext.Resolve(DesktopFolderContext.Capture(emptyState,"empty-board",emptyBox.Id,0),empty);
            var emptyBefore=DesktopFolderContext.Existing(emptyTarget);using(var pinned=emptyTarget.Hold()){
                string made=ShellFileMove.Create(emptyTarget.Directory,false)!;
                Assert(kind+" physically empty directory accepts precise New receipt",emptyBefore.Count==0&&DesktopFolderContext.Results(emptyTarget,[made],emptyBefore).Single().Target==made);
            }
            string orphan=Path.Combine(backing,"owned-completion.txt");File.WriteAllText(orphan,"preserve after late layout change");
            var removedState=StateStore.Copy(controller.State);removedState.Boards[0].Boxes.Clear();
            Reject(kind+" deleted Box at completion never redirects to root",()=>DesktopFolderContext.AttachCreated(removedState,fresh,[orphan],before));
            Assert(kind+" late failure keeps the created file",File.ReadAllText(orphan)=="preserve after late layout change"&&removedState.Boards.All(board=>board.RootItems.Count==0));
            // Real Shell IDataObject, no OleSetClipboard/OleGetClipboard. Copy
            // targets the exact same destination parameter used by scoped paste.
            string incoming=Path.Combine(other,"incoming.txt");File.WriteAllText(incoming,"owned paste payload");object data=ShellDesktop.ContextObject(incoming,new Guid("0000010E-0000-0000-C000-000000000046"),unowned:true);
            try{
                typeof(ShellClipboardCommands).GetMethod("SetEffect",BindingFlags.Static|BindingFlags.NonPublic)!.Invoke(null,[data,"Preferred DropEffect",1u]);
                var result=ShellClipboardCommands.PasteClipboardData((IDataObject)data,backing);
                var items=DesktopFolderContext.Results(fresh,result.CreatedPaths,before,true);
                Assert(kind+" scoped paste uses actual destination and preserves copy source",items.Length==1&&items[0].Target==Path.Combine(backing,"incoming.txt")&&File.ReadAllText(incoming)=="owned paste payload");
            }finally{Marshal.ReleaseComObject(data);}
            await host.Route("/menu-dismiss",Json(new{requestId=Guid.NewGuid().ToString("N")}),CancellationToken.None);
            bridge.ClearFolderMenus();Assert(kind+" clear retains no scoped menu snapshots",leases.Count==0);
        }
        var request=Json(new{folder="owned-virtual",menuRevision=100,revision=999,requestId=new string('a',32)});
        var forwarded=Json(DesktopFolderContext.Forward(new{monitorId="owned-monitor",path=new[]{2,1}},request));
        Assert("forwarding uses captured menuRevision, not rewritten transport revision",forwarded.GetProperty("menuRevision").GetInt64()==100&&forwarded.GetProperty("folder").GetString()=="owned-virtual"&&forwarded.GetProperty("path")[1].GetInt32()==1);
        Assert("selected-file forwarding preserves original request schema",!Json(DesktopFolderContext.Forward(new{itemIds=new[]{"owned"}},request,false)).TryGetProperty("folder",out _));
        Reject("missing menuRevision cannot become current revision",()=>DesktopFolderContext.Forward(new{monitorId="owned-monitor"},Json(new{folder="owned"})));
        DesktopContextMenu.CheckVirtualNew(output,Assert);
        File.WriteAllText(Path.Combine(output,"actual-created-results.json"),JsonSerializer.Serialize(receipts,new JsonSerializerOptions{WriteIndented=true}));
    }
    private static string CreateContextLink(string path,string target)
    {
        object value=Activator.CreateInstance(Type.GetTypeFromCLSID(new Guid("00021401-0000-0000-C000-000000000046"),true)!)!;
        try{((IFolderContextLink)value).SetPath(target);((IPersistFile)value).Save(path,true);return path;}finally{Marshal.FinalReleaseComObject(value);}
    }
    [ComImport,Guid("000214F9-0000-0000-C000-000000000046"),InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]private interface IFolderContextLink
    {
        void GetPath(IntPtr p,int c,IntPtr d,int f);void GetIDList(out IntPtr p);void SetIDList(IntPtr p);void GetDescription(IntPtr p,int c);void SetDescription([MarshalAs(UnmanagedType.LPWStr)]string s);void GetWorkingDirectory(IntPtr p,int c);void SetWorkingDirectory([MarshalAs(UnmanagedType.LPWStr)]string s);void GetArguments(IntPtr p,int c);void SetArguments([MarshalAs(UnmanagedType.LPWStr)]string s);void GetHotkey(out short k);void SetHotkey(short k);void GetShowCmd(out int c);void SetShowCmd(int c);void GetIconLocation(IntPtr p,int c,out int i);void SetIconLocation([MarshalAs(UnmanagedType.LPWStr)]string p,int i);void SetRelativePath([MarshalAs(UnmanagedType.LPWStr)]string p,int r);void Resolve(IntPtr h,int f);void SetPath([MarshalAs(UnmanagedType.LPWStr)]string p);
    }
}
