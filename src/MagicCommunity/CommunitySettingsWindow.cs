using System.Diagnostics;
using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Media.Animation;
using System.Windows.Media.Imaging;
namespace MagicCommunity;
// An on-demand WPF settings window, following the existing v0.3 native architecture.
public sealed partial class CommunitySettingsWindow : CommunityWindow
{
    private const string SettingsWindowProperty="MagicCommunity.SettingsWindow";
    private readonly AppController controller;
    private readonly CommunityPreferences preferences;
    private readonly StackPanel pane=new();
    private readonly StackPanel navigation=new();
    private readonly ScrollViewer contentScroll = new();
    private ControlTemplate? checkedTemplate, uncheckedTemplate;
    private bool? compactNavigation;
    private readonly Border navigationHover = new NativeSmoothBorder() { CornerRadius = new(NativeWpfTheme.ControlRadius) };
    private readonly Border navigationSelected = new NativeSmoothBorder() { CornerRadius = new(NativeWpfTheme.ControlRadius) };
    private readonly Grid navigationSelection = new();
    private Button? navigationPointer;
    private static readonly (string Name, string Icon)[] Pages =
    [
        ("桌面", "monitor"), ("外观", "palette"), ("动效", "square-activity"), ("通知与提示", "bell"),
        ("省电", "battery-charging"), ("互联", "link-2"), ("插件", "blocks"), ("账号", "circle-user-round"), ("关于", "info")
    ];
    private readonly ControlTemplate flatButton = CommunitySettingsPresentation.FlatActionTemplate(typeof(Button));
    private bool dark;
    private readonly bool gallery;
    private Brush ink,muted,surface,back,divider;
    private Border? sidebar, accountPortrait;
    private NativePowerSubscription? powerSubscription;
    private string page="桌面";
    private bool savingToggle;
    private string memoryStatus="正在检测…",memoryCleanResult="";
    private long memoryProbedAt;private bool memoryProbing,memoryCleaning;
    private const long MemoryProbeIntervalMs=15_000;
    private bool closingWithMotion;
    private bool closeReady;
    private nint settingsRoleWindow;
    internal bool ClosePending=>closingWithMotion;
    internal Func<nint, Task>? OpenDesktopIconSettings { get; init; }
    internal Func<nint, Task?>? PrepareCloseMotion { get; init; }
    private long motionUntil;
    private System.Windows.Threading.DispatcherTimer? deferredRender;
    private bool MotionAllowed=>preferences.WindowAnimations&&!CommunityPreferences.Power().Saver&&!SystemParameters.HighContrast&&SystemParameters.ClientAreaAnimation;
    private void RequestRender(){
        if(Environment.TickCount64>=motionUntil){Render();return;}
        if(deferredRender is null){deferredRender=new(System.Windows.Threading.DispatcherPriority.Background,Dispatcher);deferredRender.Tick+=(_,_)=>{deferredRender.Stop();Render();};}
        deferredRender.Stop();deferredRender.Interval=TimeSpan.FromMilliseconds(Math.Max(1,motionUntil-Environment.TickCount64));deferredRender.Start();
    }
    public CommunitySettingsWindow(AppController controller,bool? theme=null)
        : this(controller,theme,theme.HasValue?UnavailableInterconnectSettingsBackend.Instance:InterconnectExplorer.ForController(controller)) { }
    internal CommunitySettingsWindow(AppController controller,bool? theme,IInterconnectSettingsBackend interconnectBackend)
    {
        AppearanceRoot=controller.Root;
        interconnect=new(interconnectBackend,Dispatcher);
        interconnect.Changed+=InterconnectChanged;
        IsVisibleChanged+=(_,_)=>UpdateInterconnectVisibility();
        this.controller=controller;gallery=theme.HasValue;preferences=CommunityPreferences.Load(controller.Root);
        var palette=new NativeWpfTheme(theme);
        back=palette.MaterialBackground(SurfaceTranslucency.Low);
        ApplyPalette(palette);
        Title="Magic 视界社区版设置";
        AutomationProperties.SetName(this,Title);
        using var applicationIcon=typeof(CommunitySettingsWindow).Assembly.GetManifestResourceStream("MagicCommunity.ApplicationIcon.ico");
        if(applicationIcon is not null)Icon=BitmapFrame.Create(applicationIcon,BitmapCreateOptions.None,BitmapCacheOption.OnLoad);
        MinWidth=660; MinHeight=440;
        Width=Math.Clamp(SystemParameters.WorkArea.Width - 48, MinWidth, 1100);
        Height=Math.Clamp(SystemParameters.WorkArea.Height - 56, MinHeight, 740);
        UseLayoutRounding=true;Foreground=ink;Background=Brushes.Transparent;WindowStartupLocation=WindowStartupLocation.CenterScreen;
        var root=new DockPanel{Background=back}; Content=root;
        var side=new Border { Background=RailBrush(), BorderBrush=divider, BorderThickness=new(0,0,1,0), Padding=new(8,14,8,14) };
        DockPanel.SetDock(side,Dock.Left);root.Children.Add(side);sidebar=side;
        var navigationHost = new Grid
        {
            Background = Brushes.Transparent, ClipToBounds = true, VerticalAlignment = VerticalAlignment.Top
        };
        side.Child = navigationHost;
        foreach (var film in new FrameworkElement[] { navigationHover, navigationSelection })
        {
            film.VerticalAlignment = VerticalAlignment.Top;
            film.IsHitTestVisible = false;
            film.Opacity = 0;
            film.RenderTransform = new TranslateTransform();
            navigationHost.Children.Add(film);
        }
        navigationSelection.Children.Add(navigationSelected);
        var navigationMarker = new NativeSmoothBorder
        {
            Width = 4, Height = 22,
            HorizontalAlignment = HorizontalAlignment.Left, VerticalAlignment = VerticalAlignment.Center,
            CornerRadius = new(2)
        };
        navigationMarker.SetResourceReference(Border.BackgroundProperty, NativeWpfTheme.AccentKey(dark));
        navigationSelection.Children.Add(navigationMarker);
        navigationHost.Children.Add(navigation);
        // Button gaps belong to the rail. Crossing them must not retarget the
        // hover animation to the focused row between two pointer hits.
        navigationHost.MouseLeave += (_, _) => SetNavigationPointer(null);
        navigation.SizeChanged += (_, _) => UpdateNavigationFeedback(false);
        navigation.Loaded += (_, _) => UpdateNavigationFeedback(false);
        var navigationButton = CommunitySettingsPresentation.FlatActionTemplate(typeof(Button), rowFeedback: false);
        foreach (var (label, icon) in Pages)
        {
            var content = new StackPanel { Orientation = Orientation.Horizontal };
            var glyph = CommunityLucideIcon.Create(icon);
            content.Children.Add(glyph);
            content.Children.Add(new TextBlock { Text = label, VerticalAlignment = VerticalAlignment.Center });
            var button = new Button
            {
                Content = content, Tag = label, Template = navigationButton, FontSize = SettingsType.Body,
                Background = Brushes.Transparent,
                MinHeight = 40, Margin = new(0, 2, 0, 2), ToolTip = label,
                VerticalContentAlignment = VerticalAlignment.Center,
                HorizontalContentAlignment = HorizontalAlignment.Left
            };
            AutomationProperties.SetName(button, label);
            AutomationProperties.SetAutomationId(button, "settings-page-" + icon);
            button.Click += (_, _) => Navigate(label);
            button.MouseEnter += (_, _) => SetNavigationPointer(button);
            button.IsKeyboardFocusWithinChanged += (_, _) =>
            {
                if (navigationPointer is null) UpdateNavigationHover(true);
            };
            navigation.Children.Add(button);
        }
        contentScroll.VerticalScrollBarVisibility=ScrollBarVisibility.Visible;
        contentScroll.HorizontalScrollBarVisibility=ScrollBarVisibility.Disabled;
        contentScroll.Content=pane;
        contentScroll.Resources.Add(typeof(ScrollBar),SettingsScrollBarStyle());
        root.Children.Add(contentScroll);
        SetNavigationWidth(Width);
        root.SizeChanged += (_,e) => { if(e.WidthChanged) SetNavigationWidth(e.NewSize.Width); };
        SourceInitialized+=(_,_)=>{
            var handle=new WindowInteropHelper(this).Handle;
            if(!gallery){SetPropW(handle,SettingsWindowProperty,(nint)1);settingsRoleWindow=handle;CommunitySettingsDock.Register(handle,controller.Root);}
            powerSubscription=new(this,()=>{ ApplyMaterial(); Render(); });
            HwndSource.FromHwnd(handle)?.AddHook(ThemeMessage);
            ApplyMaterial();
        };
        Activated += (_, _) => { RefreshStartup(); Render(); };
        RefreshStartup();
        NativeWindowMaterial.WatchPreference(this, controller.Root, ApplyMaterial);
        controller.Changed += Changed;
        if (!gallery) controller.WindowAccessChanged += WindowAccessChanged;
        if (!gallery) controller.AccountAvatarChanged += UpdateAccountPortrait;
        Closed += (_, _) =>
        {
            CommunitySettingsDock.Forget(settingsRoleWindow);settingsRoleWindow=0;
            controller.Changed -= Changed;
            controller.WindowAccessChanged -= WindowAccessChanged;
            controller.AccountAvatarChanged -= UpdateAccountPortrait;
            powerSubscription?.Dispose();
            deferredRender?.Stop();
            DisposeInterconnect();
        };
        Render();
    }
    protected override void OnClosing(System.ComponentModel.CancelEventArgs e)
    {
        base.OnClosing(e);
        if (e.Cancel || closeReady || gallery || !IsVisible || !IsActive || WindowState == WindowState.Minimized ||
            Dispatcher.HasShutdownStarted || !MotionAllowed) return;
        if (closingWithMotion)
        {
            e.Cancel = true;
            return;
        }
        if (PrepareCloseMotion?.Invoke(new WindowInteropHelper(this).Handle) is not { } preparation) return;
        e.Cancel = true;
        closingWithMotion = true;
        _ = CloseAfterPreparation(preparation);
    }
    private async Task CloseAfterPreparation(Task preparation)
    {
        try { await preparation; }
        finally
        {
            // Complete the regular WPF close after the original Closing event has returned.
            if (!Dispatcher.HasShutdownStarted && IsLoaded)
            {
                _ = Dispatcher.BeginInvoke(new Action(() =>
                {
                    closingWithMotion = false;
                    if (!IsLoaded || !IsVisible || Dispatcher.HasShutdownStarted) return;
                    closeReady = true;
                    try { Close(); }
                    finally { closeReady = false; }
                }));
            }
        }
    }
    // Only the rail changes at the breakpoint. Keep the live pane, its focus,
    // text drafts and scroll position while the user resizes the window.
    private void SetNavigationWidth(double width)
    {
        bool compact = width < 860;
        if (compactNavigation == compact || sidebar is null) return;
        compactNavigation = compact;
        sidebar.Width = compact ? 56 : 196;
        double inset = compact ? 20 : 30;
        contentScroll.Padding = new(inset);
        foreach (Button button in navigation.Children)
        {
            button.Padding = compact ? new(0) : new(14,0,10,0);
            button.HorizontalContentAlignment = compact ? HorizontalAlignment.Center : HorizontalAlignment.Left;
            var content = (StackPanel)button.Content;
            ((FrameworkElement)content.Children[0]).Margin = new(0,0,compact ? 0 : 12,0);
            content.Children[1].Visibility = compact ? Visibility.Collapsed : Visibility.Visible;
        }
    }

