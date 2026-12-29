using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;
using static MagicCommunity.NativeSystemPanel;

namespace MagicCommunity;
internal static class NativeSteamDockTests
{
    internal static void Run(string fixture,Action<string,Action> check,Action<bool,string> expect)
    {
        const string client=@"F:\owned-steam\steam.exe",helper=@"F:\owned-steam\bin\cef\cef.win64\steamwebhelper.exe";
        JsonElement Item(string target,object? launch=null)=>JsonSerializer.SerializeToElement(new{
            id="owned-pin",key="owned-pin",type="AppOrFile",pinned=true,label="Steam",path=target,iconExecutable=target,
            nativeLaunch=launch,windows=System.Array.Empty<object>()});
        NativeSteamDock.Binary? Inspect(string path)=>path.Equals(client,StringComparison.OrdinalIgnoreCase)?new("Steam","Valve Corporation"):
            path.Equals(helper,StringComparison.OrdinalIgnoreCase)||path.EndsWith(@"\cef.win7x64\steamwebhelper.exe",StringComparison.OrdinalIgnoreCase)?
                new("Steam Client WebHelper","Valve Corporation"):null;
        JsonElement Normalize(JsonElement item)=>NativeSteamDock.Normalize(item,()=>client,Inspect);
        string[] Targets(JsonElement item)=>[Text(Object(item,"nativeLaunch"),"executable"),Text(item,"iconExecutable"),Text(item,"path")];
        var pin=Item(helper);
        var tray=JsonSerializer.SerializeToElement(new{icons=new[]{new{id="owned-steam-tray",executable=client},new{id="other-app-tray",executable=@"F:\other\steam.exe"}}});
        check("steam-dock-helper-pin-resolves-registered-client-without-changing-pin-identity",()=>{
            var before=pin.GetRawText();var fixedItem=Normalize(pin);
            expect(Text(Object(fixedItem,"nativeLaunch"),"executable")==client,"Helper stayed the cold launch entry");
            foreach(string field in new[]{"id","key","path","label","iconExecutable"})
                expect(Text(fixedItem,field)==Text(pin,field),"Resolution changed "+field);
            expect(Flag(fixedItem,"pinned")&&before==pin.GetRawText(),"Resolution modified original pin data");
            File.WriteAllText(Path.Combine(fixture,"steam-dock-resolution.json"),JsonSerializer.Serialize(new{
                oldTarget=helper,oldTrayMatches=NativeNotificationWindows.ResidentTrayIds("",tray,Targets(pin)).Length,
                resolvedTarget=Text(Object(fixedItem,"nativeLaunch"),"executable"),
                resolvedTrayIds=NativeNotificationWindows.ResidentTrayIds("",tray,Targets(fixedItem)),
                scope="Injected registered install, binary metadata and tray provider; no real Steam actions"}));
        });
        check("steam-dock-tray-provider-matches-client-and-finds-original-helper-ui",()=>{
            var normalized=Normalize(pin);var targets=Targets(normalized);
            expect(NativeNotificationWindows.ResidentTrayIds("",tray,Targets(pin)).Length==0,"Fixture did not reproduce helper/client mismatch");
            expect(NativeNotificationWindows.ResidentTrayIds("",tray,targets).SequenceEqual(["owned-steam-tray"]),"Resolved client did not match only its own tray source");
            var snapshot=JsonSerializer.SerializeToElement(new{windows=new[]{
                new{id="owned-ui",executable=helper,hwnd="33",focused=true},
                new{id="other-ui",executable=@"F:\other\steamwebhelper.exe",hwnd="44",focused=false}}});
            var found=new NativeNotificationWindows().Find("",snapshot,targets);
            expect(Text(found,"id")=="owned-ui","Restoration lost the original UI component path");
        });
        check("steam-dock-implicit-registered-components-only-and-failure-falls-back",()=>{
            foreach(string path in new[]{@"F:\other\steamwebhelper.exe",@"F:\owned-steam\steamwebhelper.exe",@"F:\owned-steam\bin\evil\steamwebhelper.exe",@"F:\owned-steam\bin\cef\cef.win64\other.exe",client,@"F:\apps\app.exe"})
                expect(Normalize(Item(path)).GetRawText()==Item(path).GetRawText(),"Another executable was redirected: "+path);
            foreach(string? registered in new string?[]{null,@"\\server\share\steam.exe",@"F:\other\steam.exe",@"F:\owned-steam\wrong.exe"})
                expect(NativeSteamDock.Normalize(pin,()=>registered,Inspect).GetRawText()==pin.GetRawText(),"Unknown install registration redirected the pin");
            expect(NativeSteamDock.Normalize(pin,()=>client,_=>new("Other","Valve Corporation")).GetRawText()==pin.GetRawText(),"Product mismatch was accepted");
            expect(NativeSteamDock.Normalize(pin,()=>client,_=>null).GetRawText()==pin.GetRawText(),"Missing binary was accepted");
            expect(NativeSteamDock.Normalize(pin,()=>throw new UnauthorizedAccessException(),Inspect).GetRawText()==pin.GetRawText(),"Registration permission failure changed launch identity");
        });
        check("steam-dock-preserves-explicit-arguments-and-canonical-client-intent",()=>{
            foreach(object args in new object[]{new[]{"-applaunch","123"}, "-silent",new[]{"-cef-force-32bit"}})
            {
                var explicitItem=Item(helper,new{executable=helper,arguments=args});
                expect(Normalize(explicitItem).GetRawText()==explicitItem.GetRawText(),"Explicit launch arguments were rewritten");
            }
            var canonical=Item(client,new{executable=client,arguments=new[]{"-applaunch","123"}});
            expect(Normalize(canonical).GetRawText()==canonical.GetRawText(),"Canonical game launch changed");
            var legacy=Item(helper,new{executable=helper,arguments=System.Array.Empty<string>(),workingDirectory=@"F:\owned-working"});
            var resolved=Normalize(legacy);
            expect(Text(Object(resolved,"nativeLaunch"),"workingDirectory")==@"F:\owned-working","Explicit working directory changed");
            var migrated=Normalize(Item(@"F:\owned-steam\bin\cef\cef.win7x64\steamwebhelper.exe"));
            expect(Text(Object(migrated,"nativeLaunch"),"executable")==client,"Supported registered component layout was not resolved");
        });
        check("steam-dock-resident-restore-uses-existing-bounded-single-instance-path",()=>{
            var targets=Targets(Normalize(pin));var observer=new NativeNotificationWindows();int launched=0,activated=0,trayCalls=0;
            var empty=JsonSerializer.SerializeToElement(new{windows=System.Array.Empty<object>()});
            var existing=JsonSerializer.SerializeToElement(new{windows=new[]{new{id="restored",executable=helper,hwnd="33",focused=true}}});
            observer.Open("",empty,targets,window=>{expect(Text(window,"id")=="restored","Wrong Steam UI activated");activated++;return Task.CompletedTask;},
                _=>launched++,activateResidentQq:async()=>{
                    expect(NativeNotificationWindows.ResidentTrayIds("",tray,targets).SequenceEqual(["owned-steam-tray"]),"Wrong tray chosen");
                    var restored=await NativeNotificationWindows.RestoreTrayWindow(action=>{trayCalls++;return Task.FromResult(true);},()=>Task.FromResult(observer.Find("",existing,targets)));
                    if(restored.ValueKind!=JsonValueKind.Object)return false;activated++;return true;
                }).GetAwaiter().GetResult();
            expect(launched==0&&activated==1&&trayCalls==1,"Existing resident instance was relaunched or toggled repeatedly");
            observer.Open("",existing,targets,_=>{activated++;return Task.CompletedTask;},_=>launched++,
                activateResidentQq:()=>throw new Exception("Visible window unnecessarily used tray")).GetAwaiter().GetResult();
            expect(activated==2&&launched==0,"Visible window path changed");
        });
        check("steam-dock-existing-inflight-guard-bounds-resolution-and-preserves-explicit-launch",()=>{
            var session=(NativeSystemUiSession)System.Runtime.CompilerServices.RuntimeHelpers.GetUninitializedObject(typeof(NativeSystemUiSession));
            const System.Reflection.BindingFlags flags=System.Reflection.BindingFlags.Instance|System.Reflection.BindingFlags.NonPublic;
            using var guard=new SemaphoreSlim(1,1);using var stop=new CancellationTokenSource();
            typeof(NativeSystemUiSession).GetField("applicationActivation",flags)!.SetValue(session,guard);
            typeof(NativeSystemUiSession).GetField("stop",flags)!.SetValue(session,stop);
            var open=typeof(NativeSystemUiSession).GetMethod("OpenDockApplication",flags)!;
            guard.Wait();
            var busy=(Task)open.Invoke(session,[pin])!;busy.GetAwaiter().GetResult();
            expect(busy.IsCompleted&&guard.CurrentCount==0,"Busy Steam resolution queued work or consumed another guard");
            bool missing=false;try{
                string target=Path.Combine(fixture,"steam-missing",Guid.NewGuid().ToString("N")+".exe");
                var file=Item(target,new{executable=target,arguments=new[]{"owned-argument"}});
                ((Task)open.Invoke(session,[file])!).GetAwaiter().GetResult();
            }catch(FileNotFoundException){missing=true;}
            expect(missing&&guard.CurrentCount==0,"Busy resident resolution blocked explicit ordinary launch intent");
            guard.Release();stop.Cancel();bool cancelled=false;
            try{((Task)open.Invoke(session,[pin])!).GetAwaiter().GetResult();}catch(OperationCanceledException){cancelled=true;}
            expect(cancelled&&guard.CurrentCount==1,"Cancelled Steam launch took the activation slot");
        });
        check("steam-dock-cold-fallback-and-normal-window-toggle-policy-remain-intact",()=>{
            var item=Normalize(pin);int launched=0;
            new NativeNotificationWindows().Open("",JsonSerializer.SerializeToElement(new{windows=System.Array.Empty<object>()}),Targets(item),
                _=>throw new Exception("Cold app got a window action"),_=>{expect(Text(Object(item,"nativeLaunch"),"executable")==client,"Cold fallback ran helper");launched++;},
                activateResidentQq:()=>Task.FromResult(false)).GetAwaiter().GetResult();
            expect(launched==1,"Cold fallback duplicated launch");
            expect(NativeSystemUiSession.SelectWindowAction("activate",true,1,false)=="minimize","Focused ordinary window lost toggle behavior");
            expect(NativeSystemUiSession.SelectWindowAction("activate",false,1,false)=="activate","Background window lost activation");
        });
    }
}
