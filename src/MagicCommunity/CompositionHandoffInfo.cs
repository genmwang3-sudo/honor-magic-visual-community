using System.IO;
using System.Text.Json;
namespace MagicCommunity;
public sealed partial class CompositionDesktopRuntime{
    private readonly NativeHandoffPreviewRead handoffInfo=new();
    private async Task<object> HandoffInfo(JsonElement request){
        var choice=await ui.InvokeAsync(()=>{string board=Text(request,"board");var card=DesktopCards.Require(Board(board),Text(request,"key")[5..]);if(card.Type!="system.handoff"||!visible.Contains(board)||Board(board).Grid?.Placements.ContainsKey(DesktopCards.Key(card))!=true)throw new InvalidDataException();var nodes=NativeHandoffStorage.Read(card.Settings,controller.Store.DirectoryPath,card.Id).Nodes;int index=request.GetProperty("index").GetInt32();if(index<0||index>=Math.Min(16,nodes.Length)||nodes[index].Type!="file")throw new InvalidDataException();return nodes[index];});
        var info=await handoffInfo.Read(token=>handoff.AttachmentCache.ReadWhenReady(choice,token,nativeOnly:true),stop.Token);
        if(info is not null)await ui.InvokeAsync(()=>handoff.ObservePresence(choice.Path,info.Present));
        return new{name=info?.Name??NativeHandoffAttachmentCache.Name(choice),modified=NativeHandoffAttachmentCache.Size(info?.Bytes??choice.Bytes)+(info is {Detail.Length:>0}?" · "+info.Detail:info is null?" · 预览暂不可用":"")+"\n"+choice.Path,png=info?.NativeImage};
    }
}
