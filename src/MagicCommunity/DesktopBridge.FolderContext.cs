using System.IO;
using System.Text.Json;
using System.Windows;

namespace MagicCommunity;

public sealed partial class DesktopBridge
{
    private sealed record FolderMenuLease(string Monitor,long Epoch,DesktopFolderContext.Target Target,DateTime Opened);
    private readonly Dictionary<string,FolderMenuLease> folderMenuLeases=new(StringComparer.Ordinal);
    private static bool FolderMenuRoute(string route)=>route is "/desktop-context-open" or "/desktop-context-prefetch" or
        "/desktop-context-items" or "/desktop-context-invoke" or "/desktop-context-native-open" or "/desktop-context-native-track" or
        "/desktop-context-locate" or "/menu-dismiss" or "/desktop-create-item" or "/desktop-clipboard-command";
    private bool HandlesFolderMenu(string route,JsonElement body)
    {
        if(!FolderMenuRoute(route))return false;
        bool bound;lock(folderMenuLeases)bound=body.TryGetProperty("requestId",out var id)&&id.ValueKind==JsonValueKind.String&&folderMenuLeases.ContainsKey(id.GetString()!);
        if(body.TryGetProperty("itemId",out _)||body.TryGetProperty("itemIds",out var selected)&&selected.GetArrayLength()>0)return bound;
        return bound||body.TryGetProperty("folder",out var folder)&&folder.ValueKind!=JsonValueKind.Null;
    }
    private void ClearFolderMenus(){lock(folderMenuLeases)folderMenuLeases.Clear();}
    private async Task<object> RouteFolderMenu(string route,JsonElement body,long epoch,CancellationToken cancellation)
    {
        string id=String(body,"requestId"),monitor=String(body,"monitorId");
        if(id.Length!=32||!id.All(Uri.IsHexDigit))throw new InvalidDataException("文件夹菜单会话无效。");
        if(route=="/menu-dismiss"){
            lock(folderMenuLeases){if(folderMenuLeases.TryGetValue(id,out var old)&&old.Monitor!=monitor)throw new InvalidDataException();folderMenuLeases.Remove(id);}
            return await contextMenu.Route(route,body,cancellation,expectedEpoch:epoch).ConfigureAwait(false);
        }
        if(body.TryGetProperty("itemId",out _)||body.TryGetProperty("itemIds",out var selected)&&selected.GetArrayLength()>0)
            throw new LayoutEditException("文件夹背景会话不能切换为所选文件菜单，请重新打开。");
        if(!body.TryGetProperty("folder",out var suppliedFolder)||suppliedFolder.ValueKind!=JsonValueKind.String||string.IsNullOrWhiteSpace(suppliedFolder.GetString())||
            !body.TryGetProperty("menuRevision",out var suppliedRevision)||!suppliedRevision.TryGetInt64(out long revision)||revision<0)
            throw new LayoutEditException("文件夹菜单来源已丢失，请重新打开。");
        string folder=suppliedFolder.GetString()!;
        bool writing=route is "/desktop-create-item" or "/desktop-clipboard-command" or "/desktop-context-invoke" or "/desktop-context-native-track";
        FolderMenuLease? lease;
        lock(folderMenuLeases)folderMenuLeases.TryGetValue(id,out lease);
        if(lease is null){
            if(route is not ("/desktop-context-open" or "/desktop-context-native-open" or "/desktop-context-locate"))
                throw new LayoutEditException("文件夹菜单已关闭，请重新打开。");
            var snapshot=await Application.Current.Dispatcher.InvokeAsync(()=>{
                contextMenu.EnsureEpoch(epoch);
                if(nativeLease is null||HasLostTakeover||!monitorBoards.TryGetValue(monitor,out var board))throw new InvalidDataException();
                return DesktopFolderContext.Capture(controller.State,board,folder,revision);
            });
            var target=await FolderSta(()=>DesktopFolderContext.Resolve(snapshot,Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory))).ConfigureAwait(false);
            lease=new(monitor,epoch,target,DateTime.UtcNow);
            lock(folderMenuLeases){
                foreach(var expired in folderMenuLeases.Where(p=>DateTime.UtcNow-p.Value.Opened>TimeSpan.FromMinutes(5)).Select(p=>p.Key).ToArray())folderMenuLeases.Remove(expired);
                while(folderMenuLeases.Count>=8)folderMenuLeases.Remove(folderMenuLeases.MinBy(p=>p.Value.Opened).Key);
                if(folderMenuLeases.TryGetValue(id,out var existing))lease=existing;else folderMenuLeases.Add(id,lease);
            }
        }
        if(lease.Monitor!=monitor||lease.Epoch!=epoch||lease.Target.Scope.Folder!=folder||lease.Target.Scope.Revision!=revision||
            DateTime.UtcNow-lease.Opened>TimeSpan.FromMinutes(5))throw new LayoutEditException("文件夹菜单来源已变化，请重新打开。");
        var scope=lease.Target;
        // A speculative full-menu worker has a different command table. A
        // virtual collection keeps its captured New table in the active lease;
        // explicit More still opens a full, equally scoped menu when chosen.
        if(scope.Virtual&&route=="/desktop-context-prefetch")return new{requestId=id,cancelled=true,compact=Array.Empty<object>(),more=Array.Empty<object>()};
        if(scope.Virtual&&route is "/desktop-context-native-open" or "/desktop-context-native-track")
            throw new LayoutEditException("虚拟大文件夹请使用当前文件夹菜单的新建或粘贴功能。");
        bool fileHeld=false,clipboardHeld=false;
        try{
            if(writing){await fileOperations.WaitAsync(cancellation).ConfigureAwait(false);fileHeld=true;}
            if(route=="/desktop-clipboard-command"){
                if(String(body,"action")!="paste")throw new InvalidDataException("文件夹背景仅接受粘贴操作。");
                await clipboardCommands.WaitAsync(cancellation).ConfigureAwait(false);clipboardHeld=true;
            }
            await Application.Current.Dispatcher.InvokeAsync(()=>{
                contextMenu.EnsureEpoch(epoch);
                if(nativeLease is null||HasLostTakeover||!monitorBoards.TryGetValue(monitor,out var board)||board!=scope.Scope.Board)throw new InvalidDataException();
                DesktopFolderContext.ValidateState(controller.State,scope.Scope,writing,controller.Store.ReadOnly,controller.FilesBusy);
            });
            using var pins=await FolderSta(scope.Hold).ConfigureAwait(false);
            var before=writing?await FolderSta(()=>DesktopFolderContext.Existing(scope)).ConfigureAwait(false):null;
            string effectiveRoute=route=="/desktop-context-native-open"?"/desktop-context-open":route;
            object request=route=="/desktop-context-native-open"?new{requestId=id,fullFileMenu=true}:body;
            var data=JsonSerializer.SerializeToElement(await contextMenu.Route(effectiveRoute,JsonSerializer.SerializeToElement(request),cancellation,
                target:scope.Directory,destination:route=="/desktop-clipboard-command"?scope.Directory:null,folderBackground:true,expectedEpoch:epoch,virtualBackground:scope.Virtual).ConfigureAwait(false));
            if(route=="/desktop-context-native-open")return new{nativeReady=!data.TryGetProperty("cancelled",out var cancelled)||cancelled.ValueKind!=JsonValueKind.True,folder,requestId=id};
            if(!writing)return data;
            var receipts=data.TryGetProperty("createdItems",out var reported)&&reported.ValueKind==JsonValueKind.Array
                ?reported.Deserialize<ShellNewItemSite.CreatedItem[]>(new JsonSerializerOptions(JsonSerializerDefaults.Web)):null;
            string[] created=data.TryGetProperty("createdPaths",out var many)?many.EnumerateArray().Select(p=>p.GetString()).OfType<string>().ToArray():
                data.TryGetProperty("createdPath",out var one)&&one.ValueKind==JsonValueKind.String?[one.GetString()!]:[];
            if(receipts is not null)created=receipts.Select(item=>item.Path).ToArray();
            bool paste=route=="/desktop-clipboard-command";
            var items=await FolderSta(()=>DesktopFolderContext.Results(scope,created,before!,paste,receipts)).ConfigureAwait(false);
            string[] keys=items.Select(DesktopGridActions.ItemKey).ToArray();
            await Application.Current.Dispatcher.InvokeAsync(()=>{
                DesktopFolderContext.CompletionBox(controller.State,scope);
                if(items.Length>0){
                    if(scope.Virtual)controller.Commit(state=>DesktopFolderContext.AttachCreated(state,scope,created,before!,paste,receipts),"已加入当前大文件夹，文件原地址保持不变。");
                }
                if(!scope.Virtual)controller.RequestWindowsFolderRefresh();
                nativeDesktop.Refresh();_ = QueueDesktopRefresh("folder-menu-command");
            });
            uint pasteCutSequence=data.TryGetProperty("pasteCutSequence",out var sequence)?sequence.GetUInt32():0;
            return new{ok=true,folder,requestId=id,keys,page="",stages=data,pasteCutSequence};
        }
        finally{
            if(writing){lock(folderMenuLeases)folderMenuLeases.Remove(id);}
            if(clipboardHeld)clipboardCommands.Release();if(fileHeld)fileOperations.Release();
        }
    }
}
