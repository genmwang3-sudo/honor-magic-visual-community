namespace MagicCommunity;
public sealed partial class AppController
{
    internal void ChangeVirtualFolderDirectory(long revision,string board,string folder,VirtualFolderDirectory.Plan? plan)
    {
        VirtualFolderDirectory.Require(State,board,folder,revision,Store.ReadOnly,FilesBusy);
        CommitCollection(state=>{
            if(plan is null)VirtualFolderDirectory.Clear(state,board,folder,revision);
            else VirtualFolderDirectory.Bind(state,board,folder,revision,plan);
        },plan is null?"已返回桌面收纳，原成员已恢复；实际目录及文件保持原位。":"已关联目录；原收纳成员已完整保留，可随时返回桌面收纳。",directoryBindingFolderId:folder);
    }
}
