using System.IO;
using System.Net;
using System.Net.Http;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Windows.Threading;

namespace MagicCommunity;

// Test-only actual private-method integration. No production visibility or API
// changes. The Bridge constructor is deliberately never run: it deploys watchers
// and widget state. This invokes Route, not its authentication/HTTP listener.
internal static class CompositionRootGroupRuntimeTests
{
    private const BindingFlags Members=BindingFlags.Instance|BindingFlags.Public|BindingFlags.NonPublic;
    private static readonly JsonSerializerOptions Wire=new(){PropertyNamingPolicy=JsonNamingPolicy.CamelCase};
    private static void Set(object owner,string name,object? value)=>owner.GetType().GetField(name,Members)!.SetValue(owner,value);
    private static object? Field(object owner,string name)=>owner.GetType().GetField(name,Members)!.GetValue(owner);
    private static string Stamp(object value)=>JsonSerializer.Serialize(value,StateStore.Json);
    private static JsonElement Json(object value)=>JsonSerializer.SerializeToElement(value,Wire);
    private sealed record Request(string Path,JsonElement Body);
    private sealed class Transport(Func<string,JsonElement,Task<object>> route):HttpMessageHandler
    {
        internal readonly List<Request> Requests=[];
        protected override async Task<HttpResponseMessage> SendAsync(HttpRequestMessage request,CancellationToken cancellationToken)
        {
            string path=request.RequestUri?.AbsolutePath??throw new InvalidOperationException("No owned route.");
            if(request.RequestUri!.Host!="owned.invalid"||request.Method!=HttpMethod.Post||
                path is not ("/grid-action" or "/composition-reference" or "/desktop-page-action" or "/desktop-native-drag-source" or "/desktop-native-drag-finish"))
                throw new InvalidOperationException("Unexpected HTTP operation blocked: "+request.RequestUri);
            var body=JsonDocument.Parse(await request.Content!.ReadAsStringAsync(cancellationToken)).RootElement.Clone();
            Requests.Add(new(path,body));
            object reply=path=="/desktop-native-drag-source"?new{dragIds=new[]{"owned-drag-intent"}}:
                path=="/desktop-native-drag-finish"?new{ok=true}:await route(path,body);
            return new(HttpStatusCode.OK){Content=new StringContent(JsonSerializer.Serialize(reply,Wire),Encoding.UTF8,"application/json")};
        }
    }
    private sealed record Case(LayoutState State,string File,string Second,string Folder,string Card,string Inside)
    {internal string[] Mixed=>[File,Folder,Card];}
    private static Case Layout(string fixture,bool paged=true,bool virtualFile=false)
    {
        DesktopItem Item(string name)=>new(){Name=name,Target=Path.Combine(fixture,"identities",name)};
        DesktopGrid Grid(int columns=14,int rows=10)=>new(){Columns=columns,Rows=rows,NativeInitialized=true,Bounded=true};
        var file=virtualFile?new DesktopItem{Name="Owned virtual",Target="::owned-virtual",IsVirtual=true}:Item("file.txt");var second=Item("second.txt");var inside=Item("inside.txt");
        var folder=new Box{Id="owned-folder",Name="Owned folder",Columns=4,Rows=2,Items=[inside]};
        var card=new DesktopCard{Id=new string('b',32),Type="system.todo",Columns=2,Rows=2};
        var a=new Board{Id="a",Name="A",RootItems=[file,second],Boxes=[folder],Cards=[card]};var b=new Board{Id="b",Name="B"};
        if(paged){a.Pages=[new(){Id="a1",Grid=Grid()},new(){Id="a2",Grid=Grid()}];a.ActivePageId="a1";a.Paged=true;b.Pages=[new(){Id="b1",Grid=Grid(16,11)},new(){Id="b2",Grid=Grid(16,11)}];b.ActivePageId="b1";b.Paged=true;}
        else{a.Grid=Grid();b.Grid=Grid(16,11);}
        string f=DesktopGridActions.ItemKey(file),s=DesktopGridActions.ItemKey(second),box=DesktopGridActions.FolderKey(folder),c=DesktopCards.Key(card);
        a.Grid!.Placements[f]=new(1,1,1,1);a.Grid.Placements[s]=new(10,8,1,1);a.Grid.Placements[box]=new(3,1,4,2);a.Grid.Placements[c]=new(1,4,2,2);
        var state=new LayoutState{SchemaVersion=12,Revision=100,Boards=[a,b]};StateStore.Validate(state);return new(state,f,s,box,c,DesktopGridActions.ItemKey(inside));
    }
    internal static async Task Run(string directory,Action<string,bool> check)
    {
        NativeHandoffParagraphTests.RequireInactiveDesktop();Directory.CreateDirectory(directory);
        var controller=new AppController(Path.Combine(directory,"controller"));controller.Screens.Clear();
        controller.Screens.Add(new("a","Owned A","OWNED-A",0,0,1920,1080,true));controller.Screens.Add(new("b","Owned B","OWNED-B",1920,-200,2560,1440,false));
        var runtime=(CompositionDesktopRuntime)Activator.CreateInstance(typeof(CompositionDesktopRuntime),Members,null,[controller,null,Path.Combine(directory,"runtime"),true],null)!;
        var dispatcher=Dispatcher.CurrentDispatcher;var execute=typeof(CompositionDesktopRuntime).GetMethod("Execute",Members)!;var dragMethod=typeof(CompositionDesktopRuntime).GetMethod("Drag",Members)!;
        long requestId=0;var receipts=new List<object>();
        var bridge=(DesktopBridge)RuntimeHelpers.GetUninitializedObject(typeof(DesktopBridge));
        Set(bridge,"controller",controller);Set(bridge,"monitorBoards",new Dictionary<string,string>{{"a","a"},{"b","b"}});
        Set(bridge,"boardScales",new Dictionary<string,double>{{"a",1},{"b",1.5}});Set(bridge,"nativeDocks",new Dictionary<string,DesktopDockFootprint>());
        var tracker=(NativeDesktopTracker)RuntimeHelpers.GetUninitializedObject(typeof(NativeDesktopTracker));Set(tracker,"snapshot",new NativeDesktopSnapshot(false,"Owned inert snapshot",0,0,0,[]));Set(bridge,"nativeDesktop",tracker);
        var route=typeof(DesktopBridge).GetMethod("Route",Members)!;
        async Task<object> Route(string path,JsonElement body)=>await dispatcher.InvokeAsync(()=>{
            try{return ((ValueTuple<int,object>)route.Invoke(bridge,["POST",new Uri("http://owned.invalid"+path),body])!).Item2;}
            catch(TargetInvocationException error){throw error.InnerException??error;}
        });
        using var handler=new Transport(Route);var client=new HttpClient(handler){BaseAddress=new("http://owned.invalid")};Set(runtime,"client",client);
        var windows=(Dictionary<string,(long Window,double Scale)>)Field(runtime,"windows")!;windows["a"]=(1,1);windows["b"]=(2,1.5);
        Case Reset(bool paged=true,bool virtualFile=false)
        {
            var fixture=Layout(directory,paged,virtualFile);typeof(AppController).GetProperty("State",Members)!.SetValue(controller,fixture.State);controller.Store.Save(fixture.State);Set(runtime,"dragLease",null);Set(runtime,"preview",true);handler.Requests.Clear();return fixture;
        }
        NativeDesktopTrial.DragPayload Payload(Case fixture,string[]? keys=null,string? anchor=null,string? folder=null)=>new((string)Field(runtime,"session")!,controller.State.Revision,"a",folder,keys??fixture.Mixed,anchor??fixture.File);
        async Task<JsonElement> Execute(string op,NativeDesktopTrial.DragPayload payload,string destination="b",string? destinationFolder=null,int x=0,int y=0,string? page=null,object? intents=null)
        {
            var request=Json(new{op,id=++requestId,session=(string)Field(runtime,"session")!,revision=controller.State.Revision,drag=payload,destination,destinationFolder,x,y,board="a",page,intents=intents??Array.Empty<string>(),lease=payload.Lease});
            object reply=await (Task<object>)execute.Invoke(runtime,[request])!;var value=Json(reply);receipts.Add(new{request,reply=value});return value;
        }
        bool Accepted(NativeDesktopTrial.DragPayload payload)
        {
            try{dragMethod.Invoke(runtime,[Json(new{drag=payload})]);return true;}
            catch(TargetInvocationException error)when(error.InnerException is LayoutEditException or InvalidDataException or InvalidOperationException){return false;}
        }
        bool Ok(JsonElement value)=>value.GetProperty("ok").GetBoolean();
        try
        {
            foreach(bool paged in new[]{true,false})foreach(int anchorIndex in Enumerable.Range(0,3))
            {
                var f=Reset(paged);var payload=Payload(f,anchor:f.Mixed[anchorIndex]);check($"actual Drag accepts mixed root {paged}/{anchorIndex}",Accepted(payload));
                var origin=controller.State.Boards[0].Grid!.Placements[payload.Anchor];var positions=new Dictionary<string,GridRect>(controller.State.Boards[0].Grid!.Placements);
                var reply=await Execute("move",payload,"b",x:origin.X,y:origin.Y);
                check($"Execute preview move {paged}/{anchorIndex} commits entire selection",Ok(reply)&&f.Mixed.All(key=>controller.State.Boards[1].Grid!.Placements[key]==positions[key])&&!controller.State.Boards[0].Boxes.Any()&&!DesktopCards.Items(controller.State.Boards[0]).Any()&&controller.State.Revision==101);
                check("preview model route performs no HTTP",handler.Requests.Count==0);
                check("preview result persisted isolated layout",Stamp(controller.Store.Load())==Stamp(controller.State));
            }
            {
                var f=Reset();var payload=Payload(f);var reply=await Execute("moveAuto",payload);
                check("actual preview Auto places full group",Ok(reply)&&controller.State.Boards[1].Grid!.Placements[f.File]==new GridRect(0,0,1,1)&&controller.State.Boards[1].Grid!.Placements[f.Folder]==new GridRect(2,0,4,2)&&controller.State.Boards[1].Grid!.Placements[f.Card]==new GridRect(0,3,2,2));
            }
            {
                var f=Reset();var payload=Payload(f);var prepared=await Execute("prepareOutbound",payload);var result=prepared.GetProperty("result");payload=payload with{Lease=result.GetProperty("lease").GetString(),Page=result.GetProperty("page").GetString()};
                check("actual prepare returns source page and no preview file intents",Ok(prepared)&&payload.Page=="a1"&&result.GetProperty("intents").GetArrayLength()==0);
                var turned=await Execute("drag-page",payload,page:"a2");check("own lease page turn advances one revision",Ok(turned)&&controller.State.Revision==101&&controller.State.Boards[0].ActivePageId=="a2"&&Accepted(payload));
                var moved=await Execute("move",payload,"a");check("lease drop resolves original page and lands on active page",Ok(moved)&&controller.State.Revision==102&&controller.State.Boards[0].Pages![0].Grid.Placements.Count==1&&f.Mixed.All(key=>controller.State.Boards[0].Grid!.Placements.ContainsKey(key)));
                await Execute("finishOutbound",payload);check("finish consumes lease",!Accepted(payload));
            }
            {
                var f=Reset();var payload=Payload(f);var prepared=await Execute("prepareOutbound",payload);var result=prepared.GetProperty("result");payload=payload with{Lease=result.GetProperty("lease").GetString(),Page=result.GetProperty("page").GetString()};
                controller.Commit(state=>state.Boards[0].Name="Unrelated change","Owned change");string before=Stamp(controller.State);var reply=await Execute("move",payload);check("unrelated revision invalidates actual lease without group mutation",!Ok(reply)&&Stamp(controller.State)==before);
            }
            {
                var f=Reset();var payload=Payload(f);check("session forgery rejected by actual Drag",!Accepted(payload with{Session="foreign"}));check("duplicate key rejected by actual Drag",!Accepted(payload with{Keys=[f.File,f.File]}));check("anchor outside selection rejected",!Accepted(payload with{Anchor=f.Second}));
                string before=Stamp(controller.State);var reply=await Execute("move",payload,destinationFolder:"owned-folder");check("mixed folder target rejected before any route",!Ok(reply)&&handler.Requests.Count==0&&Stamp(controller.State)==before);
                check("mixed folder source cannot resolve as DesktopItems",!Accepted(payload with{Folder="owned-folder"}));
            }
            foreach(bool folderSource in new[]{false,true})foreach(bool duplicate in new[]{false,true})
            {
                var f=Reset();Set(runtime,"preview",false);
                var payload=folderSource?Payload(f,[f.Inside],f.Inside,"owned-folder"):Payload(f,[f.File,f.Second]);
                var items=folderSource?controller.State.Boards[0].Boxes[0].Items:controller.State.Boards[0].RootItems;
                if(duplicate)items.Add(items[0]);else items.RemoveAt(items.Count-1);
                // These deliberately invalid model instances cannot pass Commit.
                // Invoke the actual guards directly: serializing Execute's lazy
                // Snapshot would independently reject duplicated root identities.
                string before=Stamp(controller.State);bool rejected=false;
                try{_=typeof(CompositionDesktopRuntime).GetMethod("FileMembers",Members)!.Invoke(runtime,[payload]);}
                catch(TargetInvocationException error)when(error.InnerException is LayoutEditException or InvalidDataException){rejected=true;}
                check("actual FileMembers and Drag reject "+(folderSource?"folder":"root")+" "+(duplicate?"duplicate instance":"missing member"),
                    rejected&&!Accepted(payload)&&handler.Requests.Count==0&&Stamp(controller.State)==before);
            }
            {
                var f=Reset();var payload=Payload(f,[f.File,f.Second]);check("all-file root source remains valid",Accepted(payload));var reply=await Execute("move",payload,"a",x:0,y:1);check("pure file existing preview route still translates whole group",Ok(reply)&&controller.State.Boards[0].Grid!.Placements[f.File]==new GridRect(0,1,1,1)&&controller.State.Boards[0].Grid!.Placements[f.Second]==new GridRect(9,8,1,1));
                f=Reset();payload=Payload(f,[f.Inside],f.Inside,"owned-folder");check("pure folder member remains valid in actual Drag",Accepted(payload));
            }
            foreach(bool paged in new[]{true,false})foreach(bool auto in new[]{false,true})
            {
                var f=Reset(paged);Set(runtime,"preview",false);var payload=Payload(f);var reply=await Execute(auto?"moveAuto":"move",payload);
                check($"nonpreview Runtime Call reaches real Bridge Route {paged}/{auto}",Ok(reply)&&handler.Requests.Count==1&&handler.Requests[0].Path=="/grid-action"&&handler.Requests[0].Body.GetProperty("kind").GetString()=="move-group"&&controller.State.Revision==101&&f.Mixed.All(key=>controller.State.Boards[1].Grid!.Placements.ContainsKey(key)));
                check("actual endpoint uses existing isolated Commit persistence",Stamp(controller.Store.Load())==Stamp(controller.State));
            }
            {
                var f=Reset();Set(runtime,"preview",false);var payload=Payload(f,[f.File,f.Second]);string before=Stamp(controller.State);var reply=await Execute("move",payload,"a",x:0,y:1);
                check("nonpreview pure-file URI and real takeover guard remain intact",!Ok(reply)&&reply.GetProperty("error").GetString()=="目标桌面尚未就绪。"&&handler.Requests.Single().Path=="/composition-reference"&&Stamp(controller.State)==before);
            }
            foreach(string kind in new[]{"mixed","file","virtual"})
            {
                var f=Reset(virtualFile:kind=="virtual");Set(runtime,"preview",false);var payload=Payload(f,kind=="mixed"?null:[f.File,f.Second]);var reply=await Execute("prepareOutbound",payload);var result=reply.GetProperty("result");
                check("actual outbound eligibility "+kind,Ok(reply)&&(kind=="file"?handler.Requests.Count==1&&handler.Requests[0].Path=="/desktop-native-drag-source"&&handler.Requests[0].Body.GetProperty("itemIds").GetArrayLength()==2&&result.GetProperty("intents").GetArrayLength()==1:handler.Requests.Count==0&&result.GetProperty("intents").GetArrayLength()==0));
                payload=payload with{Lease=result.GetProperty("lease").GetString(),Page=result.GetProperty("page").GetString()};await Execute("finishOutbound",payload,intents:result.GetProperty("intents"));check("outbound finish revokes exact lease "+kind,!Accepted(payload));
            }
            {
                var f=Reset();Set(runtime,"preview",false);var payload=Payload(f);string before=Stamp(controller.State);var reply=await Execute("move",payload,x:13,y:9);
                check("real Bridge collision rejects all members",!Ok(reply)&&Stamp(controller.State)==before&&handler.Requests.Count==1);
                var body=Json(new{monitorId="a",revision=99,kind="move-group",boardId="b",sourcePageId="a1",destinationPageId="b1",tileIds=f.Mixed,tileId=f.File,x=0,y=0});bool rejected=false;try{await Route("/grid-action",body);}catch(LayoutEditException){rejected=true;}check("actual Bridge stale revision rejects before commit",rejected&&Stamp(controller.State)==before);
            }
            string? nativeCommands=Environment.GetEnvironmentVariable("MAGIC_MIXED_NATIVE_COMMANDS");
            if(!string.IsNullOrEmpty(nativeCommands))
            {
                var native=JsonDocument.Parse(File.ReadAllText(nativeCommands)).RootElement;var mapped=new List<object>();int index=0;
                foreach(var command in native.EnumerateArray())
                {
                    var f=Reset();Set(runtime,"preview",false);var map=new Dictionary<string,string>{{"item:file",f.File},{"folder:folder",f.Folder},{"card:card",f.Card}};
                    var positions=new Dictionary<string,GridRect>();var a=controller.State.Boards[0];
                    foreach(var row in command.GetProperty("drag").GetProperty("placements").EnumerateArray())
                    {
                        string key=map[row.GetProperty("key").GetString()!];var rect=new GridRect(row.GetProperty("x").GetInt32(),row.GetProperty("y").GetInt32(),row.GetProperty("w").GetInt32(),row.GetProperty("h").GetInt32());positions.Add(key,rect);a.Grid!.Placements[key]=rect;
                        if(key==f.Folder){a.Boxes[0].Columns=rect.W;a.Boxes[0].Rows=rect.H;}
                        if(key==f.Card){a.Cards![0].Columns=rect.W;a.Cards[0].Rows=rect.H;}
                    }
                    StateStore.Validate(controller.State);controller.Store.Save(controller.State);
                    var node=JsonNode.Parse(command.GetRawText())!.AsObject();node["id"]=++requestId;node["session"]=(string)Field(runtime,"session")!;node["revision"]=controller.State.Revision;node["destination"]="a";
                    var drag=node["drag"]!.AsObject();drag["session"]=(string)Field(runtime,"session")!;drag["revision"]=controller.State.Revision;drag["board"]="a";
                    string anchor=map[drag["anchor"]!.GetValue<string>()];drag["anchor"]=anchor;
                    drag["keys"]=new JsonArray(command.GetProperty("drag").GetProperty("keys").EnumerateArray().Select(key=>(JsonNode?)JsonValue.Create(map[key.GetString()!])).ToArray());
                    foreach(var row in drag["placements"]!.AsArray())row!["key"]=map[row["key"]!.GetValue<string>()];
                    var request=JsonSerializer.SerializeToElement(node);var reply=Json(await (Task<object>)execute.Invoke(runtime,[request])!);receipts.Add(new{request,reply});
                    int x=request.GetProperty("x").GetInt32(),y=request.GetProperty("y").GetInt32();var origin=positions[anchor];
                    check("mapped native command reaches real Runtime and Route "+index,Ok(reply)&&handler.Requests.Single().Path=="/grid-action"&&positions.All(row=>controller.State.Boards[0].Grid!.Placements[row.Key]==row.Value with{X=x+row.Value.X-origin.X,Y=y+row.Value.Y-origin.Y}));
                    mapped.Add(new{index,indexedAnchor=command.GetProperty("drag").GetProperty("anchor").GetString(),map,request,replyOk=Ok(reply)});++index;
                }
                check("native command fixture has three anchors across four DPI cases",index==12);
                File.WriteAllText(Path.Combine(directory,"native-command-mapping.json"),JsonSerializer.Serialize(new{source=nativeCommands,sha256=Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(nativeCommands))),count=index,mappings=mapped,scope="Actual native serialized commands with explicit inert-ID, session, revision and board mapping to owned valid models. Coordinates and shapes retained; not byte-identical end-to-end transport."},new JsonSerializerOptions{WriteIndented=true}));
            }
            check("no renderer or system backend started",Field(runtime,"child") is null&&Field(runtime,"independentSystem") is null&&Field(runtime,"bridge") is null);
            check("no provider visibility or clipboard demand",((HashSet<string>)Field(runtime,"visible")!).Count==0&&Field(Field(runtime,"clipboardImage")!,"demanded") is false);
            check("unused runtime transport never connected",Field(runtime,"pipe") is System.IO.Pipes.NamedPipeServerStream{IsConnected:false}&&Field(runtime,"connected") is false);
        }
        finally{runtime.Dispose();File.WriteAllText(Path.Combine(directory,"requests-and-replies.json"),JsonSerializer.Serialize(receipts,new JsonSerializerOptions{WriteIndented=true}));File.WriteAllText(Path.Combine(directory,"http-routes.json"),JsonSerializer.Serialize(handler.Requests,new JsonSerializerOptions{WriteIndented=true}));}
    }
}