    private static Brush ShellTint(byte a, byte r, byte g, byte b)
    {
        var brush = new SolidColorBrush(Color.FromArgb(a,r,g,b));
        brush.Freeze();
        return brush;
    }
    private Brush RailBrush() => SystemParameters.HighContrast ? SystemColors.WindowBrush :
        dark ? ShellTint(120,17,22,29) : ShellTint(70,208,220,234);

    [System.Diagnostics.CodeAnalysis.MemberNotNull(nameof(ink),nameof(muted),nameof(surface),nameof(divider))]
    private void ApplyPalette(NativeWpfTheme palette)
    {
        palette.Apply(this);
        FontSize = SettingsType.Body;
        dark = palette.Dark;
        checkedTemplate = uncheckedTemplate = null;
        if (SystemParameters.HighContrast)
        {
            ink = muted = divider = SystemColors.WindowTextBrush;
            surface = SystemColors.WindowBrush;
        }
        else
        {
            muted = dark ? ShellTint(255,193,197,205) : ShellTint(255,81,87,98);
            surface = dark ? ShellTint(255,44,45,49) : Brushes.White;
            ink = palette.Ink;
            divider = palette.Divider;
        }
        navigationHover.Background = SystemParameters.HighContrast ? Brushes.Transparent :
            dark ? ShellTint(17,255,255,255) : ShellTint(11,16,32,74);
        navigationSelected.Background = SystemParameters.HighContrast ? Brushes.Transparent :
            dark ? ShellTint(28,255,255,255) : ShellTint(19,16,32,74);
        Resources[CommunitySettingsPresentation.HoverBrush] = navigationHover.Background;
        if (navigationSelection.Children.Count > 1 && navigationSelection.Children[1] is Border marker)
            marker.SetResourceReference(Border.BackgroundProperty, NativeWpfTheme.AccentKey(dark));
    }
    private IntPtr ThemeMessage(IntPtr h,int message,IntPtr w,IntPtr l,ref bool handled)
    {
        if(gallery)return IntPtr.Zero; // Explicit preview palette must not follow the machine theme.
        if(message==0x82){RemovePropW(h,SettingsWindowProperty);CommunitySettingsDock.Forget(h);} // WM_NCDESTROY
        if(message is 0x1a or 0x218 or 0x31a or 0x320)
        {
            var palette=new NativeWpfTheme();
            ApplyPalette(palette);
            ApplyMaterial();
            if(sidebar is not null){sidebar.Background=RailBrush();sidebar.BorderBrush=divider;}
            RequestRender();
        }
        return IntPtr.Zero;
    }
    private void ApplyMaterial()
    {
        back=NativeWindowMaterial.Background(this,new NativeWpfTheme(dark),preferences.Translucency);
        if(Content is DockPanel root)root.Background=SystemParameters.HighContrast ? SystemColors.WindowBrush : back;
    }
    [System.Runtime.InteropServices.DllImport("user32.dll",CharSet=System.Runtime.InteropServices.CharSet.Unicode,ExactSpelling=true)]
    private static extern bool SetPropW(nint hwnd,string name,nint value);
    [System.Runtime.InteropServices.DllImport("user32.dll",CharSet=System.Runtime.InteropServices.CharSet.Unicode,ExactSpelling=true)]
    private static extern nint RemovePropW(nint hwnd,string name);
    private TextBlock Text(string s,double size,Brush? color=null)=>new(){Text=s,FontSize=size,Foreground=color??ink,VerticalAlignment=VerticalAlignment.Center,TextWrapping=TextWrapping.Wrap};
    // Same neutral 3-DIP rounded thumb as the native top-bar menus. Keep the
    // original 12-DIP slot, Track commands and keyboard/wheel semantics.
    internal static Style SettingsScrollBarStyle()=> (Style)System.Windows.Markup.XamlReader.Parse("""
        <Style xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"
               xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml" TargetType="{x:Type ScrollBar}">
          <Setter Property="Width" Value="12"/><Setter Property="Focusable" Value="False"/>
          <Setter Property="Foreground" Value="{Binding Foreground, RelativeSource={RelativeSource AncestorType={x:Type Window}}}"/>
          <Setter Property="Template"><Setter.Value><ControlTemplate TargetType="{x:Type ScrollBar}">
            <Track x:Name="PART_Track" IsDirectionReversed="True" Minimum="{TemplateBinding Minimum}"
                   Maximum="{TemplateBinding Maximum}" Value="{TemplateBinding Value}"
                   ViewportSize="{TemplateBinding ViewportSize}" Orientation="{TemplateBinding Orientation}">
              <Track.DecreaseRepeatButton><RepeatButton Command="ScrollBar.PageUpCommand" Focusable="False">
                <RepeatButton.Template><ControlTemplate><Border Background="Transparent"/></ControlTemplate></RepeatButton.Template>
              </RepeatButton></Track.DecreaseRepeatButton>
              <Track.Thumb><Thumb MinHeight="24" Focusable="False"><Thumb.Template><ControlTemplate TargetType="{x:Type Thumb}">
                <Grid Background="Transparent"><Border x:Name="Ink" Width="3" HorizontalAlignment="Center" CornerRadius="1.5"
                  Background="{Binding Foreground, RelativeSource={RelativeSource AncestorType={x:Type ScrollBar}}}" Opacity=".25"/></Grid>
                <ControlTemplate.Triggers>
                  <DataTrigger Binding="{Binding IsMouseOver,RelativeSource={RelativeSource AncestorType={x:Type ScrollBar}}}" Value="True"><Setter TargetName="Ink" Property="Width" Value="6"/><Setter TargetName="Ink" Property="CornerRadius" Value="3"/><Setter TargetName="Ink" Property="Opacity" Value=".43"/></DataTrigger>
                  <Trigger Property="IsDragging" Value="True"><Setter TargetName="Ink" Property="Width" Value="6"/><Setter TargetName="Ink" Property="CornerRadius" Value="3"/><Setter TargetName="Ink" Property="Opacity" Value=".43"/></Trigger>
                  <DataTrigger Binding="{Binding Source={x:Static SystemParameters.HighContrast}}" Value="True"><Setter TargetName="Ink" Property="Opacity" Value="1"/></DataTrigger>
                </ControlTemplate.Triggers>
              </ControlTemplate></Thumb.Template></Thumb></Track.Thumb>
              <Track.IncreaseRepeatButton><RepeatButton Command="ScrollBar.PageDownCommand" Focusable="False">
                <RepeatButton.Template><ControlTemplate><Border Background="Transparent"/></ControlTemplate></RepeatButton.Template>
              </RepeatButton></Track.IncreaseRepeatButton>
            </Track>
          </ControlTemplate></Setter.Value></Setter>
        </Style>
        """);
    private void Changed(){if(!savingToggle)Dispatcher.BeginInvoke(new Action(RequestRender));}
    private Border Divider() => CommunitySettingsPresentation.Divider(divider);

