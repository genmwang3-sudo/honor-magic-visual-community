using System.Diagnostics;
using System.IO;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Interop;
using System.Windows.Threading;
using static MagicCommunity.NativeSystemPanel;

namespace MagicCommunity;

internal static class CommunitySettingsDockTests
{
    internal static async Task Run(string fixture,string executable,Action<string,bool> check)
    {
        Directory.CreateDirectory(fixture);string root=Path.Combine(fixture,"owned-profile");Directory.CreateDirectory(Path.Combine(root,"data"));
        File.WriteAllText(Path.Combine(root,"data/ui-preferences.json"),"{\"WindowAnimations\":false}");
        var controller=new AppController(root);var settings=new CommunitySettingsDock(root,false);
        var made=new List<CommunitySettingsWindow>();int empty=0;
        var session=new CommunitySettingsSession(()=>{var w=new CommunitySettingsWindow(controller);made.Add(w);return w;},()=>empty++);
        JsonElement Json(object value)=>JsonSerializer.SerializeToElement(value);
        void Assert(string name,bool ok)=>check("settings Dock: "+name,ok);
        JsonElement WindowRow(Window window,string? image=null){
            long hwnd=new WindowInteropHelper(window).Handle.ToInt64();using var process=Process.GetCurrentProcess();string created=process.StartTime.ToUniversalTime().ToFileTimeUtc().ToString(System.Globalization.CultureInfo.InvariantCulture);
            return Json(new{id=hwnd+":"+Environment.ProcessId+":"+created+":1",hwnd=hwnd.ToString(),pid=Environment.ProcessId,processCreated=created,
                executable=image??Environment.ProcessPath,title=window.Title,left=20,top=20,right=900,bottom=644,dpi=96,focused=false,minimized=false,aumid=""});
        }
        JsonElement Set(JsonElement value,string key,object content){var node=JsonNode.Parse(value.GetRawText())!.AsObject();node[key]=JsonSerializer.SerializeToNode(content);return Json(node);}
        JsonObject Config(params JsonObject[] pins){var c=NativeSystemBarDefaults.CreateInstalledConfiguration();c["dock"]!["sections"]!["left"]=new JsonArray();c["dock"]!["sections"]!["center"]=new JsonArray();c["dock"]!["sections"]!["right"]=new JsonArray(pins.Select(p=>(JsonNode?)p.DeepClone()).ToArray());return c;}
        JsonElement Snapshot(params JsonElement[] windows)=>Json(new{protocol=NativeSystemClient.Protocol,windows,displays=new[]{new{id="owned-main",primary=true,left=0,top=0,width=1920,height=1080,dpi=96},new{id="owned-second",primary=false,left=-2560,top=-500,width=2560,height=1440,dpi=144}}});
        JsonElement[] Rows(JsonObject view)=>new[]{"left","center","right"}.SelectMany(s=>view["dock"]![s]!.AsArray()).OfType<JsonObject>().Where(row=>row["type"]?.GetValue<string>()=="AppOrFile").Select(Json).ToArray();
        CommunitySettingsWindow first=session.Open();var firstRow=WindowRow(first);long handle=new WindowInteropHelper(first).Handle.ToInt64();
        Assert("real non-gallery settings object owns its exact process/window identity",settings.Owns(firstRow));
        Assert("opening again retains the same object and HWND",ReferenceEquals(first,session.Open())&&new WindowInteropHelper(first).Handle.ToInt64()==handle&&made.Count==1);
        first.WindowState=WindowState.Minimized;await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        Assert("opening minimized settings restores the same window",ReferenceEquals(first,session.Open())&&first.WindowState==WindowState.Normal&&made.Count==1);
        first.Hide();Assert("opening hidden settings shows the same object",ReferenceEquals(first,session.Open())&&first.IsVisible&&made.Count==1);
        foreach(var (name,row) in new[]{("PID",Set(firstRow,"pid",Environment.ProcessId+1)),("creation",Set(firstRow,"processCreated","1")),("image",Set(firstRow,"executable",Path.Combine(fixture,"other","MagicCommunity.exe"))),("handle",Set(firstRow,"hwnd","1")),("window ID",Set(firstRow,"id","1:2:3:4"))})
            Assert("rejects changed "+name+" despite matching title",!settings.Owns(row));
        var other=new CommunityWindow{Title=first.Title,Width=300,Height=180};other.Show();var otherRow=WindowRow(other);var otherHandle=new WindowInteropHelper(other).Handle;
        SetProp(otherHandle,"MagicCommunity.SettingsWindow",1);
        Assert("same process, same title and forged property do not register another window type",!settings.Owns(otherRow));
        var gallery=new CommunitySettingsWindow(controller,false);gallery.Show();Assert("gallery window is not an actual settings entry",!settings.Owns(WindowRow(gallery)));gallery.Close();
        var view=NativeSystemPresentation.Project(Snapshot(firstRow,otherRow),Json(Config()),settingsDock:settings);
        File.WriteAllText(Path.Combine(fixture,"initial-projection.json"),view.ToJsonString(new JsonSerializerOptions{WriteIndented=true}));
        var rows=Rows(view);var settingsRow=rows.Single(row=>Text(row,"umid")==settings.AppId);
        Assert("settings is a separate running Dock group from the same-exe editor",rows.Length==2&&Array(settingsRow,"windows").Length==1&&Array(rows.Single(row=>Text(row,"umid")!=settings.AppId),"windows").Length==1);
        Assert("running settings row carries explicit launch intent and label",settings.IsPin(settingsRow)&&Text(settingsRow,"label")==CommunitySettingsDock.Label);
        var configurationApplication=typeof(NativeSystemUiSession).GetMethod("ConfigurationApplication",BindingFlags.Static|BindingFlags.NonPublic)!;
        var pin=(JsonObject)configurationApplication.Invoke(null,[settingsRow,true])!;
        pin["displayName"]="Owned renamed pin";var left=new JsonObject{["id"]="before",["kind"]="separator"};var right=new JsonObject{["id"]="after",["kind"]="separator"};
        var configuration=Config(left,pin,right);string id=pin["id"]!.GetValue<string>();
        string saved=Path.Combine(fixture,"owned-pins.json");File.WriteAllText(saved,configuration.ToJsonString());
        var restored=JsonNode.Parse(File.ReadAllText(saved))!.AsObject();var restoredPin=Json(restored["dock"]!["sections"]!["right"]![1]!);
        Assert("pin reload retains id, section, order, custom label and structured settings arguments",settings.IsPin(restoredPin)&&Text(restoredPin,"id")==id&&Text(restoredPin,"displayName")=="Owned renamed pin"&&restored["dock"]!["sections"]!["right"]![0]!["id"]!.GetValue<string>()=="before"&&restored["dock"]!["sections"]!["right"]![2]!["id"]!.GetValue<string>()=="after");
        var cold=Rows(NativeSystemPresentation.Project(Snapshot(otherRow),Json(restored),settingsDock:settings));
        Assert("closed settings pin never adopts the same-exe editor",Array(cold.Single(row=>Text(row,"id")==id),"windows").Length==0&&cold.Any(row=>Array(row,"windows").Length==1));
        // Only the exact old native-running window identity permits migration.
        var legacy=JsonNode.Parse(pin.ToJsonString())!.AsObject();legacy.Remove("launch");legacy["aumid"]="";
        var old=Config(left,legacy,right);var upgraded=settings.UpgradeLegacy(Json(old),Snapshot(firstRow));
        Assert("verified live legacy pin upgrades without changing id or placement",upgraded is not null&&settings.IsPin(Json(upgraded["dock"]!["sections"]!["right"]![1]!))&&upgraded["dock"]!["sections"]!["right"]![1]!["id"]!.GetValue<string>()==id&&old["dock"]!["sections"]!["right"]![1]!["launch"] is null);
        var generic=legacy.DeepClone().AsObject();generic["id"]="native-running:old-unknown";generic["displayName"]=first.Title;
        Assert("generic legacy Magic pin is not silently repurposed from title/path",settings.UpgradeLegacy(Json(Config(generic)),Snapshot(firstRow)) is null);
        var foreign=legacy.DeepClone().AsObject();foreign["target"]=Path.Combine(fixture,"another-app","MagicCommunity.exe");
        Assert("legacy same-name executable at another path is not migrated",settings.UpgradeLegacy(Json(Config(foreign)),Snapshot(firstRow)) is null);
        var explicitOther=legacy.DeepClone().AsObject();explicitOther["launch"]=new JsonObject{["executable"]=Environment.ProcessPath,["arguments"]=new JsonArray("--workbench")};
        Assert("explicit other window launch arguments are retained",settings.UpgradeLegacy(Json(Config(explicitOther)),Snapshot(firstRow)) is null);
        var preview=Rows(NativeSystemPresentation.Project(Snapshot(firstRow,otherRow),Json(old),settingsDock:settings));
        Assert("live legacy projection carries settings intent before persistence",settings.IsPin(preview.Single(row=>Text(row,"id")==id)));
        var strings=JsonNode.Parse(settingsRow.GetRawText())!.AsObject();strings["nativeLaunch"]!["arguments"]="--root \""+root+"\" --settings";
        Assert("legacy command-line string form is understood",settings.IsPin(Json(strings)));
        foreach(var args in new[]{new[]{"--root",root,"--settings","--desktop"},new[]{"--root",root+"-other","--settings"},new[]{"--quit"},new[]{"--root",root,"--SETTINGS"},new[]{"--ROOT",root,"--settings"},Enumerable.Repeat("--settings",17).ToArray()}){
            var invalid=JsonNode.Parse(settingsRow.GetRawText())!.AsObject();invalid["nativeLaunch"]!["arguments"]=JsonSerializer.SerializeToNode(args);
            Assert("foreign/extra settings arguments never become a settings action: "+string.Join('|',args.Take(3)),!settings.IsPin(Json(invalid)));
        }
        var pathCase=JsonNode.Parse(settingsRow.GetRawText())!.AsObject();pathCase["path"]=Environment.ProcessPath!.ToUpperInvariant();pathCase["nativeLaunch"]!["executable"]=Environment.ProcessPath.ToUpperInvariant();pathCase["nativeLaunch"]!["arguments"]=new JsonArray("--root",root.ToUpperInvariant(),"--settings");
        Assert("only executable and profile path case changes remain valid",settings.IsPin(Json(pathCase)));
        var installedSettings=new CommunitySettingsDock(root,true);var installedRow=new JsonObject();installedSettings.Decorate(installedRow);
        Assert("installed entry carries only installed-desktop and settings, without development root",installedSettings.IsPin(Json(installedRow))&&Array(Object(Json(installedRow),"nativeLaunch"),"arguments").Select(v=>v.GetString()).SequenceEqual(new[]{"--installed-desktop","--settings"}));
        int callbacks=0;var dispatch=(NativeSystemUiSession)RuntimeHelpers.GetUninitializedObject(typeof(NativeSystemUiSession));
        const BindingFlags flags=BindingFlags.Instance|BindingFlags.NonPublic;
        void Field(string name,object value)=>typeof(NativeSystemUiSession).GetField(name,flags)!.SetValue(dispatch,value);
        Field("settingsDock",settings);Field("ui",Dispatcher.CurrentDispatcher);Field("community",(Func<string,Task>)(command=>{Assert("Dock dispatch uses existing settings callback",command=="settings");callbacks++;session.Open();return Task.CompletedTask;}));
        var open=typeof(NativeSystemUiSession).GetMethod("OpenDockApplication",flags)!;
        await (Task)open.Invoke(dispatch,[settingsRow])!;
        Assert("actual Dock activation restores the same settings object without a process launch",callbacks==1&&made.Count==1);
        var invalidRole=JsonNode.Parse(settingsRow.GetRawText())!.AsObject();invalidRole["path"]=Path.Combine(fixture,"other","MagicCommunity.exe");invalidRole["nativeLaunch"]!["executable"]=invalidRole["path"]!.DeepClone();
        try{await (Task)open.Invoke(dispatch,[Json(invalidRole)])!;throw new Exception("Invalid role accepted");}catch(InvalidOperationException){Assert("invalid claimed settings identity rejects without starting a foreign same-name executable",callbacks==1);}
        first.Close();Assert("closing clears owned registration and leaves a persisted cold entry",!settings.Owns(firstRow)&&settings.IsPin(restoredPin));
        Assert("closed legacy identity alone is insufficient for migration",settings.UpgradeLegacy(Json(old),Snapshot(firstRow)) is null);
        await (Task)open.Invoke(dispatch,[settingsRow])!;
        Assert("actual Dock activation reopens one new real settings object",callbacks==2&&made.Count==2&&!ReferenceEquals(first,made[^1])&&settings.Owns(WindowRow(made[^1])));
        // Enter the existing async close continuation with a deliberately
        // unfinished preparation task, independent of machine animation policy.
        var closing=made[^1];var gate=new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        typeof(CommunitySettingsWindow).GetField("closingWithMotion",flags)!.SetValue(closing,true);
        var closingTask=(Task)typeof(CommunitySettingsWindow).GetMethod("CloseAfterPreparation",flags)!.Invoke(closing,[gate.Task])!;
        // Reproduce the previous Show/Activate-only behavior as a negative
        // control: the unfinished continuation still closes that same object.
        int lostCount=made.Count;closing.Show();closing.Activate();gate.SetResult();await closingTask;await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        Assert("old Show/Activate-only control loses an open request to the pending close continuation",!closing.IsVisible&&made.Count==lostCount);
        closing=session.Open();gate=new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        typeof(CommunitySettingsWindow).GetField("closingWithMotion",flags)!.SetValue(closing,true);
        closingTask=(Task)typeof(CommunitySettingsWindow).GetMethod("CloseAfterPreparation",flags)!.Invoke(closing,[gate.Task])!;
        int before=made.Count,beforeEmpty=empty;session.Open();session.Open("关于");
        Assert("open while close preparation is pending queues without duplicating windows",made.Count==before&&closing.ClosePending&&!closingTask.IsCompleted);
        gate.SetResult();await closingTask;await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        Assert("finishing async close opens exactly one replacement and does not signal empty",made.Count==before+1&&made[^1].IsVisible&&!ReferenceEquals(closing,made[^1])&&empty==beforeEmpty);
        Assert("a further open keeps the queued replacement",ReferenceEquals(session.Open(),made[^1])&&made.Count==before+1);
        Assert("queued reopen retains the requested settings page",(string)typeof(CommunitySettingsWindow).GetField("page",flags)!.GetValue(made[^1])! =="关于");
        made[^1].Close();other.Close();
        var registrations=typeof(CommunitySettingsDock).GetField("owned",BindingFlags.Static|BindingFlags.NonPublic)!.GetValue(null)!;
        Assert("all closed real settings windows release their role registrations",(int)registrations.GetType().GetProperty("Count")!.GetValue(registrations)! ==0);
        foreach(bool requested in new[]{false,true})foreach(bool main in new[]{false,true})foreach(bool desktop in new[]{false,true})
            Assert($"settings-only exit guard request={requested} main={main} desktop={desktop}",Program.ExitSettingsOnly(requested?["--settings"]:[],main,desktop)==(requested&&!main&&!desktop));
        Assert("single-instance command preserves existing show/desktop/quit and prioritizes explicit settings",Program.InstanceCommand([])=="show"&&Program.InstanceCommand(["--desktop"])=="desktop"&&Program.InstanceCommand(["--settings","--desktop"])=="settings"&&Program.InstanceCommand(["--quit","--settings"])=="quit");
        File.WriteAllText(Path.Combine(fixture,"projection.json"),view.ToJsonString(new JsonSerializerOptions{WriteIndented=true}));
        await CommunitySettingsInstanceTests.Run(Path.Combine(fixture,"actual-instance"),executable,check);
    }
    [DllImport("user32.dll",EntryPoint="SetPropW",CharSet=CharSet.Unicode)]private static extern bool SetProp(nint hwnd,string key,nint value);
}
