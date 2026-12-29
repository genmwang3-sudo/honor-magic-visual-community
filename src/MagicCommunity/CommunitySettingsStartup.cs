using System.Windows;
using System.Windows.Controls.Primitives;

namespace MagicCommunity;

public sealed partial class CommunitySettingsWindow
{
    private CommunityStartupSettings.Status startupState=new(false,false,"");
    private CommunityEarlyStartup.Status earlyStartupState=new(false,false,false,"正在核对 Windows 早启动登记…");
    private bool startupBusy;
    private int startupReadGeneration;
    private async void RefreshStartup()
    {
        // Settings open/activation/save only; no desktop timer or polling.
        if(startupBusy)return;
        int generation=++startupReadGeneration;
        startupState=gallery?new(false,false,"效果预览不会更改开机启动。"):CommunityStartupSettings.ReadCurrent(controller.Root);
        var state=gallery?new CommunityEarlyStartup.Status(false,false,false,"效果预览不会登记系统服务。"):
            await Task.Run(()=>CommunityEarlyStartup.ReadCurrent(controller.Root));
        if(generation!=startupReadGeneration||startupBusy)return;
        earlyStartupState=state;
        if(IsVisible)RequestRender();
    }
    private void RenderStartup()
    {
        var group=Group("启动","power");
        var button=Toggle(startupState.Enabled,null);
        button.IsEnabled=startupState.CanChange&&!gallery&&!startupBusy&&!controller.Store.ReadOnly;
        button.ToolTip=button.IsEnabled?null:startupState.Detail;
        System.Windows.Automation.AutomationProperties.SetName(button,"开机自启");
        button.Click+=async(_,_)=>{
            if(startupBusy||!button.IsEnabled)return;
            bool enabled=button.IsChecked==true;
            startupBusy=true;++startupReadGeneration;button.IsEnabled=false;
            motionUntil=Environment.TickCount64+(MotionAllowed?NativeSettingsMotion.DurationMs+30:0);
            try
            {
                bool unregister=!enabled&&await Task.Run(()=>CommunityEarlyStartup.CurrentComponentsAvailable()
                    &&CommunityEarlyStartup.KnownRegistrationForCurrentUser());
                if(unregister&&MessageBox.Show(this,
                    "关闭开机自启也会撤销当前账户的早启动服务登记，需要管理员授权。其他账户的登记和用户数据保留。",
                    "关闭开机自启",MessageBoxButton.OKCancel,MessageBoxImage.Information)!=MessageBoxResult.OK)return;
                await Task.Run(()=>{
                    if(unregister)CommunityEarlyStartup.SetCurrent(controller.Root,false);
                    CommunityStartupSettings.SetCurrent(controller.Root,enabled);
                });
                controller.Log("startup_preference_saved",new{enabled,currentAccountOnly=true});
            }
            catch(OperationCanceledException){controller.Log("startup_authorization_cancelled",new{currentAccountOnly=true});}
            catch(Exception error)when(error is not OutOfMemoryException)
            {
                controller.Log("startup_preference_failed",new{error=error.Message});
                if(IsVisible)MessageBox.Show(this,error.Message,"开机自启未保存");
            }
            finally{startupBusy=false;RefreshStartup();if(IsVisible)RequestRender();}
        };
        Row(group,"开机自启",subtitle:startupState.Detail,control:button);

        var early=Toggle(earlyStartupState.Registered,null);
        early.IsEnabled=earlyStartupState.CanChange&&!gallery&&!startupBusy&&!controller.Store.ReadOnly;
        early.ToolTip=earlyStartupState.Detail;
        System.Windows.Automation.AutomationProperties.SetName(early,"高优先级启动：Windows 早启动服务");
        early.Click+=async(_,_)=>{
            if(startupBusy||!early.IsEnabled)return;
            bool enabled=early.IsChecked==true;
            if(!CommunityEarlyStartup.CurrentComponentsAvailable())
            {
                early.IsChecked=earlyStartupState.Registered;
                MessageBox.Show(this,CommunityEarlyStartup.Repair,"高优先级启动");
                RefreshStartup();
                return;
            }
            string prompt=enabled
                ? "将请求一次管理员授权，登记 Windows 自动启动服务，并启用本账户的登录启动。下次开机最多预读 16 MiB 固定程序文件；准备结束即退出，不读取布局和私人内容。桌面保持普通权限和正常进程优先级。"
                : "将请求管理员授权，撤销当前账户的早启动登记；没有其他登记账户时移除服务。保留可用的普通登录入口，不删除数据。";
            if(MessageBox.Show(this,prompt,"Windows 早启动服务",MessageBoxButton.OKCancel,MessageBoxImage.Information)!=MessageBoxResult.OK)
            {early.IsChecked=earlyStartupState.Registered;return;}
            startupBusy=true;++startupReadGeneration;early.IsEnabled=false;
            motionUntil=Environment.TickCount64+(MotionAllowed?NativeSettingsMotion.DurationMs+30:0);
            try
            {
                await Task.Run(()=>CommunityEarlyStartup.SetCurrent(controller.Root,enabled));
                controller.Log("early_startup_preference_saved",new{enabled,currentAccountOnly=true,desktopElevated=false});
            }
            catch(OperationCanceledException){controller.Log("early_startup_authorization_cancelled",new{currentAccountOnly=true});}
            catch(Exception error)when(error is not OutOfMemoryException)
            {
                controller.Log("early_startup_preference_failed",new{enabled,error=error.Message});
                if(IsVisible)MessageBox.Show(this,error.Message,"早启动登记未完成");
            }
            finally{startupBusy=false;RefreshStartup();if(IsVisible)RequestRender();}
        };
        Row(group,"高优先级启动",subtitle:earlyStartupState.Detail,control:early);
        if(startupState.Scheduled)
            Link(group,"打开任务计划程序",()=>Open(System.IO.Path.Combine(Environment.SystemDirectory,"taskschd.msc")));
        else
            Link(group,"Windows 启动应用设置",()=>Open("ms-settings:startupapps"));
    }
}
