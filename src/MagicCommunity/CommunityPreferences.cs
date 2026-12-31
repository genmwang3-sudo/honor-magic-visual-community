using System.IO;
using System.Runtime.InteropServices;
using System.Text.Json;
using System.Text.Json.Serialization;
namespace MagicCommunity;

public enum ToolbarHideDelay { Default, Fast, Delayed }
public enum SurfaceTranslucency { Low = 0, Medium = 1, High = 2 }

public sealed class CommunityPreferences
{
    public bool InterconnectContextMenu { get; set; }
    // Preferences for requesting Windows consent. Approval itself is never persisted.
    public bool RequestWindowAccessOnStartup { get; set; } = true;
    public bool RequestHonorAccessOnStartup { get; set; } = true;
    [JsonIgnore(Condition=JsonIgnoreCondition.WhenWritingDefault)]
    public bool DesktopMenuQuickResponse { get; set; }
    internal static event Action<string,bool>? MenuResponseChanged;
    private static bool? saver;private static bool modernSaver;
    // Every subscribed window must repaint a valid event, even when another
    // window has already updated this process-wide cache for the same event.
    internal static bool AcceptPowerSetting(Guid id,int value){bool modern=id==NativePowerSubscription.Energy;if(!modern&&(id!=NativePowerSubscription.Legacy||modernSaver)||value<0||value>(modern?2:1))return false;saver=value!=0;modernSaver|=modern;return true;}
    private string iconScheme="honor-white";
    public string IconScheme{get=>iconScheme;set=>iconScheme=value=="honor-translucent"?"honor-translucent":"honor-white";}
    [JsonIgnore(Condition=JsonIgnoreCondition.WhenWritingDefault)]
    public int ToolbarPixelHeight{get;set;}
    [JsonIgnore(Condition=JsonIgnoreCondition.WhenWritingDefault)]
    public int DockPixelHeight{get;set;}
    [JsonIgnore(Condition=JsonIgnoreCondition.WhenWritingDefault)]
    public int SecondaryToolbarPixelHeight{get;set;}
    [JsonIgnore(Condition=JsonIgnoreCondition.WhenWritingDefault)]
    public int SecondaryDockPixelHeight{get;set;}
    [JsonIgnore(Condition=JsonIgnoreCondition.WhenWritingDefault)]
    public int DockHoverPercent{get;set;}
    [JsonIgnore(Condition=JsonIgnoreCondition.WhenWritingDefault)]
    public bool DockHoverYields{get;set;}
    public bool DockShowAllIcons{get;set;}
    public int DockHoverLiftPixels{get;set;}=BarSizingPreferences.DefaultDockLiftPixels;
    [JsonIgnore(Condition=JsonIgnoreCondition.WhenWritingDefault)]
    public bool ToolbarAutoHideOnMaximize{get;set;}
    [JsonIgnore(Condition=JsonIgnoreCondition.WhenWritingDefault)]
    public bool KeepToolbarOnWindowDrag { get; set; }
    [JsonIgnore(Condition=JsonIgnoreCondition.WhenWritingDefault)]
    public ToolbarHideDelay ToolbarAutoHideDelay { get; set; }
    public SurfaceTranslucency Translucency { get; set; } = SurfaceTranslucency.Medium;
    [JsonPropertyName("liquidGlass")]
    public LiquidGlassPreferences LiquidGlass { get; set; } = new();
    internal static event Action<string>? TranslucencyChanged;
    public double CornerSmoothing { get; set; } = NativeContinuousCorners.DefaultSmoothing;
    internal static event Action<string>? CornerSmoothingChanged;
    public bool ToolbarOutline{get;set;}=true;
    public bool ToolbarFloatingIslands{get;set;}=false;
    public bool ToolbarMusicPill{get;set;}=true;
    public bool ToolbarNotificationPill{get;set;}=true;
    public bool ToolbarExtensionPills{get;set;}=true;
    public bool NotificationQuietPillOnly{get;set;}=false;
    public bool DynamicCenterPill{get;set;}=false;
    public string DynamicPillStyle{get;set;}="floating";
    [JsonIgnore]
    internal bool EffectiveDynamicCenterPill=>ToolbarFloatingIslands&&DynamicCenterPill;
    public bool ToolbarAdaptiveText{get;set;}=true;
    public bool ToolbarAdaptiveBackground{get;set;}=true;
    public bool TransparentToolbar{get;set;}=false;
    public bool TransparentToolbarMask{get;set;}=false;
    public bool CollapsedFolderIconNames{get;set;}=false;
    public bool DesktopIconNames{get;set;}=true;
    public bool DesktopCorners{get;set;}=false;
    public double DesktopCornerRadius{get;set;}=0; // 0 follows the current global floating-surface radius.
    public bool DesktopIconAdaptiveText{get;set;}=true;
    // Read by the one-time migration to the native bar module configuration.
    public bool ShowPages{get;set;}=true;
    private string startMenuMode=NativeWindowsStart.Community;
    public string StartMenuMode{get=>startMenuMode;set=>startMenuMode=NativeWindowsStart.Normalize(value);}
    public bool WindowAnimations{get;set;}=true;
    private string desktopRefreshStyle="items";
    // Low-level compatibility choice; no additional settings control is needed.
    public string DesktopRefreshStyle{get=>desktopRefreshStyle;set=>desktopRefreshStyle=value=="legacy-veil"?"legacy-veil":"items";}
    public bool ReduceOnBatterySaver{get;set;}=true;
    public bool ExternalAppMemoryScheduling{get;set;}=true;
    public bool SmartAppPreload{get;set;}=true;
    public bool WorkingSetTrim{get;set;}=true;
    public bool QuickLaunchEnabled{get;set;}=true;
    public bool ClipboardHistoryEnabled{get;set;}=true;
    public bool ClipboardAutoPaste{get;set;}=true;
    public int ClipboardRetentionDays{get;set;}=0;
    public bool ClipboardClearOnExit{get;set;}=false;
    public string ClipboardSortOrder{get;set;}="recent";
    public bool ClipboardCaptureText{get;set;}=true;
    public bool ClipboardCaptureLinks{get;set;}=true;
    public bool ClipboardCaptureImages{get;set;}=true;
    public bool ClipboardCaptureFiles{get;set;}=true;
    public string SearchEngine{get;set;}="bing";
    public string CommandPaletteHotkey{get;set;}="Alt+Space";
    public string ClipboardDirectHotkey{get;set;}="Alt+V";
    public string CommandPaletteDefaultMode{get;set;}="launch";
    public bool SuppressHotkeysInFullscreen{get;set;}=true;
    [JsonIgnore(Condition=JsonIgnoreCondition.WhenWritingDefault)]
    public string LastSeenWhatsNewVersion{get;set;}="";
    public bool FolderAnimations{get;set;}=true;
    public bool DockDissolve{get;set;}=false;
    public bool DockRunningSeparator{get;set;}=true;
    public NotificationPlacementPreferences NotificationPlacement{get;set;}=new();
    public WindowMotionPreferences WindowMotion{get;set;}=new();
    private CommunityPreferences Normalize()
    {
        BarSizingPreferences.Normalize(this);
        if (!Enum.IsDefined(ToolbarAutoHideDelay)) ToolbarAutoHideDelay = ToolbarHideDelay.Default;
        if (!Enum.IsDefined(Translucency)) Translucency = SurfaceTranslucency.Medium;
        LiquidGlass ??= new();
        LiquidGlass.Normalize();
        CornerSmoothing = NativeContinuousCorners.Normalize(CornerSmoothing);
        DesktopCornerRadius = double.IsFinite(DesktopCornerRadius) ? Math.Clamp(DesktopCornerRadius, 0, 64) : 0;
        NotificationPlacement ??= new();
        NotificationPlacement.Normalize();
        WindowMotion ??= new();
        WindowMotion.Normalize();
        CommandPaletteHotkey ??= "Alt+Space";
        ClipboardDirectHotkey ??= "";
        if (CommandPaletteDefaultMode is not ("launch" or "clipboard" or "last"))
            CommandPaletteDefaultMode = "launch";
        if (DynamicPillStyle is not ("floating" or "attached"))
            DynamicPillStyle = "floating";
        if (ClipboardRetentionDays is not (0 or 1 or 7 or 30))
            ClipboardRetentionDays = 0;
        if (ClipboardSortOrder is not ("recent" or "most-used"))
            ClipboardSortOrder = "recent";
        if (SearchEngine is not ("baidu" or "bing" or "google"))
            SearchEngine = "bing";
        return this;
    }
    internal const string RelativePath="data/ui-preferences.json";
    internal static CommunityPreferences? TryLoad(string root){
        try{
            string path=Path.Combine(root,RelativePath);
            using var file=File.OpenRead(path);
            if(file.Length>16384)return null;
            return JsonSerializer.Deserialize<CommunityPreferences>(file)?.Normalize();
        }catch(Exception e)when(e is FileNotFoundException or DirectoryNotFoundException){return new();}
        catch(Exception e)when(e is IOException or JsonException or UnauthorizedAccessException){return null;}
    }
    public static CommunityPreferences Load(string root)=>TryLoad(root)??new();
    internal void SaveAppearance(AppController controller){
        var latest = TryLoad(controller.Root);
        if (latest is not null) BarSizingPreferences.Configured(latest).Apply(this);
        Save(controller);
        if (latest?.Translucency != Translucency || latest?.LiquidGlass.SameAs(LiquidGlass) != true)
            TranslucencyChanged?.Invoke(controller.Root);
        if (latest?.CornerSmoothing != CornerSmoothing) CornerSmoothingChanged?.Invoke(controller.Root);
        if (latest?.DesktopMenuQuickResponse != DesktopMenuQuickResponse)
            MenuResponseChanged?.Invoke(controller.Root,DesktopMenuQuickResponse);
    }
    public void Save(AppController controller){if(controller.Store.ReadOnly)throw new InvalidOperationException("当前配置为只读。");StateStore.AtomicWrite(Path.Combine(controller.Root,RelativePath),JsonSerializer.Serialize(Normalize()),null);controller.SetStatus("界面设置已保存。");}
    public static (bool Saver,bool Plugged) Power(){GetSystemPowerStatus(out var p);return(saver??(p.Saver==1),p.Ac==1);}
    [StructLayout(LayoutKind.Sequential)]private struct PowerStatus{public byte Ac,Flag,Percent,Saver;public uint Life,Full;}
    [DllImport("kernel32.dll")]private static extern bool GetSystemPowerStatus(out PowerStatus p);
}
