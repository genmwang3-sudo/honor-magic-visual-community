using System.Windows.Automation;

namespace MagicCommunity;
public sealed partial class CommunitySettingsWindow
{
    private System.Windows.Controls.Primitives.ToggleButton CommunityStartKeyboardToggle(ShortcutPreferences shortcuts)
    {
        return KeyboardToggle(shortcuts.Win, (current, on) => current with { Win = on });
    }
}
