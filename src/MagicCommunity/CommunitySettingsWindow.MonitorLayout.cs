using System.Windows;
using System.Windows.Automation;

namespace MagicCommunity;

public sealed partial class CommunitySettingsWindow
{
    private void RenderMonitorLayoutControls()
    {
        var group = Group("副屏内容", "monitor");
        var button = Toggle(DesktopMonitorLayout.Mode(controller.State) == "recovery", null);
        button.IsEnabled = !gallery && !controller.Store.ReadOnly && !controller.FilesBusy;
        AutomationProperties.SetName(button, "使用副屏文件夹");
        button.Click += (_, _) =>
        {
            if (gallery) return;
            string selected = button.IsChecked == true ? "recovery" : "windows";
            try
            {
                savingToggle = true;
                DesktopMonitorLayout.Result? result = null;
                controller.Commit(state => result = DesktopMonitorLayout.SetMode(state, controller.Screens, selected),
                    selected == "windows" ? "已启用 Windows 方式；副屏断开时全部内容暂回主屏。" : "已启用副屏文件夹。");
                if(result is not null)controller.PublishMonitorLayoutNotice(result);
            }
            catch (Exception error)
            {
                MessageBox.Show(this, error.Message, "副屏方式未保存");
            }
            finally
            {
                savingToggle = false;
                RequestRender();
            }
        };
        Row(group, "使用副屏文件夹", subtitle: "开启：断开副屏后，文件、卡片和大文件夹保留在副屏文件夹中。关闭：按 Windows 方式全部暂回主屏，放不下时自动分页并提示，重连后恢复原位。",
            control: button);
    }
}
