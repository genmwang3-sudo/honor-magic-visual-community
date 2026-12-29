using System.Windows.Threading;
namespace MagicCommunity;
// The transaction does not depend on a Windows desktop or a visible chooser.
// Production uses the existing UI dispatcher; isolated checks supply inert UI.
internal interface IVirtualFolderDirectoryInteraction
{
    Task<T> Invoke<T>(Func<T> action);
    string? Choose(Box snapshot);
    Task<VirtualFolderDirectory.Plan> Read(string path,CancellationToken cancellation);
}
internal static class VirtualFolderDirectoryCommand
{
    private sealed class Interaction(Dispatcher dispatcher):IVirtualFolderDirectoryInteraction
    {
        public async Task<T> Invoke<T>(Func<T> action)=>await dispatcher.InvokeAsync(action);
        public string? Choose(Box box)=>VirtualFolderDirectoryDialog.Show(box);
        public Task<VirtualFolderDirectory.Plan> Read(string path,CancellationToken cancellation)=>Task.Run(()=>VirtualFolderDirectory.Prepare(path),cancellation);
    }
    internal static Task<object> Execute(AppController controller,Dispatcher ui,string board,string folder,long revision,bool clear,Func<bool> active,CancellationToken cancellation)
        =>Run(controller,new Interaction(ui),board,folder,revision,clear,active,cancellation);
    internal static async Task<object> Run(AppController controller,IVirtualFolderDirectoryInteraction ui,string board,string folder,long revision,bool clear,Func<bool> active,CancellationToken cancellation)
    {
        var snapshot=await ui.Invoke(()=>{
            cancellation.ThrowIfCancellationRequested();
            if(!active())throw new LayoutEditException("桌面接管已变化，请重新打开菜单。");
            var original=VirtualFolderDirectory.Require(controller.State,board,folder,revision,controller.Store.ReadOnly,controller.FilesBusy);
            return FolderSort.Copy(original);
        }).ConfigureAwait(false);
        if(clear){
            await ui.Invoke(()=>{cancellation.ThrowIfCancellationRequested();if(!active())throw new LayoutEditException("桌面接管已变化。");controller.ChangeVirtualFolderDirectory(revision,board,folder,null);return true;}).ConfigureAwait(false);
            return new{ok=true};
        }
        string? path=await ui.Invoke(()=>{
            cancellation.ThrowIfCancellationRequested();
            if(!active())throw new LayoutEditException("桌面接管已变化，请重新打开菜单。");
            VirtualFolderDirectory.Require(controller.State,board,folder,revision,controller.Store.ReadOnly,controller.FilesBusy);
            return ui.Choose(snapshot);
        }).ConfigureAwait(false);
        if(path is null)return new{ok=true,cancelled=true};
        cancellation.ThrowIfCancellationRequested();
        var plan=await ui.Read(path,cancellation).ConfigureAwait(false);
        cancellation.ThrowIfCancellationRequested();
        await ui.Invoke(()=>{cancellation.ThrowIfCancellationRequested();if(!active())throw new LayoutEditException("读取期间桌面接管已变化。");controller.ChangeVirtualFolderDirectory(revision,board,folder,plan);return true;}).ConfigureAwait(false);
        return new{ok=true};
    }
}
