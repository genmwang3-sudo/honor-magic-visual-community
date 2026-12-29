using System.Text.Json.Serialization;

namespace MagicCommunity;

// Only the two common successful queries need a generated writer. No menu
// instances, command IDs or selections survive the worker's current lease.
internal sealed record MenuRoot(string requestId,bool cancelled,DesktopContextMenu.Entry[] compact,
    DesktopContextMenu.Entry[] more,bool optimizedFile,bool compactRestricted,DesktopContextMenu.RootMetrics timings,
    bool fullFileMenu,int selectionCount,string? renameName);
internal sealed record MenuChildren(DesktopContextMenu.Entry[] items,MenuChildTiming timings);
internal sealed record MenuChildTiming(double childrenMs,DesktopContextMenu.ChildMetrics? detail);
internal sealed record MenuReply<T>(bool ok,T data,ShellMenuFailureBackoff.Failure[]? providerBackoff);

[JsonSourceGenerationOptions(GenerationMode=JsonSourceGenerationMode.Serialization,
    PropertyNamingPolicy=JsonKnownNamingPolicy.CamelCase)]
[JsonSerializable(typeof(MenuReply<MenuRoot>), TypeInfoPropertyName="Root")]
[JsonSerializable(typeof(MenuReply<MenuChildren>), TypeInfoPropertyName="Children")]
internal sealed partial class MenuWire : JsonSerializerContext
{
    // Overlap the first response writer's JIT with the real Shell query. No
    // provider, selection, command or menu handle leaves the owning apartment.
    internal static void PrepareRoot()
    {
        if(Environment.ProcessorCount<2)return;
        ThreadPool.UnsafeQueueUserWorkItem(static state=>{
            try{
                DesktopContextMenu.Entry[] rows=[new(0,"",false,false,false,false)];
                var timing=new DesktopContextMenu.RootMetrics(0,0,0,0,0,0,0,0,0,new(0,0,0,0,0,0,0,0),0,[]);
                var root=new MenuRoot("",false,rows,[],false,false,timing,false,0,null);
                _=System.Text.Json.JsonSerializer.Serialize(new MenuReply<MenuRoot>(true,root,[]),Default.Root);
                var child=new MenuChildren(rows,new(0,new("classic",false,0,0,0,0,0,new(0,0,0,0,0,0,0,0),timing.detail)));
                _=System.Text.Json.JsonSerializer.Serialize(new MenuReply<MenuChildren>(true,child,null),Default.Children);
            }catch(Exception e)when(e is not OutOfMemoryException){System.Diagnostics.Debug.WriteLine(e.GetType().Name);}
        },null);
    }
}