    private StackPanel Group(string label, string icon)
    {
        var heading = CommunitySettingsPresentation.Heading(label, icon, ink, page: false);
        heading.Margin = new(0, 20, 0, 9);
        pane.Children.Add(heading);
        var rows = new StackPanel();
        pane.Children.Add(new NativeSmoothBorder
        {
            Background = surface, BorderBrush = divider, BorderThickness = new(1),
            CornerRadius = new(8), Padding = new(16,0,16,0), Child = rows
        });
        return rows;
    }
    private void Row(StackPanel group,string title,string value="",string subtitle="",UIElement? control=null)
    {
        if (group.Children.Count > 0) group.Children.Add(Divider());
        // Measure the action first. A single fill child wraps to the remaining
        // width without allocating a star-grid and column definitions per row.
        var row = new DockPanel { MinHeight = 58 };
        if (control is not null || value.Length > 0)
        {
            var right = control ?? Text(value, SettingsType.Body, muted);
            if (right is ToggleButton toggle && AutomationProperties.GetName(toggle).Length == 0)
                AutomationProperties.SetName(toggle, title);
            DockPanel.SetDock(right, Dock.Right);
            row.Children.Add(right);
        }
        var labels = new StackPanel { VerticalAlignment = VerticalAlignment.Center, Margin = new(0, 12, 20, 12) };
        labels.Children.Add(Text(title, SettingsType.Body));
        if (subtitle.Length > 0)
        {
            var hint = Text(subtitle, SettingsType.Caption, muted);
            hint.Margin = new(0, 2, 0, 0);
            labels.Children.Add(hint);
        }
        row.Children.Add(labels);
        group.Children.Add(row);
    }
    private ToggleButton Toggle(bool value,Action<bool>? set,bool enabled=true,bool rebuild=false)
    {
        // Each window owns at most two toggle templates per palette. WPF creates
        // independent thumbs, transforms and animation clocks for every switch.
        Brush off = dark && !SystemParameters.HighContrast ? Brushes.SlateGray : muted;
        var template = value
            ? checkedTemplate ??= NativeSettingsMotion.ToggleTemplate(true, off)
            : uncheckedTemplate ??= NativeSettingsMotion.ToggleTemplate(false, off);
        var t=NativeSettingsMotion.Toggle(value,off,()=>MotionAllowed,template);
        t.IsEnabled=enabled&&!controller.Store.ReadOnly;t.ToolTip=enabled?null:"需先打开「显示页码条」";
        if(set is not null)t.Click+=(_,_)=>{
            motionUntil=Environment.TickCount64+(MotionAllowed?NativeSettingsMotion.DurationMs+30:0);
            try{savingToggle=true;set(t.IsChecked==true);preferences.SaveAppearance(controller);if(rebuild)RequestRender();}
            catch(Exception ex){MessageBox.Show(this,ex.Message,"设置未保存");Render();}
            finally{savingToggle=false;}
        };return t;
    }
    private void WindowAccessChanged()
    {
        if (page == "桌面" && IsVisible && !closingWithMotion) RequestRender();
    }

