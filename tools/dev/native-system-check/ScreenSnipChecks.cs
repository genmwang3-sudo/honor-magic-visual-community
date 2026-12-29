using System.Diagnostics;
using System.Text.Json;
using MagicCommunity;

internal static class ScreenSnipChecks
{
    internal static async Task Run(string output)
    {
        var checks = new Dictionary<string, bool>();
        void Check(string name, bool value) { checks.Add(name, value); if (!value) throw new InvalidOperationException(name); }
        var projection = JsonSerializer.SerializeToElement(new { toolbarModules = Array.Empty<object>() });
        var state = new NativeSystemPresentationSession.Published(default, default, new Dictionary<string, JsonElement>());
        string folder = Path.Combine(Path.GetDirectoryName(Path.GetFullPath(output))!, "owned-center-settings");
        Directory.CreateDirectory(folder);
        NativeControlCenter Store() => new(folder, (file, json, _) => File.WriteAllText(file, json));
        var store = Store();
        const string id = NativeControlCenter.Screenshot, tile = "center:tile:" + id;
        Check("screenshot-in-common-catalog-once", NativeControlCenter.Catalog(default).Count(row => row.Id == id) == 1);
        Check("screenshot-independent-of-toolbar-modules", NativeControlCenter.Catalog(projection).Single(row => row.Id == id) is { Label: "截图", Icon: "scissors", Enabled: true });
        Check("existing-default-layout-kept", store.Snapshot(projection, false).Placed.All(row => row.Id != id));
        Check("screenshot-offered-in-add-list", store.Snapshot(projection, true).Available.Any(row => row.Id == id));
        Check("not-added-outside-editor", !store.Apply(projection, new("add", id, "", false), false));
        var editor = NativeSystemPanel.Build("@magic/quick-settings", state, controlCenter: store.Snapshot(projection, true));
        Check("catalog-command-adds-without-capturing", editor.Commands["center:add:" + id].Local == "center-add");
        Check("add-through-existing-settings", store.Apply(projection, new("add", id, "", false), true));
        store = Store();
        Check("added-tile-survives-restart", store.Snapshot(projection, false).Placed.Count(row => row.Id == id) == 1);
        var panel = NativeSystemPanel.Build("@magic/quick-settings", state, controlCenter: store.Snapshot(projection, false));
        Check("tile-command-fixed-local-operation", panel.Commands[tile].Local == "center-screenshot" && panel.Commands[tile].Operation.Length == 0 && panel.Commands[tile].Arguments.Count == 0);
        Check("tile-keeps-common-icon", panel.Data["rows"]!.AsArray().Single(row => row!["id"]!.GetValue<string>() == tile)!["centerIcon"]!.GetValue<string>() == "scissors");
        editor = NativeSystemPanel.Build("@magic/quick-settings", state, controlCenter: store.Snapshot(projection, true));
        Check("editing-does-not-launch", !editor.Commands.ContainsKey(tile));
        Check("remove-through-existing-settings", store.Apply(projection, new("remove", id, "", false), false));
        store = Store();
        Check("removal-persists-and-restores-catalog", store.Snapshot(projection, true).Available.Any(row => row.Id == id));

        int starts=0,closes=0;
        var hidden=new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
        var opening=NativeScreenSnip.Open(()=>{closes++;return hidden.Task;},_=>{starts++;return Task.FromResult(true);},CancellationToken.None);
        Check("no-frame-before-close-completes",closes==1&&starts==0&&!opening.IsCompleted);
        hidden.SetResult(true);
        Check("one-own-frame-session-after-close",await opening&&starts==1&&closes==1);
        Check("stale-panel-does-not-capture",!await NativeScreenSnip.Open(()=>Task.FromResult(false),_=>{starts++;return Task.FromResult(true);},default)&&starts==1);
        using var cancelled=new CancellationTokenSource();cancelled.Cancel();
        try{await NativeScreenSnip.Open(()=>{closes++;return Task.FromResult(true);},_=>{starts++;return Task.FromResult(true);},cancelled.Token);Check("cancel-before-close",false);}
        catch(OperationCanceledException){Check("cancel-before-close",closes==1&&starts==1);}
        using var during=new CancellationTokenSource();
        try{await NativeScreenSnip.Open(()=>{during.Cancel();return Task.FromResult(true);},_=>{starts++;return Task.FromResult(true);},during.Token);Check("cancel-after-close",false);}
        catch(OperationCanceledException){Check("cancel-after-close",starts==1);}
        var failure=new IOException("owned close failure");
        try{await NativeScreenSnip.Open(()=>Task.FromException<bool>(failure),_=>{starts++;return Task.FromResult(true);},default);Check("close-failure-preserved",false);}
        catch(IOException error){Check("close-failure-preserved",ReferenceEquals(error,failure)&&starts==1);}
        var captureFailure=new InvalidOperationException("owned capture failure");
        try{await NativeScreenSnip.Open(()=>Task.FromResult(true),_=>{starts++;throw captureFailure;},default);Check("own-session-failure-not-redirected",false);}
        catch(InvalidOperationException error){Check("own-session-failure-not-redirected",ReferenceEquals(error,captureFailure)&&starts==2);}
        int samples=0,waits=0;
        Check("wait-for-actual-hidden-state",await NativeScreenSnip.WaitHidden(()=>Task.FromResult((true,++samples<4)),default,(_,_)=>{waits++;return Task.CompletedTask;})&&samples==4&&waits==3);
        Check("replacement-panel-cancels-capture",!await NativeScreenSnip.WaitHidden(()=>Task.FromResult((false,true)),default,(_,_)=>Task.CompletedTask));
        waits=0;
        try{await NativeScreenSnip.WaitHidden(()=>Task.FromResult((true,true)),default,(_,_)=>{waits++;return Task.CompletedTask;});Check("hidden-wait-is-bounded",false);}
        catch(InvalidOperationException){Check("hidden-wait-is-bounded",waits==32);}
        try{await NativeScreenSnip.WaitHidden(()=>Task.FromResult((true,false)),cancelled.Token);Check("hidden-wait-cancellation",false);}
        catch(OperationCanceledException){Check("hidden-wait-cancellation",true);}
        File.WriteAllText(output, JsonSerializer.Serialize(new { allPass = true, count = checks.Count, checks,
            scope = "Production catalog/panel/persisted owned settings and close-before-local-capture sequence with fake capture/hide sources. No system URI, screen, user clipboard or HWND invoked." }, new JsonSerializerOptions { WriteIndented = true }));
    }
}
