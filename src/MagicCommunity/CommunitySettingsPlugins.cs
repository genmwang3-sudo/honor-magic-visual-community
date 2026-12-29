using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Windows;
using System.Windows.Controls;
using Microsoft.Win32;

namespace MagicCommunity;

internal static class PluginSkillPackage
{
    private const string ResourcePrefix = "MagicCommunity.Skill.";
    private const string ZipRoot = "magic-plugin-dev/";
    private static readonly string[] Entries =
    [
        "SKILL.md",
        "examples/status.magicplugin",
        "examples/encodeck.magicplugin",
        "scripts/validate-magicplugin.ps1"
    ];

    internal static void ExportZip(string destinationPath)
    {
        string full = Path.GetFullPath(destinationPath);
        string? directory = Path.GetDirectoryName(full);
        if (!string.IsNullOrEmpty(directory)) Directory.CreateDirectory(directory);
        string temp = full + "." + Guid.NewGuid().ToString("N") + ".tmp";
        var assembly = typeof(PluginSkillPackage).Assembly;
        try
        {
            using (var stream = new FileStream(temp, FileMode.CreateNew, FileAccess.Write, FileShare.None))
            using (var archive = new ZipArchive(stream, ZipArchiveMode.Create))
            {
                foreach (string relative in Entries)
                {
                    using var source = assembly.GetManifestResourceStream(ResourcePrefix + relative)
                        ?? throw new FileNotFoundException("Missing embedded plugin skill resource: " + relative);
                    var entry = archive.CreateEntry(ZipRoot + relative, CompressionLevel.Optimal);
                    using var target = entry.Open();
                    source.CopyTo(target);
                }
            }
            File.Move(temp, full, overwrite: true);
        }
        catch
        {
            try { if (File.Exists(temp)) File.Delete(temp); } catch { }
            throw;
        }
    }
}

public sealed partial class CommunitySettingsWindow
{
    private string skillExportStatus = "";

    private void RenderPlugins()
    {
        var skillGroup = Group("AI 插件开发 Skill", "bot");
        var statusText = new TextBlock
        {
            Text = skillExportStatus,
            Foreground = muted,
            FontSize = SettingsType.Caption,
            VerticalAlignment = VerticalAlignment.Center,
            Margin = new(0, 0, 10, 0)
        };
        var exportButton = new Button
        {
            Content = "下载 Skill 包",
            MinWidth = 100,
            Height = 28,
            Padding = new(14, 0, 14, 0),
            IsEnabled = !gallery
        };
        exportButton.Click += (_, _) =>
        {
            var dialog = new SaveFileDialog
            {
                Title = "保存插件开发 Skill 包",
                Filter = "ZIP 压缩包 (*.zip)|*.zip",
                FileName = "magic-plugin-dev-skill.zip",
                DefaultExt = ".zip",
                AddExtension = true
            };
            if (dialog.ShowDialog(this) != true) return;
            try
            {
                PluginSkillPackage.ExportZip(dialog.FileName);
                skillExportStatus = "已保存";
                statusText.Text = skillExportStatus;
                controller.SetStatus("插件开发 Skill 包已保存：" + dialog.FileName);
                Process.Start(new ProcessStartInfo("explorer.exe", "/select,\"" + dialog.FileName + "\"") { UseShellExecute = true })?.Dispose();
            }
            catch (Exception error) when (error is not OutOfMemoryException)
            {
                skillExportStatus = "导出失败";
                statusText.Text = skillExportStatus;
                MessageBox.Show(this, error.Message, "导出 Skill 包失败");
            }
        };
        var skillAction = new StackPanel { Orientation = Orientation.Horizontal };
        skillAction.Children.Add(statusText);
        skillAction.Children.Add(exportButton);
        Row(skillGroup, "插件开发 Skill 下载包",
            subtitle: "含 Magic.ToolbarExtension/1 与 Magic.CardPlugin/1 协议规范、样例和校验脚本（.zip），解压到 Agent Skills 目录即可使用。",
            control: skillAction);

        var dynamicGroup = Group("动态扩展", "blocks");
        var openDirButton = new Button { Content = "打开目录", MinWidth = 80, Height = 28, Padding = new(14, 0, 14, 0), IsEnabled = !gallery };
        openDirButton.Click += (_, _) =>
        {
            try
            {
                string root = ToolbarExtensions.DefaultDiscoveryRoot();
                Directory.CreateDirectory(root);
                Process.Start(new ProcessStartInfo("explorer.exe", "\"" + root + "\"") { UseShellExecute = true })?.Dispose();
            }
            catch (Exception error) when (error is not OutOfMemoryException)
            {
                MessageBox.Show(this, error.Message, "无法打开扩展目录");
            }
        };
        Row(dynamicGroup, "动态顶栏扩展目录", subtitle: "放入符合协议的清单目录后会自动发现。", control: openDirButton);

        string discoveredText = gallery ? "示例：1 个可用扩展" : "正在检测…";
        if (!gallery)
        {
            try
            {
                var report = ToolbarExtensions.ProbeDiscovery(ToolbarExtensions.DefaultDiscoveryRoot());
                discoveredText = report.Accepted > 0
                    ? $"已发现 {report.Accepted} 个有效扩展"
                    : "暂未发现运行中的外部扩展";
            }
            catch (Exception error) when (error is not OutOfMemoryException)
            {
                discoveredText = "检测失败：" + error.GetType().Name;
            }
        }
        var countText = new TextBlock
        {
            Text = discoveredText,
            Foreground = muted,
            FontSize = SettingsType.Caption,
            VerticalAlignment = VerticalAlignment.Center,
            Margin = new(0, 0, 10, 0)
        };
        var refreshButton = new Button { Content = "刷新", MinWidth = 64, Height = 28, Padding = new(14, 0, 14, 0), IsEnabled = !gallery };
        refreshButton.Click += (_, _) => RequestRender();
        var countAction = new StackPanel { Orientation = Orientation.Horizontal };
        countAction.Children.Add(countText);
        countAction.Children.Add(refreshButton);
        Row(dynamicGroup, "运行中的动态扩展", control: countAction);
    }
}