    private void RenderAdministratorAccess(StackPanel keyboard)
    {
        if (gallery || controller.AuthorizeDesktopWindows is not {} authorize) return;
        var status = controller.WindowAccessStatus;
        if (status == WindowAccess.Missing)
            Row(keyboard,"管理员窗口助手",subtitle:"缺少组件，请使用完整安装包覆盖修复。");
        else
        {
            Row(keyboard,"启动时请求管理员权限",
                subtitle:"供 Dock 和 Win+D 共用。授权后随社区版常驻，退出时结束。开关下次启动生效。",
                control:Toggle(preferences.RequestWindowAccessOnStartup, v=>preferences.RequestWindowAccessOnStartup=v));
            switch (status)
            {
                case WindowAccess.Ready:
                    Row(keyboard,"管理员窗口助手","已授权 · 运行中"); break;
                case WindowAccess.Pending:
                    Row(keyboard,"管理员窗口助手","正在等待 Windows 授权…"); break;
                default:
                    LinkAsync(keyboard, status switch
                    {
                        WindowAccess.Cancelled => "已取消授权，点击重新授权窗口助手",
                        WindowAccess.Failed => "窗口助手启动失败，点击重试",
                        WindowAccess.Disconnected => "窗口助手已退出，点击重新授权",
                        _ => "为本次会话授权管理员窗口助手"
                    }, authorize);
                    break;
            }
        }
        if (HonorPcManager.ServicesVisible && File.Exists(HonorSensorHost.PathName))
            Row(keyboard,"启动时请求荣耀组件授权",
                subtitle:"登录荣耀账号并通过签名验证后，单独请求 Windows 授权。此开关下次启动生效。",
                control:Toggle(preferences.RequestHonorAccessOnStartup, v=>preferences.RequestHonorAccessOnStartup=v));
    }

    private bool keyboardBusy;
    private readonly List<ToggleButton> keyboardSwitches=new();
    private ToggleButton KeyboardToggle(bool enabled,Func<ShortcutPreferences,bool,ShortcutPreferences> choose)
    {
        var button=Toggle(enabled,null);
        button.IsEnabled=!gallery&&!keyboardBusy&&!controller.Store.ReadOnly&&controller.ApplyKeyboardPreferences is not null&&!ShortcutPreferences.IsReadOnly(controller.Root);
        keyboardSwitches.Add(button);
        button.Click+=async(_,_)=>{
            if(keyboardBusy||controller.ApplyKeyboardPreferences is not {} apply){Render();return;}
            keyboardBusy=true;motionUntil=Environment.TickCount64+(MotionAllowed?NativeSettingsMotion.DurationMs+30:0);
            var current=controller.KeyboardPreferences;
            var chosen=button.IsChecked==true;
            foreach(var item in keyboardSwitches)item.IsEnabled=false;
            try {await apply(choose(current,chosen));}
            catch(Exception e) when(e is not OutOfMemoryException){MessageBox.Show(this,e.Message,"快捷键设置未保存");}
            finally {keyboardBusy=false;RequestRender();}
        };
        return button;
    }
    private void Link(StackPanel group,string label,Action action) =>
        LinkAsync(group,label,()=>{action();return Task.CompletedTask;});

