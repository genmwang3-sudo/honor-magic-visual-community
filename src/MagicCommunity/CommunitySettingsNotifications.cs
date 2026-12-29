using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Media;

namespace MagicCommunity;
public sealed partial class CommunitySettingsWindow
{
    private string? notificationEditingMonitor;
    private void RenderNotificationPlacement()
    {
        if (preferences.EffectiveDynamicCenterPill)
        {
            var modeGroup = Group("显示方式", "map-pin");
            Row(modeGroup, "当前使用中间动态药丸",
                subtitle: "所有已开启的提醒统一在顶部居中动态呈现；关闭外观中的「中间动态药丸」可恢复自定义角落位置");
            RenderNotificationHints();
            return;
        }
        var prefs = preferences.NotificationPlacement;
        var screens = controller.Screens.OrderByDescending(s => s.Primary).ToArray();
        var group = Group("位置", "map-pin");
        Row(group, "主副屏自动切换", subtitle: "跟随当前交互窗口，使用对应屏幕保存的位置", control: Toggle(prefs.AutoSwitch, v => prefs.AutoSwitch = v,rebuild:true));
        if (screens.Length == 0) { Row(group,"暂未检测到显示器"); return; }
        var screen = screens.FirstOrDefault(s => s.Id == notificationEditingMonitor) ?? screens[0];
        notificationEditingMonitor = screen.Id;
        Button choose;
        if(screens.Length==2){
            choose=PositionButton(screen.Primary?"前往副屏":"返回主屏");
            choose.Click+=(_,_)=>{notificationEditingMonitor=screens.First(s=>s.Id!=screen.Id).Id;Render();};
        }else choose=ScreenChoice(screens,screen,value=>{notificationEditingMonitor=value.Id;Render();});
        Row(group,"调整屏幕", subtitle:screen.Label, control:choose);
        Row(group,"分别记住每块屏幕的位置",subtitle:"副屏断开时回到主屏，重新连接后恢复");
        if (!prefs.AutoSwitch)
        {
            var fixedList=ScreenChoice(screens,screens.FirstOrDefault(s=>s.Id==prefs.FixedMonitor)??screens[0],
                value=>SaveNotificationPosition(()=>prefs.FixedMonitor=value.Primary?"primary":value.Id));
            Row(group,"固定弹出屏幕",subtitle:prefs.FixedMonitor!="primary"&&!screens.Any(s=>s.Id==prefs.FixedMonitor)?"已保存的副屏未连接，暂时在主屏显示":"自动切换关闭时使用此屏幕",control:fixedList);
        }
        var position=prefs.For(screen.Id);
        bool portrait=screen.PixelHeight>screen.PixelWidth;
        var preview=new Grid { Height=portrait?300:222, MaxWidth=portrait?270:540, Margin=new(0,12,0,10), HorizontalAlignment=HorizontalAlignment.Stretch };
        preview.RowDefinitions.Add(new(){Height=GridLength.Auto});preview.RowDefinitions.Add(new(){Height=new(1,GridUnitType.Star)});preview.RowDefinitions.Add(new(){Height=GridLength.Auto});
        for(int c=0;c<3;c++)preview.ColumnDefinitions.Add(new(){Width=new(1,GridUnitType.Star)});
        var frame = new NativeSmoothBorder { Background = new NativeWpfTheme(dark).WindowSidebar, BorderBrush = divider, BorderThickness = new(1) };
        Grid.SetColumnSpan(frame,3);Grid.SetRowSpan(frame,3);preview.Children.Add(frame);
        string[] anchors=["top-left","top-center","top-right","bottom-left","bottom-center","bottom-right"];
        string[] labels=["左上","中上","右上","左下","中下","右下"];
        for(int i=0;i<6;i++)
        {
            string anchor=anchors[i]; var button=new Button { Content=labels[i], MinHeight=36,Margin=new(5,12,5,12),Padding=new(6,4,6,4),Background=position.Anchor==anchor?new NativeWpfTheme(dark).Accent:surface,Foreground=position.Anchor==anchor?SystemColors.HighlightTextBrush:ink,IsEnabled=!controller.Store.ReadOnly };
            Grid.SetColumn(button,i%3);Grid.SetRow(button,i<3?0:2);
            button.Click+=(_,_)=>SaveNotificationPosition(()=>prefs.Set(screen.Id,new(){Anchor=anchor}));preview.Children.Add(button);
        }
        var center=new TextBlock { Text=(screen.Primary?"主屏幕":"副屏幕")+" · "+(portrait?"竖屏":"横屏")+"\n"+labels[Array.IndexOf(anchors,position.Anchor)]+" · 偏移 "+position.X+", "+position.Y+" px",TextAlignment=TextAlignment.Center,TextWrapping=TextWrapping.Wrap,FontSize=SettingsType.Body,Foreground=ink,VerticalAlignment=VerticalAlignment.Center,Margin=new(8)};
        Grid.SetRow(center,1);Grid.SetColumnSpan(center,3);preview.Children.Add(center);group.Children.Add(preview);
        var fine=new Grid { Width=150,Height=120,Margin=new(0,8,0,8) };
        for(int i=0;i<3;i++){fine.RowDefinitions.Add(new());fine.ColumnDefinitions.Add(new());}
        void Adjust(string label,int dx,int dy,int column,int row,bool reset=false)
        {
            var button=new Button {Content=label,MinWidth=44,Height=34,Margin=new(3),Background=surface,Foreground=ink,IsEnabled=!controller.Store.ReadOnly};
            button.Click+=(_,_)=>SaveNotificationPosition(()=>prefs.Set(screen.Id,new(){Anchor=position.Anchor,X=reset?0:position.X+dx,Y=reset?0:position.Y+dy}));Grid.SetColumn(button,column);Grid.SetRow(button,row);fine.Children.Add(button);
        }
        Adjust("←",-4,0,0,1);Adjust("↑",0,-4,1,0);Adjust("归零",0,0,1,1,true);Adjust("↓",0,4,1,2);Adjust("→",4,0,2,1);
        Row(group,"微调位置",subtitle:"每次移动 4 px，自动限制在可用范围",control:fine);
        RenderNotificationHints();
        Link(Group("恢复", "refresh-cw"),"恢复所有通知位置",()=>SaveNotificationPosition(()=>{preferences.NotificationPlacement=new();notificationEditingMonitor=null;}));
    }
    private void RenderNotificationHints()
    {
        var group = Group("社区版提醒", "bell");
        var message = new TextBlock { Foreground = muted, TextWrapping = TextWrapping.Wrap, Visibility = Visibility.Collapsed };
        var hints = controller.NotificationHints.Current;
        var switches = new List<(ToggleButton Button, Func<NotificationHintPreferences, bool> Read)>();
        Add("输入法与大小写", NotificationHintKind.InputMethod, p => p.InputMethod, "输入法切换及 Caps Lock 大写锁定状态变化");
        Add("音量调节", NotificationHintKind.Volume, p => p.Volume);
        Add("亮度调节", NotificationHintKind.Brightness, p => p.Brightness);
        Add("应用通知", NotificationHintKind.Application, p => p.Application, "关闭后由 Windows 弹出通知，受免打扰设置约束");
        Add("浏览器网站通知", NotificationHintKind.Browser, p => p.Browser, "适用于通过 Windows 发送的浏览器通知，关闭后交回 Windows");
        Row(group, "通知静默药丸模式",
            subtitle: "新通知不弹横幅，仅在顶栏通知药丸亮起提示点与未读数，点击展开通知中心",
            control: Toggle(preferences.NotificationQuietPillOnly, v => preferences.NotificationQuietPillOnly = v));
        group.Children.Add(message);

        void Add(string title, NotificationHintKind kind, Func<NotificationHintPreferences, bool> read, string subtitle = "")
        {
            var button = Toggle(read(hints), null);
            button.IsEnabled = !gallery && !controller.Store.ReadOnly;
            switches.Add((button, read));
            button.Click += async (_, _) =>
            {
                message.Visibility = Visibility.Collapsed;
                try { await controller.NotificationHints.Set(kind, button.IsChecked == true); }
                catch (Exception error) when (error is System.IO.IOException or UnauthorizedAccessException)
                {
                    var actual = controller.NotificationHints.Current;
                    foreach (var toggle in switches) toggle.Button.IsChecked = toggle.Read(actual);
                    controller.Log("notification_hint_save_failed", new { kind, error = error.GetType().Name });
                    message.Text = "提醒设置未保存。";
                    message.Visibility = Visibility.Visible;
                }
            };
            Row(group, title, subtitle: subtitle, control: button);
        }
    }

