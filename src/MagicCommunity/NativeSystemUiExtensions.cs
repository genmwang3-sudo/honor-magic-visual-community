using System.Globalization;
using System.Text.Json;
using System.Text.Json.Nodes;
using static MagicCommunity.NativeSystemPanel;
namespace MagicCommunity;
internal sealed partial class NativeSystemUiSession
{
    private void QueueExtensionProjection(){
        if(stop.IsCancellationRequested||Volatile.Read(ref closing)!=0||Interlocked.Exchange(ref extensionProjectionQueued,1)!=0)return;
        ui.BeginInvoke(new Action(async()=>{
            Volatile.Write(ref extensionProjectionQueued,0);if(stop.IsCancellationRequested||CurrentView.ValueKind!=JsonValueKind.Object)return;
            try{await Publish(JsonObject.Create(CurrentView)!,stop.Token,projectionOnly:true);}catch(Exception e)when(e is not OutOfMemoryException){log("toolbar_extension_projection_failed",new{type=e.GetType().Name});}
        }));
    }
    private void ExtensionRenderState(JsonElement command){
        string id=Text(command,"id");var row=Offered(id);if(row is not {} offered||Text(offered,"type")!="Extension")return;
        if(!long.TryParse(Text(command,"extensionRevision"),NumberStyles.None,CultureInfo.InvariantCulture,out long revision))return;
        long window=(long)Number(command,"surfaceWindow");if(window<=0)return;
        extensions.Report(Text(offered,"nativeExtension"),Text(command,"extensionSession"),revision,window,Flag(command,"mounted"),Flag(command,"mounted")&&Flag(command,"visible"));
    }
    private async Task ExtensionInvoke(JsonElement command){
        try{
            var row=Offered(Text(command,"id"));if(row is not {} offered||Text(offered,"type")!="Extension")throw new InvalidOperationException("扩展已离线。");
            if(!long.TryParse(Text(command,"extensionRevision"),NumberStyles.None,CultureInfo.InvariantCulture,out long revision))throw new InvalidOperationException("扩展版本已变化。");
            await extensions.Invoke(Text(offered,"nativeExtension"),Text(command,"extensionSession"),revision,Text(command,"extensionAction"));
        }catch(Exception e)when(e is not OutOfMemoryException){if(!stop.IsCancellationRequested)await Notice(e);}
    }
    private async Task ToggleExtension(string id, JsonElement command)
    {
        if (!Magic.ToolbarExtension.ToolbarProtocol.ValidId(id)) throw new InvalidOperationException("扩展标识无效。");
        await configurationGate.WaitAsync(stop.Token);
        try
        {
            if (!command.TryGetProperty("toolbarSlot", out _) && extensions.Enabled(id))
            {
                extensions.SetEnabled(id, false);
                return;
            }
            var read = await backend.Request("configuration-read", new { }, stop.Token);
            var config = JsonNode.Parse(read.GetProperty("configuration").GetRawText())!.AsObject();
            var groups = config["toolbar"]!["sections"]!.AsObject();
            bool enabled = extensions.Enabled(id);
            var slot = ToolbarInsertion.Read(command, config, CurrentView, enabled);
            if (enabled) { extensions.SetEnabled(id, false); return; }

            var row = new[] { "left", "center", "right" }.SelectMany(s => groups[s]!.AsArray()).OfType<JsonObject>()
                .SingleOrDefault(v => v["kind"]?.GetValue<string>() == "compatibility" &&
                    v["sourceModuleId"]?.GetValue<string>() == ToolbarExtensions.SourcePrefix + id);
            if (row is not null && slot is null) { extensions.SetEnabled(id, true); return; }
            var prior = groups.DeepClone();
            row ??= new JsonObject { ["id"] = ToolbarExtensions.RowId(id), ["kind"] = "compatibility",
                ["displayName"] = extensions.Label(id), ["sourceModuleId"] = ToolbarExtensions.SourcePrefix + id };
            if (slot is null) groups["center"]!.AsArray().Add(row);
            else slot.Insert(row);
            await SaveConfiguration(config);
            try { extensions.SetEnabled(id, true); }
            catch when (!extensions.Enabled(id))
            {
                // Provider may have disappeared. Restore only on the revision we just wrote.
                config["toolbar"]!["sections"] = prior;
                await SaveConfiguration(config);
                throw;
            }
        }
        finally { configurationGate.Release(); }
    }
}
