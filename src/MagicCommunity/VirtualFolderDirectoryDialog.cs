using System.IO;
using System.Windows;
using System.Windows.Controls;
using Microsoft.Win32;
namespace MagicCommunity;
internal static class VirtualFolderDirectoryDialog
{
    internal static string? Show(Box folder)
    {
        var window=new CommunityWindow{Title="指定文件夹地址",Width=560,SizeToContent=SizeToContent.Height,ResizeMode=ResizeMode.NoResize,WindowStartupLocation=WindowStartupLocation.CenterScreen,ShowInTaskbar=false};
        var panel=new StackPanel{Margin=new Thickness(20)};
        panel.Children.Add(new TextBlock{Text=folder.SourceDirectory is {} current?"当前-"+current:"当前-桌面",TextWrapping=TextWrapping.Wrap});
        int retained=folder.DirectoryLink?.OriginalItems.Count??folder.Items.Count;
        panel.Children.Add(new TextBlock{Text=$"选择或输入实际文件夹的完整路径。原有 {retained} 个收纳项将完整保留，可随时返回桌面收纳；不会移动、复制或删除任何文件。",TextWrapping=TextWrapping.Wrap,Margin=new Thickness(0,10,0,8)});
        var input=new TextBox{Text=folder.SourceDirectory??"",MaxLength=32768,Padding=new Thickness(5)};panel.Children.Add(input);
        var error=new TextBlock{TextWrapping=TextWrapping.Wrap,Margin=new Thickness(0,6,0,0)};panel.Children.Add(error);
        var buttons=new StackPanel{Orientation=Orientation.Horizontal,HorizontalAlignment=HorizontalAlignment.Right,Margin=new Thickness(0,12,0,0)};
        Button Button(string text)=>new(){Content=text,Padding=new Thickness(14,6,14,6),Margin=new Thickness(8,0,0,0)};
        var browse=Button("选择文件夹…");browse.Click+=(_,_)=>{try{var picker=new OpenFolderDialog{Title="选择要显示的实际文件夹",Multiselect=false};if(picker.ShowDialog(window)==true)input.Text=picker.FolderName;}catch(Exception e)when(e is IOException or UnauthorizedAccessException or ArgumentException){error.Text="无法选择该目录，请检查权限后重试。";}};
        var cancel=Button("取消");cancel.IsCancel=true;var confirm=Button("确认关联");confirm.IsDefault=true;
        confirm.Click+=(_,_)=>{if(string.IsNullOrWhiteSpace(input.Text)){error.Text="请输入实际文件夹路径。";return;}window.DialogResult=true;};
        buttons.Children.Add(browse);buttons.Children.Add(cancel);buttons.Children.Add(confirm);panel.Children.Add(buttons);window.Content=panel;
        window.Loaded+=(_,_)=>{input.Focus();input.SelectAll();};
        return window.ShowDialog()==true?input.Text.Trim():null;
    }
}