    private Button PositionButton(string label)=>new(){Content=label,MinWidth=110,MaxWidth=220,MinHeight=36,Padding=new(12,5,12,5),Margin=new(0,6,0,6),Background=surface,Foreground=ink};
    private Button ScreenChoice(Display[] screens,Display selected,Action<Display> choose)
    {
        var button=PositionButton(selected.Label+" ▾");
        button.IsEnabled=screens.Length>1&&!controller.Store.ReadOnly;
        button.Click+=(_,_)=>{
            var menu=new ContextMenu{Background=surface,Foreground=ink,FontSize=SettingsType.Body,FontFamily=FontFamily,PlacementTarget=button,Placement=PlacementMode.Bottom};
            foreach(var screen in screens){var item=new MenuItem{Header=screen.Label,Foreground=ink,Background=surface,IsCheckable=true,IsChecked=screen.Id==selected.Id};item.Click+=(_,_)=>choose(screen);menu.Items.Add(item);}
            menu.IsOpen=true;
        };
        return button;
    }
    internal void ExportNotificationState(string path,bool secondary,bool automatic)
    {
        notificationEditingMonitor=controller.Screens.FirstOrDefault(s=>s.Primary!=secondary)?.Id;
        preferences.NotificationPlacement.AutoSwitch=automatic;
        if(secondary&&notificationEditingMonitor is not null)preferences.NotificationPlacement.FixedMonitor=notificationEditingMonitor;
        ExportPage("通知与提示",path,1080);
    }
    private void SaveNotificationPosition(Action change)
    {
        if(controller.Store.ReadOnly)return;
        try {change();preferences.SaveAppearance(controller);}catch(Exception error){MessageBox.Show(this,error.Message,"通知位置未保存");}
        Render();
    }
}
