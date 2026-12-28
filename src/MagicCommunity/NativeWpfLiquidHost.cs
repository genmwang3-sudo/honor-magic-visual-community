using System.Runtime.CompilerServices;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Threading;

namespace MagicCommunity;

// One on-demand owner per WPF window. Only preference/system/size/visibility
// events invalidate the retained brush. The disabled path never invokes DWM.
internal sealed class NativeWpfLiquidHost
{
    private static readonly ConditionalWeakTable<Window,NativeWpfLiquidHost> owners=new();
    private sealed record LegacyPaint(Brush Value);
    private static readonly ConditionalWeakTable<Brush,LegacyPaint> brushOrigins=new();
    private static object? OriginalPaint(object? value)=>value is Brush paint&&brushOrigins.TryGetValue(paint,out var legacy)?legacy.Value:value;
    private static int activeOwners,retainedBrushes;
    internal static int ActiveOwners=>System.Threading.Volatile.Read(ref activeOwners);
    internal static int RetainedBrushes=>System.Threading.Volatile.Read(ref retainedBrushes);
    private readonly Window window;
    private readonly Func<Window,NativeWpfTheme,SurfaceTranslucency,Brush> background;
    private readonly Slot windowSlot;
    private Slot? contentSlot;
    private FrameworkElement? content;
    private string? root,bindingRoot;
    private double preferenceSmoothing=NativeContinuousCorners.DefaultSmoothing;
    private SurfaceTranslucency preferenceLevel=SurfaceTranslucency.Medium;
    private int optionsDirty=1;
    private NativeWpfTheme? explicitTheme;
    private bool bound,closed,refreshing,managed,genericBackdrop;
    private NativeWpfLiquidMaterial.Profile options;
    private NativeWpfLiquidMaterial.Key? key;
    private DrawingBrush? brush;
    private DispatcherOperation? queued;
    private NativePowerSubscription? power;
    private HwndSource? source;
    internal int BrushBuilds{get;private set;}
    private NativeWpfLiquidHost(Window window,Func<Window,NativeWpfTheme,SurfaceTranslucency,Brush>? background=null)
    {this.window=window;this.background=background??NativeWindowMaterial.Background;windowSlot=new(window,Window.BackgroundProperty);}
    internal static void Bind(Window window,Func<Window,NativeWpfTheme,SurfaceTranslucency,Brush>? background=null,string? preferenceRoot=null)
    {
        if(Excluded(window))return;
        var owner=owners.GetValue(window,w=>new(w,background));owner.bindingRoot=preferenceRoot??owner.bindingRoot;owner.Bind();
    }
    internal static Brush Select(Window window,NativeWpfTheme theme,SurfaceTranslucency level,bool backdrop,Brush fallback,NativeWpfLiquidMaterial.Environment? observation=null)
    {
        if(Excluded(window))return fallback;
        var owner=owners.GetValue(window,w=>new(w));
        if(!owner.refreshing){owner.explicitTheme=theme;owner.ResolveRoot();owner.EnsureOptions();}
        else owner.ResolveRoot();
        try{return owner.Choose(theme,level,backdrop,fallback,observation);}
        catch(Exception error)when(error is System.Runtime.InteropServices.COMException or InvalidOperationException or ArgumentException or OutOfMemoryException)
        {owner.ReleaseBrush();return fallback;}
    }
    private static bool Excluded(Window window)=>window.AllowsTransparency||window is CommunityWindow{UseSharedWindowMaterial:false};
    internal static void ContentChanged(Window window){if(owners.TryGetValue(window,out var owner))owner.Queue();}
    private void ResolveRoot()
    {
        string? next=bindingRoot??(window as CommunityWindow)?.AppearanceRoot??(window.Owner as CommunityWindow)?.AppearanceRoot??NativeContinuousCorners.DefaultRoot;
        if(!StringComparer.OrdinalIgnoreCase.Equals(next,root)){root=next;ReadOptions();}
    }
    private void EnsureOptions(){if(System.Threading.Volatile.Read(ref optionsDirty)!=0)ReadOptions();}
    private void ReadOptions()
    {
        System.Threading.Interlocked.Exchange(ref optionsDirty,0);
        var preferences=root is null?null:CommunityPreferences.Load(root);
        options=NativeWpfLiquidMaterial.Profile.From(preferences?.LiquidGlass);
        preferenceLevel=preferences?.Translucency??SurfaceTranslucency.Medium;
        preferenceSmoothing=NativeContinuousCorners.Normalize(preferences?.CornerSmoothing??NativeContinuousCorners.DefaultSmoothing);
    }
    private void Bind()
    {
        if(bound||closed)return;bound=true;System.Threading.Interlocked.Increment(ref activeOwners);ResolveRoot();EnsureOptions();
        window.Closed+=Closed;window.IsVisibleChanged+=Visible;window.SizeChanged+=SizeChanged;
        CommunityPreferences.TranslucencyChanged+=Preference;
        CommunityPreferences.CornerSmoothingChanged+=Preference;
        Refresh();
    }
    private static DependencyProperty? BackgroundProperty(FrameworkElement value)=>value switch{
        Border=>Border.BackgroundProperty,Panel=>Panel.BackgroundProperty,Control=>Control.BackgroundProperty,_=>null};
    private void ResolveContent()
    {
        if(ReferenceEquals(content,window.Content))return;
        contentSlot?.Restore();contentSlot=null;
        if(content is not null)content.SizeChanged-=SizeChanged;
        content=window.Content as FrameworkElement;
        if(content is not null){content.SizeChanged+=SizeChanged;if(BackgroundProperty(content) is {} property)contentSlot=new(content,property);}
        ReleaseBrush();
    }
    private void Preference(string changedRoot)
    {
        if(!closed&&StringComparer.OrdinalIgnoreCase.Equals(root,changedRoot))
        {System.Threading.Interlocked.Exchange(ref optionsDirty,1);Queue();}
    }
    private void Queue()
    {
        if(closed)return;
        if(!window.Dispatcher.CheckAccess()){_ = window.Dispatcher.InvokeAsync(()=>Queue());return;}
        if(queued?.Status==DispatcherOperationStatus.Pending)return;
        queued=window.Dispatcher.InvokeAsync(()=>{queued=null;if(!closed)Refresh();},DispatcherPriority.Loaded);
    }
    private void SizeChanged(object sender,SizeChangedEventArgs args)=>Queue();
    private void Visible(object sender,DependencyPropertyChangedEventArgs args)=>Refresh();
    private IntPtr Message(IntPtr h,int message,IntPtr w,IntPtr l,ref bool handled)
    {if(message is 0x1a or 0x218 or 0x31a or 0x31e or 0x320 or 0x2e0)Queue();return IntPtr.Zero;}
    private void TierChanged(object? sender,EventArgs args)=>Queue();
    private void Subscriptions(bool enabled)
    {
        if(enabled&&power is null)
        {
            var handle=new WindowInteropHelper(window).Handle;
            if(handle==IntPtr.Zero)return;
            source=HwndSource.FromHwnd(handle);source?.AddHook(Message);
            power=new(window,()=>Queue());RenderCapability.TierChanged+=TierChanged;
        }
        else if(!enabled&&power is not null)
        {
            power.Dispose();power=null;source?.RemoveHook(Message);source=null;RenderCapability.TierChanged-=TierChanged;
        }
    }
    private NativeWpfTheme Theme()
    {
        if(explicitTheme is not null)return explicitTheme;
        // Older utility windows have deliberately fixed dark text/light paint;
        // do not change their palette merely because the OS uses a dark theme.
        Brush? original=contentSlot?.Original as Brush??windowSlot.Original as Brush;
        if(original is SolidColorBrush solid&&solid.Color.A>127)
            return new NativeWpfTheme((solid.Color.R*.2126+solid.Color.G*.7152+solid.Color.B*.0722)<128);
        // Unstyled first-run/OpenWith dialogs use system black text even when
        // the OS chooses dark apps. Keep their actual foreground readable.
        return window.Foreground is SolidColorBrush ink
            ?new NativeWpfTheme((ink.Color.R*.2126+ink.Color.G*.7152+ink.Color.B*.0722)>=128):new NativeWpfTheme(false);
    }
    private void Refresh()
    {
        if(closed||refreshing||!bound)return;
        ResolveRoot();EnsureOptions();ResolveContent();
        bool visible=window.IsVisible;
        Subscriptions(options.Enabled&&visible);
        if(!options.Enabled||!visible||Excluded(window)){Subscriptions(false);Restore();return;}
        windowSlot.Capture(brush);contentSlot?.Capture(brush);
        var theme=Theme();var level=preferenceLevel;
        try
        {
            refreshing=true;
            genericBackdrop|=explicitTheme is null;
            Brush savedWindow=window.Background;
            Brush material;
            try{material=background(window,theme,level);}
            finally{window.SetCurrentValue(Window.BackgroundProperty,savedWindow);}
            // Select() supplies a liquid brush only after the existing backdrop
            // policy succeeded. Failures keep the original readable surfaces.
            if(!ReferenceEquals(material,brush)||brush is null){Restore();return;}
            bool fillsClient=content is not null&&content.Margin==new Thickness()&&
                content.HorizontalAlignment==HorizontalAlignment.Stretch&&content.VerticalAlignment==VerticalAlignment.Stretch;
            if(fillsClient&&contentSlot is not null)
            {windowSlot.Apply(Brushes.Transparent);contentSlot.Apply(material);}
            else
            {windowSlot.Apply(material);contentSlot?.Apply(Brushes.Transparent);}
            managed=true;
        }
        catch(Exception error)when(error is System.Runtime.InteropServices.COMException or InvalidOperationException or ArgumentException or OutOfMemoryException)
        {Restore();}
        finally{refreshing=false;}
    }
    private Brush Choose(NativeWpfTheme theme,SurfaceTranslucency level,bool backdrop,Brush fallback,NativeWpfLiquidMaterial.Environment? observation)
    {
        if(!options.Enabled)return fallback;
        var environment=observation??new NativeWpfLiquidMaterial.Environment(backdrop,SystemParameters.HighContrast,SystemParameters.IsRemoteSession,
            CommunityPreferences.Power().Saver,NativeWpfTheme.Personalization("EnableTransparency",1)!=0,
            (RenderCapability.Tier>>16)>0&&RenderOptions.ProcessRenderMode!=System.Windows.Interop.RenderMode.SoftwareOnly,window.IsVisible);
        if(!environment.Supports(level)){ReleaseBrush();return fallback;}
        var surface=content??window.Content as FrameworkElement;
        Size size=surface is not null&&surface.Margin==new Thickness()?surface.RenderSize:new Size((surface?.ActualWidth??window.ActualWidth)+(surface?.Margin.Left??0)+(surface?.Margin.Right??0),
            (surface?.ActualHeight??window.ActualHeight)+(surface?.Margin.Top??0)+(surface?.Margin.Bottom??0));
        if(size.Width<=0||size.Height<=0)return fallback;
        CornerRadius radius=surface is not null&&surface.Margin==new Thickness()
            ?surface is Border border?border.CornerRadius:new(NativeContinuousCorners.SurfaceRadius(surface)):new(0);
        var next=new NativeWpfLiquidMaterial.Key(size,radius,NativeContinuousCorners.PathsSupported?(window is CommunityWindow?NativeContinuousCorners.GetSmoothing(surface??window):preferenceSmoothing):0,theme.Dark,level,options);
        if(key!=next||brush is null)
        {ReleaseBrush();brush=NativeWpfLiquidMaterial.Create(next);brushOrigins.Add(brush,new(fallback));key=next;++BrushBuilds;System.Threading.Interlocked.Increment(ref retainedBrushes);}
        return brush;
    }
    private void Restore()
    {
        if(managed||genericBackdrop)
        {
            if(genericBackdrop)NativeWindowMaterial.ResetBackdrop(window);
            contentSlot?.Restore();windowSlot.Restore();managed=genericBackdrop=false;
        }
        ReleaseBrush();
    }
    private void ReleaseBrush(){if(brush is not null)System.Threading.Interlocked.Decrement(ref retainedBrushes);brush=null;key=null;}
    private void Closed(object? sender,EventArgs args)
    {
        if(closed)return;closed=true;queued?.Abort();queued=null;Subscriptions(false);
        if(content is not null)content.SizeChanged-=SizeChanged;content=null;contentSlot=null;
        window.Closed-=Closed;window.IsVisibleChanged-=Visible;window.SizeChanged-=SizeChanged;
        CommunityPreferences.TranslucencyChanged-=Preference;CommunityPreferences.CornerSmoothingChanged-=Preference;
        ReleaseBrush();owners.Remove(window);System.Threading.Interlocked.Decrement(ref activeOwners);
    }
    private sealed class Slot(DependencyObject owner,DependencyProperty property)
    {
        private object? applied;
        internal object? Original{get;private set;}=OriginalPaint(owner.GetValue(property));
        internal void Capture(Brush? material){var current=owner.GetValue(property);if(!ReferenceEquals(current,applied)&&(material is null||!ReferenceEquals(current,material)))Original=OriginalPaint(current);}
        internal void Apply(object value){owner.SetCurrentValue(property,value);applied=value;}
        internal void Restore(){if(applied is not null&&ReferenceEquals(owner.GetValue(property),applied))owner.SetCurrentValue(property,Original);applied=null;}
    }
}
