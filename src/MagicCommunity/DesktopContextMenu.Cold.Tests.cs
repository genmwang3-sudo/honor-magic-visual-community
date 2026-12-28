using System.Text;

namespace MagicCommunity;

public sealed partial class DesktopContextMenu
{
    // Only an exported test copy calls this instead of `new DesktopContextMenu`.
    // No fixture command or environment switch is added to the product worker.
    internal static DesktopContextMenu OwnedColdWorkerMenu()
    {
        var desktop=new StringBuilder(256);
        if(!TimingObjectInfo(TimingThreadDesktop(TimingThreadId()),2,desktop,512,out _)||
            !desktop.ToString().StartsWith("Magic.Menu.Timing.",StringComparison.Ordinal))throw new InvalidOperationException("Owned private desktop required.");
        var provider=new TimingProvider{QueryDelay=0,VerbDelay=0,InitDelay=0,ChildBitmap=false,RootLabel="New"};
        var menu=new DesktopContextMenu{timingProvider=()=>provider};
        menu.newIcons.UseOwnedProvider(Environment.GetEnvironmentVariable("MAGIC_OWNED_MENU_LEGACY")=="1");
        return menu;
    }
}