    private void LinkAsync(StackPanel group,string label,Func<Task> action)
    {
        if (group.Children.Count > 0) group.Children.Add(Divider());
        var content = new DockPanel { LastChildFill = true };
        var arrow = CommunityLucideIcon.Create("arrow-up-right", muted);
        arrow.Margin = new(10, 0, 0, 0);
        DockPanel.SetDock(arrow, Dock.Right);
        content.Children.Add(arrow);
        content.Children.Add(Text(label, SettingsType.Body));
        var button = new Button
        {
            Content = content, Template = flatButton, MinHeight = 58, Margin = new(-16,0,-16,0),
            Padding = new(16, 8, 16, 8),
            HorizontalContentAlignment = HorizontalAlignment.Stretch, VerticalContentAlignment = VerticalAlignment.Center,
            Background = Brushes.Transparent, Foreground = ink, BorderThickness = new(0)
        };
        AutomationProperties.SetName(button, label);
        button.Click+=async(_,_)=>{
            button.IsEnabled=false;
            try{await action();}
            catch(Exception ex){if(IsVisible)MessageBox.Show(this,ex.Message,"暂时无法打开");}
            finally{button.IsEnabled=true;}
        };
        group.Children.Add(button);
    }
    internal void Navigate(string destination)
    {
        if (!Pages.Any(candidate => candidate.Name == destination)) throw new ArgumentOutOfRangeException(nameof(destination));
        if (page != destination) contentScroll.ScrollToTop();
        page=destination;UpdateInterconnectVisibility();Render();
    }
    private void UpdateNavigationFeedback(bool animate)
    {
        bool motion = animate && navigation.IsLoaded && MotionAllowed;
        var selected = navigation.Children.OfType<Button>().FirstOrDefault(button => (string)button.Tag == page);
        MoveNavigationFeedback(navigationSelection, selected, motion);
        UpdateNavigationHover(animate);
    }
    private void SetNavigationPointer(Button? button)
    {
        if (navigationPointer == button) return;
        navigationPointer = button;
        UpdateNavigationHover(true);
    }
    private void UpdateNavigationHover(bool animate)
    {
        var target = navigationPointer ?? navigation.Children.OfType<Button>()
            .FirstOrDefault(button => button.IsKeyboardFocusWithin);
        if (target?.Tag is string label && label == page) target = null;
        MoveNavigationFeedback(navigationHover, target, animate && navigation.IsLoaded && MotionAllowed);
    }
    private void MoveNavigationFeedback(FrameworkElement film, Button? button, bool animate)
    {
        bool show = button is { ActualHeight: > 0 };
        if (show && button is not null)
        {
            var shift = (TranslateTransform)film.RenderTransform;
            double y = button.TranslatePoint(new Point(), navigation).Y;
            film.Height = button.ActualHeight;
            if ((double)shift.GetAnimationBaseValue(TranslateTransform.YProperty) != y || !animate && shift.HasAnimatedProperties)
            {
                double from = shift.Y;
                shift.BeginAnimation(TranslateTransform.YProperty, null);
                shift.Y = y;
                if (animate && film.Opacity > 0 && from != y)
                    shift.BeginAnimation(TranslateTransform.YProperty, NavigationTransition(from, y, 120));
            }
        }
        double opacity = show ? 1 : 0;
        if ((double)film.GetAnimationBaseValue(OpacityProperty) != opacity || !animate && film.HasAnimatedProperties)
        {
            double from = film.Opacity;
            film.BeginAnimation(OpacityProperty, null);
            film.Opacity = opacity;
            if (animate && from != opacity)
                film.BeginAnimation(OpacityProperty, NavigationTransition(from, opacity, 140));
        }
    }
    private static DoubleAnimationUsingKeyFrames NavigationTransition(double from, double to, int milliseconds)
    {
        var animation = new DoubleAnimationUsingKeyFrames
        {
            Duration = TimeSpan.FromMilliseconds(milliseconds),
            FillBehavior = FillBehavior.Stop
        };
        animation.KeyFrames.Add(new LinearDoubleKeyFrame(from, KeyTime.FromPercent(0)));
        animation.KeyFrames.Add(new SplineDoubleKeyFrame(to, KeyTime.FromPercent(1), new KeySpline(.22, .61, .36, 1)));
        return animation;
    }
    private static void Open(string target)=>Process.Start(new ProcessStartInfo(target){UseShellExecute=true});
    private void UpdateAccountPortrait(BitmapSource? picture)
    {
        if (accountPortrait is not { Child: TextBlock initials } portrait) return;
        portrait.Background = picture is null
            ? new NativeWpfTheme(dark).Accent
            : new ImageBrush(picture) { Stretch = Stretch.UniformToFill };
        initials.Visibility = picture is null ? Visibility.Visible : Visibility.Collapsed;
    }
    private void Render()
    {
        accountPortrait = null;
        refreshLiquidGlassControls = null;
        deferredRender?.Stop();keyboardSwitches.Clear();
        if (page == "互联" && HasInterconnectPage) { UpdateInterconnectView(); return; }
        pane.Children.Clear();
        foreach (Button button in navigation.Children)
        {
            bool selected = (string)button.Tag == page;
            button.Foreground = selected ? ink : (SystemParameters.HighContrast ? SystemColors.WindowTextBrush : muted);
            button.FontWeight = selected ? FontWeights.SemiBold : FontWeights.Normal;
            AutomationProperties.SetItemStatus(button, selected ? "当前页面" : "");
        }
        UpdateNavigationFeedback(true);
        var heading = CommunitySettingsPresentation.Heading(page, Pages.First(candidate => candidate.Name == page).Icon, ink, page: true);
        pane.Children.Add(heading);
        if(page=="桌面"){
            RenderStartup();
            RenderMonitorLayoutControls();
            var board=controller.State.Boards.FirstOrDefault(b=>controller.Screens.Any(s=>s.Id==b.Id));var g=Group("布局", "layout-grid");Row(g,"网格",board?.Grid is {} grid?$"{grid.Rows} 行 × {grid.Columns} 列":"尚未接管桌面");Row(g,"容量",board?.Grid is {} grid2?$"{grid2.Placements.Values.Sum(r=>(long)r.W*r.H)} / {(long)grid2.Columns*grid2.Rows}":"—");
            LinkAsync(g,"桌面图标设置",async()=>{
                var open=OpenDesktopIconSettings??throw new InvalidOperationException("桌面收纳尚未就绪。");
                await open(new WindowInteropHelper(this).Handle);
                Hide();
            });
            Row(Group("桌面右键菜单","mouse"),"快速响应",
                subtitle:"预启动一个菜单进程，额外占用数十 MB 内存。关闭此项、暂停桌面或退出时释放。",
                control:Toggle(preferences.DesktopMenuQuickResponse,on=>preferences.DesktopMenuQuickResponse=on));
            var wallpaper=Group("壁纸", "image");Link(wallpaper,"副屏壁纸保护",()=>new SecondaryWallpaperWindow(controller){Owner=this}.Show());
            var keyboard=Group("快捷键", "keyboard");
            var shortcuts=controller.KeyboardPreferences;
            Row(keyboard,"单按 Win 打开社区版开始菜单",subtitle:"关闭时打开 Windows 开始菜单",
                control:CommunityStartKeyboardToggle(shortcuts));
            Row(keyboard,"Win+A 打开社区版控制中心",subtitle:"关闭时打开 Windows 快速设置",
                control:KeyboardToggle(shortcuts.WinA,(current,on)=>current with{WinA=on}));
            Row(keyboard,"Win+N 打开社区版通知中心",subtitle:"关闭时打开 Windows 通知中心",
                control:KeyboardToggle(shortcuts.WinN,(current,on)=>current with{WinN=on}));
            Row(keyboard,"Win+Shift+S 打开社区版截图",subtitle:"关闭时由 Windows 或其他截图工具处理",
                control:KeyboardToggle(shortcuts.WinShiftS,(current,on)=>current with{WinShiftS=on}));
            if(ReservedDesktopShell.Supported)
                Row(keyboard,"Win+D 隔离全屏窗口",subtitle:"首次开启会创建专用桌面，在任务视图中可见。可从 Dock 取回窗口，关闭后保留专用桌面。",
                    control:KeyboardToggle(shortcuts.WinD,(current,on)=>current with{WinD=on}));
            else
                Row(keyboard,"Win+D 隔离全屏窗口",subtitle:"当前 Windows 版本尚不支持，仍使用原有显示桌面方式。");
            RenderAdministratorAccess(keyboard);
        }else if(page=="外观"){
            var theme=Group("显示", "sun");Row(theme,"深色模式",subtitle:"与 Windows 及控制中心的显示与亮度同步",control:Toggle(NativeWpfTheme.Personalization("AppsUseLightTheme",1)==0,v=>NativeAppearanceSettings.SetDark(v)));
            Row(theme, "通透程度", subtitle: "顶栏、Dock、菜单与面板的底色\n节电时自动使用低档",
                control: TranslucencyControl());
            theme.Children.Add(Divider());
            theme.Children.Add(LiquidGlassControl());
            Row(theme, "圆角平滑程度", subtitle: "圆角大小不变，0 为标准圆弧",
                control: CornerSmoothingControl());
            NativeSettingsMotion.Reveal? mask=null;
            NativeSettingsMotion.Reveal? hideDelay = null;
            Row(theme, "顶栏自动隐藏", subtitle: "最大化应用时收起。鼠标触碰屏幕顶部时，顶栏覆盖在应用上方。",
                control: Toggle(preferences.ToolbarAutoHideOnMaximize, value =>
                {
                    preferences.ToolbarAutoHideOnMaximize = value;
                    hideDelay?.SetVisible(value, MotionAllowed);
                }));
            var hideRows = new StackPanel();
            hideRows.Children.Add(Divider());
            var hideContent = new StackPanel();
            Row(hideContent, "收起时长", subtitle: "鼠标离开顶栏后，等待多久收起",
                control: ToolbarHideDelayControl());
            hideRows.Children.Add(hideContent);
            hideDelay = new(hideRows, preferences.ToolbarAutoHideOnMaximize);
            theme.Children.Add(hideDelay.Host);
            Row(theme, "拖动窗口时隐藏顶栏", subtitle: "为 Windows 分屏布局让出顶部空间。关闭后拖动窗口时保留顶栏。",
                control: Toggle(!preferences.KeepToolbarOnWindowDrag, hide => preferences.KeepToolbarOnWindowDrag = !hide));
            Row(theme,"透明顶栏",subtitle:"无全屏应用时移除底色",control:Toggle(preferences.TransparentToolbar,v=>{preferences.TransparentToolbar=v;mask?.SetVisible(v,MotionAllowed);}));
            var maskRows = new StackPanel();
            maskRows.Children.Add(Divider());
            var maskContent = new StackPanel();
            Row(maskContent, "过渡遮罩", subtitle: "顶部轻度着色并向下渐隐，随系统深浅色切换",
                control: Toggle(preferences.TransparentToolbarMask, v => preferences.TransparentToolbarMask = v));
            maskRows.Children.Add(maskContent);
            mask=new(maskRows,preferences.TransparentToolbar);theme.Children.Add(mask.Host);
            Row(theme,"顶栏背景自动取色",subtitle:"从顶栏附近的画面取色。Windows 省电模式下使用默认底色。",control:Toggle(preferences.ToolbarAdaptiveBackground,v=>preferences.ToolbarAdaptiveBackground=v));
            Row(theme,"顶栏文字颜色自适应",subtitle:"按顶栏背景明暗切换黑白文字；关闭后跟随系统深浅色",control:Toggle(preferences.ToolbarAdaptiveText,v=>preferences.ToolbarAdaptiveText=v));
            Row(theme,"顶栏外框",subtitle:"显示顶部 bar 的轮廓边界",control:Toggle(preferences.ToolbarOutline,v=>preferences.ToolbarOutline=v));
            Row(Group("Dock 应用分组", "panel-bottom"),"显示固定与运行应用分隔线",subtitle:"两组始终分开排列，手动添加的分隔符不受影响",control:Toggle(preferences.DockRunningSeparator,v=>preferences.DockRunningSeparator=v));
            var corners=Group("桌面圆角", "square");
            Row(corners,"启用桌面圆角",subtitle:"在每块屏幕的四角增加黑色过渡，不影响点击；关闭后立即移除",control:Toggle(preferences.DesktopCorners,v=>preferences.DesktopCorners=v));
            Row(corners,"圆角大小",subtitle:"0 跟随全局圆角，其余数值为 DIP，自动适应各屏缩放",control:DesktopCornerRadiusControl());
            var names=Group("图标名称显示", "type");
            Row(names,"大文件夹图标名称显示",subtitle:"开启后，收起的大文件夹也显示内部图标名称",control:Toggle(preferences.CollapsedFolderIconNames,v=>preferences.CollapsedFolderIconNames=v));
            Row(names,"桌面图标名称显示",subtitle:"关闭后，仅鼠标悬停时显示桌面图标名称",control:Toggle(preferences.DesktopIconNames,v=>preferences.DesktopIconNames=v));
            Row(names,"桌面图标名称颜色自适应",subtitle:"按文字所在的壁纸区域选择深浅色；关闭后统一使用浅色文字",control:Toggle(preferences.DesktopIconAdaptiveText,v=>preferences.DesktopIconAdaptiveText=v));
            var icons=Group("荣耀图标", "layout-grid");
            Row(icons,"图标套装",subtitle:"应用于桌面、顶部 bar 和 Dock，选择后立即生效");
            icons.Children.Add(Divider());
            icons.Children.Add(HonorIconSchemeCards.Create(dark,preferences.IconScheme,!controller.Store.ReadOnly,selected=>{
                string previous=preferences.IconScheme;try{preferences.IconScheme=selected;preferences.SaveAppearance(controller);}catch(Exception ex){preferences.IconScheme=previous;MessageBox.Show(this,ex.Message,"设置未保存");}Render();
            }));
            Row(Group("适配规则", "sliders-horizontal"),"自动匹配","",subtitle:"优先匹配荣耀库；未收录的应用保留真实图标。");
            Row(Group("素材", "archive"),"两套官方素材","",subtitle:"单套缺少对应素材时使用同库可用版本；保留自定义图标和托盘状态。");
        }else if(page=="动效"){
            RenderMotion();
        }else if(page=="通知与提示"){
            RenderNotificationPlacement();
        }else if(page=="省电"){
            var power=CommunityPreferences.Power();var g=Group("当前", "battery");Row(g,"电源模式",controller.PowerMode+" · "+(power.Plugged?"已接通电源":"使用电池"));Row(g,"低功耗渲染",power.Saver?"已生效":"未生效");var behavior=Group("自动跟随 Windows", "monitor");Row(behavior,"节电时降低渲染","自动",subtitle:"Windows 节电会限制原生毛玻璃，关闭节电后自动恢复。");var after=Group("节电时", "battery-low");Row(after,"背景材质",dark?"深黑实色":"浅白实色");Row(after,"动画","仅保留操作反馈");RenderMemory();
        }else if(page=="互联"){
            RenderInterconnect();
        }else if(page=="插件"){
            RenderPlugins();
        }else if(page=="账号"){
            var group = Group("当前账号", "circle-user-round");
            string user = gallery ? "示例账号" : Environment.UserName;
            var profile = new StackPanel { Orientation = Orientation.Horizontal, Margin = new(0, 14, 0, 14) };
            var portrait = new NativeSmoothBorder
            {
                Width = 44, Height = 44, CornerRadius = new(22),
                Child = new TextBlock
                {
                    Text = System.Globalization.StringInfo.GetNextTextElement(user),
                    Foreground = SystemColors.HighlightTextBrush, FontSize = SettingsType.Metric,
                    HorizontalAlignment = HorizontalAlignment.Center, VerticalAlignment = VerticalAlignment.Center
                }
            };
            AutomationProperties.SetAutomationId(portrait, "settings-account-avatar");
            accountPortrait = portrait;
            UpdateAccountPortrait(gallery ? null : controller.AccountAvatar);
            profile.Children.Add(portrait);

            var labels = new StackPanel { VerticalAlignment = VerticalAlignment.Center, Margin = new(14, 0, 0, 0) };
            labels.Children.Add(Text(user, SettingsType.Body));
            if (gallery || HonorPcManager.ServicesVisible)
                labels.Children.Add(new TextBlock { Text = gallery ? "荣耀账号 · 示例状态" : "荣耀账号 · 已登录", Foreground = muted, FontSize = SettingsType.Caption, Margin = new(0, 5, 0, 0) });
            profile.Children.Add(labels);
            group.Children.Add(profile);
            if (gallery || HonorPcManager.ServicesVisible) Link(group, "账号中心", HonorPcManager.OpenAccount);
        }else{
            var g=Group("了解 magic 视界", "info");Link(g,"magic 视界官方版本",()=>Open("https://www.honor.com/cn/tech/magic-vision/"));Link(g,"magic 视界社区版介绍",()=>Open(new Uri(Path.Combine(AppContext.BaseDirectory,"community-intro.html")).AbsoluteUri+"?version="+Uri.EscapeDataString(AppController.Version)));Row(Group("版本", "tag"),"当前版本",AppController.Version);var links=Group("支持", "message-square-text");Link(links,"检查更新",()=>CommunityUpdateWindow.Open(controller.Root));Link(links,"建议和反馈",()=>{var feedback=new FeedbackWindow(controller,this);feedback.Show();});Link(links,"第三方组件说明",()=>Open(Path.Combine(AppContext.BaseDirectory,"community-licenses.html")));
            Link(links,"联系我们",()=>CommunityContactWindow.Open(controller.Root));
        }
    }
    private void RenderMemory()
    {
        var policy=PureNaturalConfig.Load(controller.Root);
        if(!gallery&&!memoryProbing&&(memoryProbedAt==0||Environment.TickCount64-memoryProbedAt>=MemoryProbeIntervalMs))ProbeMemoryService();
        var memory=Group("内存治理与调度", "gauge");
        bool serviceConnected=gallery||memoryStatus=="已连接（LocalSystem）";
        if(serviceConnected){
            Row(memory,"后台服务",gallery?"已连接（LocalSystem）":memoryStatus);
        }else{
            var statusText=new TextBlock{Text=memoryStatus,Foreground=muted,FontSize=SettingsType.Caption,VerticalAlignment=VerticalAlignment.Center,Margin=new(0,0,10,0)};
            var install=new Button{Content="安装并启动",MinWidth=88,Height=28,Padding=new(12,0,12,0)};
            install.Click+=async(_,_)=>{
                install.IsEnabled=false;install.Content="授权中…";
                var outcome=await Task.Run(()=>{bool ok=MemoryServiceClient.InstallAndStartWithUac(out string msg);return (ok,msg);});
                memoryStatus=outcome.msg;memoryProbedAt=Environment.TickCount64;
                if(outcome.ok){controller.SetStatus("后台内存服务已安装并启动。");controller.ReloadMemorySchedule?.Invoke();RequestRender();}
                else{statusText.Text=outcome.msg;install.Content="安装并启动";install.IsEnabled=true;controller.SetStatus(outcome.msg);}
            };
            var svcAction=new StackPanel{Orientation=Orientation.Horizontal};svcAction.Children.Add(statusText);svcAction.Children.Add(install);
            Row(memory,"后台服务",subtitle:"系统工作集清理需 LocalSystem 后台服务支持；点击右侧按钮授权管理员权限即可一键安装并启动。",control:svcAction);
        }
        var result=new TextBlock{Text=memoryCleanResult,Foreground=muted,FontSize=SettingsType.Caption,VerticalAlignment=VerticalAlignment.Center,Margin=new(0,0,10,0)};
        var clean=new Button{Content=memoryCleaning?"清理中…":"清理",MinWidth=64,Height=28,Padding=new(14,0,14,0),IsEnabled=!gallery&&!memoryCleaning};
        clean.Click+=async(_,_)=>{
            if(memoryCleaning)return;
            if(!MemoryServiceClient.Installed()){memoryCleanResult="后台服务未启动，请先点击上方「安装并启动」";result.Text=memoryCleanResult;return;}
            memoryCleaning=true;clean.IsEnabled=false;clean.Content="清理中…";
            controller.Log("pure_natural_clean_requested",new{trigger="manual"});
            try{var outcome=await Task.Run(()=>PureNaturalScheduler.CleanNow((name,value)=>controller.Log(name,value)));memoryCleanResult=outcome?.Summary??"清理未完成，请稍后重试";}
            catch(Exception e)when(e is not OutOfMemoryException){controller.Log("pure_natural_clean_failed",new{error=e.Message});memoryCleanResult="清理失败";}
            memoryCleaning=false;result.Text=memoryCleanResult;clean.Content="清理";clean.IsEnabled=true;
        };
        var action=new StackPanel{Orientation=Orientation.Horizontal};action.Children.Add(result);action.Children.Add(clean);
        Row(memory,"立即清理内存",control:action);
        Row(memory,"定时清理系统工作集",subtitle:"按设定间隔通过 LocalSystem 服务执行温和清理；全屏或节电时自动跳过",control:MemoryToggle(policy.SystemMemoryClean,"定时清理系统工作集",(p,v)=>p.SystemMemoryClean=v));
        Row(memory,"清理间隔",control:IntervalChoice(policy.SystemCleanIntervalMs,!gallery&&policy.SystemMemoryClean));
        Row(memory,"空闲时整理自有进程内存",subtitle:"裁剪社区版及其子进程工作集，接管桌面后顺带整理空闲的资源管理器；私有提交内存保持不变",control:Toggle(preferences.WorkingSetTrim,v=>preferences.WorkingSetTrim=v));
        Row(memory,"闲置挂起自有进程",subtitle:"仅处理社区版自身进程，默认关闭",control:MemoryToggle(policy.OwnedProcessFreeze,"闲置挂起自有进程",(p,v)=>p.OwnedProcessFreeze=v));
        Row(memory,"闲置应用工作集整理（实验）",subtitle:"默认关闭。仅处理所有窗口均已最小化的其它应用：通常等待 10 分钟，高内存压力时等待 2 分钟；播放媒体、交互或节电时暂停。",control:Toggle(preferences.ExternalAppMemoryScheduling,v=>preferences.ExternalAppMemoryScheduling=v));
    }
    private ToggleButton MemoryToggle(bool value,string title,Action<PureNaturalPolicy,bool> set)
    {
        var button=Toggle(value,null);
        button.IsEnabled=button.IsEnabled&&!gallery;
        AutomationProperties.SetName(button,title);
        button.Click+=(_,_)=>{
            motionUntil=Environment.TickCount64+(MotionAllowed?NativeSettingsMotion.DurationMs+30:0);
            try{savingToggle=true;var policy=PureNaturalConfig.Load(controller.Root);bool enabled=button.IsChecked==true;set(policy,enabled);PureNaturalConfig.Save(controller.Root,policy);controller.SetStatus(enabled&&title=="定时清理系统工作集"&&!MemoryServiceClient.Installed()?"已保存；后台服务未启动，请点击上方「安装并启动」授权管理员权限。":"内存治理设置已保存。");controller.ReloadMemorySchedule?.Invoke();}
            catch(Exception ex){MessageBox.Show(this,ex.Message,"设置未保存");Render();}
            finally{savingToggle=false;}
        };
        return button;
    }
    private static readonly int[] CleanIntervals=[600_000,900_000,1_800_000,3_600_000];
    private Button IntervalChoice(int currentMs,bool enabled)
    {
        var button=new Button{Content=$"{currentMs/60_000} 分钟 ▾",MinWidth=64,Height=28,Padding=new(14,0,14,0),VerticalAlignment=VerticalAlignment.Center,IsEnabled=enabled};
        AutomationProperties.SetName(button,"清理间隔");
        button.Click+=(_,_)=>{
            var menu=new ContextMenu{Background=surface,Foreground=ink,PlacementTarget=button,Placement=PlacementMode.Bottom};
            foreach(int ms in CleanIntervals){var item=new MenuItem{Header=$"{ms/60_000} 分钟",Foreground=ink,Background=surface,IsCheckable=true,IsChecked=ms==currentMs};item.Click+=(_,_)=>SaveCleanInterval(ms,button);menu.Items.Add(item);}
            menu.IsOpen=true;
        };
        return button;
    }
    private void SaveCleanInterval(int ms,Button button)
    {
        motionUntil=Environment.TickCount64+(MotionAllowed?NativeSettingsMotion.DurationMs+30:0);
        try{savingToggle=true;var policy=PureNaturalConfig.Load(controller.Root);policy.SystemCleanIntervalMs=ms;PureNaturalConfig.Save(controller.Root,policy);controller.SetStatus("内存治理设置已保存。");controller.ReloadMemorySchedule?.Invoke();}
        catch(Exception ex){MessageBox.Show(this,ex.Message,"设置未保存");return;}
        finally{savingToggle=false;}
        button.Content=$"{ms/60_000} 分钟 ▾";
    }
    private async void ProbeMemoryService()
    {
        memoryProbing=true;string status;
        try{status=await Task.Run(()=>!MemoryServiceClient.Installed()?"未安装或未运行":MemoryServiceClient.Send("health",1000)?.Contains("\"ok\":true",StringComparison.Ordinal)==true?"已连接（LocalSystem）":"已安装但未响应");}
        catch(Exception e)when(e is not OutOfMemoryException){controller.Log("memory_service_probe_failed",new{error=e.Message});status="未安装或未运行";}
        memoryProbing=false;memoryStatus=status;memoryProbedAt=Environment.TickCount64;
        if(page=="省电")RequestRender();
    }
    internal void ExportPage(string name,string path,int exportHeight=580)
    {
        page=name;Render();var root=(FrameworkElement)Content;root.Measure(new Size(880,exportHeight));root.Arrange(new Rect(0,0,880,exportHeight));root.UpdateLayout();var bitmap=new System.Windows.Media.Imaging.RenderTargetBitmap(880,exportHeight,96,96,PixelFormats.Pbgra32);bitmap.Render(root);var png=new System.Windows.Media.Imaging.PngBitmapEncoder();png.Frames.Add(System.Windows.Media.Imaging.BitmapFrame.Create(bitmap));using var stream=File.Create(path);png.Save(stream);
    }
}
