using Microsoft.Win32;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Interop;

namespace MagicCommunity;

internal static class NativeSnipDialogs
{
    internal static string? ChooseSave(Window owner)
    {
        var picker=new SaveFileDialog{Title="保存截图 PNG",Filter="PNG 图像 (*.png)|*.png",DefaultExt=".png",AddExtension=true,
            OverwritePrompt=false,FileName="Magic截图-"+DateTime.Now.ToString("yyyyMMdd-HHmmssfff")+".png"};
        return picker.ShowDialog(owner)==true?picker.FileName:null;
    }
    // The native dialog disables its owner, not the other full-screen capture
    // windows. Disable precisely our sibling overlays so a blank click cannot
    // activate a topmost screenshot over the still-open file picker.
    internal sealed class Modal : IDisposable
    {
        private readonly List<(Window Window,nint Handle,bool Enabled,bool Native)> changed=[];
        private bool disposed;
        internal Modal(Window owner,IEnumerable<Window> siblings)
        {
            try
            {
                foreach(var window in siblings.Where(w=>!ReferenceEquals(w,owner)))
                {
                    nint handle=new WindowInteropHelper(window).Handle;
                    if(handle==0||!IsWindow(handle))continue;
                    var entry=(window,handle,window.IsEnabled,IsWindowEnabled(handle));changed.Add(entry);
                    window.SetCurrentValue(UIElement.IsEnabledProperty,false);EnableWindow(handle,false);
                }
                nint target=new WindowInteropHelper(owner).Handle;
                if(target!=0&&owner.Topmost)NativeSnipWindows.SetWindowPos(target,new nint(-1),0,0,0,0,0x13);
            }
            catch{Dispose();throw;}
        }
        public void Dispose()
        {
            if(disposed)return;disposed=true;
            foreach(var item in changed)
            {
                if(!item.Window.IsLoaded||!IsWindow(item.Handle))continue;
                item.Window.SetCurrentValue(UIElement.IsEnabledProperty,item.Enabled);
                EnableWindow(item.Handle,item.Native);
            }
            changed.Clear();
        }
    }
    [DllImport("user32.dll")]private static extern bool EnableWindow(nint window,bool enable);
    [DllImport("user32.dll")]private static extern bool IsWindowEnabled(nint window);
    [DllImport("user32.dll")]private static extern bool IsWindow(nint window);
}
