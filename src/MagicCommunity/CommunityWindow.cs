using System.Windows;

namespace MagicCommunity;

// Default base for community-owned user windows. No thread/global window hook.
public class CommunityWindow : Window
{
    internal string? AppearanceRoot { get; set; }
    internal bool UseSharedWindowMaterial { get; set; } = true;
    protected override void OnContentChanged(object oldContent,object newContent)
    {
        base.OnContentChanged(oldContent,newContent);
        NativeWpfLiquidHost.ContentChanged(this);
    }
    public CommunityWindow()
    {
        Loaded += (_, _) => { NativeContinuousCorners.Bind(this,AppearanceRoot);if (Content is FrameworkElement surface) NativeContour.Attach(surface); NativeWpfLiquidHost.Bind(this); };
        SourceInitialized += (_, _) => {
            if (WindowStyle != WindowStyle.None) NativeWindowCaption.HideIcon(this);
        };
    }
}
