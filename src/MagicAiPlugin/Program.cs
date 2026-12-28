using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Windows;
using Magic.ToolbarExtension;
using Microsoft.Win32.SafeHandles;

namespace MagicAiPlugin;

internal static class Program
{
    private const string ExtensionId = "ai.magic-assistant";
    private const string DisplayName = "Magic AI 助手";
    private const string Version = "1.0.0";

    internal static ToolbarContent DefaultToolbarContent(string label)
    {
        string safe = string.IsNullOrWhiteSpace(label) ? "AI 助手" : label.Trim();
        if (safe.Length > 32) safe = safe[..32];
        return new ToolbarContent(
            [new ToolbarSegment("status", [new ToolbarRun(safe, true)], new ToolbarIndicator("positive", 6), "open-chat", "open-settings")],
            MaxWidth: 260);
    }

    [STAThread]
    private static int Main(string[] args)
    {
        if (args.Contains("--validate"))
            return RunValidation();

        using var mutex = new Mutex(true, @"Local\MagicAiPlugin-v1", out bool created);
        if (!created)
        {
            MessageBox.Show("Magic AI 助手已在运行。", DisplayName, MessageBoxButton.OK, MessageBoxImage.Information);
            return 0;
        }

        string? hostImage = ResolveHostImage(Arg(args, "--host-image"));
        string registryRoot = Arg(args, "--registry")
            ?? Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "MagicCommunity", "Extensions", "v1");

        var config = AiConfig.Load();
        var app = new Application { ShutdownMode = ShutdownMode.OnExplicitShutdown };

        ToolbarProviderServer? provider = null;
        MainWindow? window = null;

        void Publish(ToolbarContent content)
        {
            try { provider?.Publish(content); }
            catch { /* Ignore transient validation/disconnect issues on UI thread */ }
        }

        void ResetToolbar() => Publish(DefaultToolbarContent(config.ToolbarLabel));

        window = new MainWindow(config, Publish, ResetToolbar, () => app.Shutdown(0));

        if (hostImage is not null && File.Exists(hostImage))
        {
            string approved;
            try { approved = Canonical(hostImage); }
            catch { approved = hostImage; }

            using var self = Process.GetCurrentProcess();
            int sessionId = self.SessionId;

            bool AllowPeer(int peerPid)
            {
                try
                {
                    using var peer = Process.GetProcessById(peerPid);
                    if (peer.SessionId != sessionId) return false;
                    string? actual = peer.MainModule?.FileName;
                    return !string.IsNullOrEmpty(actual) &&
                           string.Equals(Canonical(actual), approved, StringComparison.OrdinalIgnoreCase);
                }
                catch { return false; }
            }

            try
            {
                provider = new ToolbarProviderServer(
                    registryRoot,
                    ExtensionId,
                    DisplayName,
                    Version,
                    state =>
                    {
                        app.Dispatcher.BeginInvoke(() => window.SetMounted(state.Mounted));
                        return Task.FromResult(true);
                    },
                    action =>
                    {
                        app.Dispatcher.BeginInvoke(() =>
                        {
                            switch (action)
                            {
                                case "open-chat":
                                    window.ToggleVisibility();
                                    break;
                                case "open-settings":
                                    window.ShowSettings();
                                    break;
                                case "dismiss-overlay":
                                    window.ClearOverlay();
                                    break;
                            }
                        });
                        return Task.CompletedTask;
                    },
                    AllowPeer);
                provider.Publish(DefaultToolbarContent(config.ToolbarLabel));
            }
            catch
            {
                provider = null;
            }
        }

        app.MainWindow = window;
        window.Show();
        int exitCode = app.Run();

        if (provider is not null)
        {
            try { provider.DisposeAsync().AsTask().Wait(3000); }
            catch { }
        }
        return exitCode;
    }

    private static int RunValidation()
    {
        // 1. Default content
        var idle = DefaultToolbarContent("AI 助手");
        ToolbarProtocol.Validate(idle);

        // 2. Wrapped .magicplugin extraction
        string wrapped = """
            已生成：
            ```json
            {
              "protocol": "Magic.ToolbarExtension/1",
              "id": "local.focus-timer",
              "displayName": "专注计时",
              "content": {
                "segments": [
                  {
                    "id": "status",
                    "runs": [{ "text": "专注", "bold": true }, { "text": " 25:00" }],
                    "indicator": { "semantic": "positive", "size": 6 }
                  }
                ],
                "maxWidth": 280
              }
            }
            ```
            """;
        if (!ToolbarPluginExtractor.TryExtract(wrapped, out var wResult, out var wErr) || wResult is null)
            throw new InvalidOperationException("Wrapped extract failed: " + wErr);
        if (wResult.IdSlug != "focus-timer" || wResult.DisplayName != "专注计时")
            throw new InvalidOperationException("Wrapped metadata mismatch.");

        // 3. Bare ToolbarContent extraction
        string bare = """{"segments":[{"id":"cpu","runs":[{"text":"CPU 12%"}],"indicator":{"semantic":"attention","size":6}}],"maxWidth":200}""";
        if (!ToolbarPluginExtractor.TryExtract(bare, out var bResult, out var bErr) || bResult is null)
            throw new InvalidOperationException("Bare extract failed: " + bErr);

        // 4. Reject control characters
        string bad = """{"segments":[{"id":"bad","runs":[{"text":"line1\nline2"}]}]}""";
        if (ToolbarPluginExtractor.TryExtract(bad, out _, out _))
            throw new InvalidOperationException("Control character should have been rejected.");

        // 5. BuildLiveContent & BuildLocalMagicPluginJson
        var withOverlay = wResult.Content with { Overlay = new ToolbarOverlay("Timer", "休息时间到", 1, true) };
        var live = ToolbarPluginExtractor.BuildLiveContent(withOverlay);
        if (live.Segments[0].ClickAction != "open-chat" || live.Overlay?.TrailingAction?.Id != "dismiss-overlay")
            throw new InvalidOperationException("BuildLiveContent actions mismatch.");

        string localJson = ToolbarPluginExtractor.BuildLocalMagicPluginJson(wResult.IdSlug, wResult.DisplayName, withOverlay);
        if (Encoding.UTF8.GetByteCount(localJson) > ToolbarProtocol.MaximumFrameBytes)
            throw new InvalidOperationException("Local plugin exceeds 65536 bytes.");
        using (var doc = JsonDocument.Parse(localJson))
        {
            var root = doc.RootElement;
            if (root.GetProperty("protocol").GetString() != ToolbarProtocol.Name ||
                root.GetProperty("category").GetString() != "toolbar" ||
                root.GetProperty("id").GetString() != "local.focus-timer" ||
                root.GetProperty("content").TryGetProperty("overlay", out _))
                throw new InvalidOperationException("Local .magicplugin structure invalid.");
        }

        // 6. Chat history window trim
        var many = Enumerable.Range(0, 50).Select(i => new ChatMessage(i % 2 == 0 ? "user" : "assistant", "m" + i)).ToList();
        var trimmed = ChatHistoryStore.TrimWindow(many);
        if (trimmed.Count != ChatHistoryStore.MaxMessages || trimmed[0].Content != "m10")
            throw new InvalidOperationException("ChatHistoryStore.TrimWindow failed.");

        // 7. Tool executor checks
        bool applied = false;
        string tempExport = Path.Combine(Path.GetTempPath(), "magic-ai-validate-" + Guid.NewGuid().ToString("N"));
        try
        {
            var executor = new AiToolExecutor(_ => applied = true, () => { }, tempExport);
            var sysInfo = executor.Execute("get_system_info", "{}");
            if (!sysInfo.Ok || !sysInfo.Summary.Contains("memoryLoadPercent", StringComparison.Ordinal))
                throw new InvalidOperationException("get_system_info failed: " + sysInfo.Summary);

            var badToolbar = executor.Execute("update_toolbar", """{"content":{"segments":[{"id":"bad","runs":[{"text":"a\nb"}]}]}}""");
            if (badToolbar.Ok || applied)
                throw new InvalidOperationException("update_toolbar should reject control chars.");

            var okToolbar = executor.Execute("update_toolbar", """{"content":{"segments":[{"id":"ok","runs":[{"text":"OK"}]}]}}""");
            if (!okToolbar.Ok || !applied)
                throw new InvalidOperationException("update_toolbar failed: " + okToolbar.Summary);

            var exported = executor.Execute("export_magic_plugin", """{"idSlug":"demo","displayName":"Demo","content":{"segments":[{"id":"ok","runs":[{"text":"OK"}]}]}}""");
            if (!exported.Ok || !File.Exists(Path.Combine(tempExport, "demo.magicplugin")))
                throw new InvalidOperationException("export_magic_plugin failed: " + exported.Summary);
        }
        finally
        {
            if (Directory.Exists(tempExport)) Directory.Delete(tempExport, true);
        }

        // 8. Multimodal payload encoding
        var plainNode = AiClient.BuildUserMessagePayload("hi", null);
        if (plainNode.GetValue<string>() != "hi")
            throw new InvalidOperationException("Plain user message encoding failed.");
        var multiNode = AiClient.BuildUserMessagePayload("", [new ImageAttachment("a.png", "image/png", "AAAA")]);
        if (multiNode.AsArray().Count != 2 || multiNode[1]!["image_url"]!["url"]!.GetValue<string>() != "data:image/png;base64,AAAA")
            throw new InvalidOperationException("Multimodal user message encoding failed.");

        Console.WriteLine("VALIDATE_OK");
        return 0;
    }

    private static string? Arg(string[] args, string key)
    {
        int at = Array.IndexOf(args, key);
        return at >= 0 && at + 1 < args.Length ? args[at + 1] : null;
    }

    private static string? ResolveHostImage(string? explicitPath)
    {
        if (!string.IsNullOrWhiteSpace(explicitPath))
            return Path.GetFullPath(explicitPath);

        string local = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
        string regPath = Path.Combine(local, "MagicCommunity", "Deployment", "installation.json");
        try
        {
            if (File.Exists(regPath))
            {
                using var doc = JsonDocument.Parse(File.ReadAllText(regPath, Encoding.UTF8));
                if (doc.RootElement.TryGetProperty("codeDirectory", out var cd) && cd.ValueKind == JsonValueKind.String)
                {
                    string candidate = Path.Combine(cd.GetString()!, "MagicCommunity.exe");
                    if (File.Exists(candidate)) return candidate;
                }
            }
        }
        catch { }

        string fallback = @"C:\Program Files\MagicCommunityDesktop\MagicCommunity.exe";
        return File.Exists(fallback) ? fallback : null;
    }

    private static string Canonical(string input)
    {
        string path = Path.GetFullPath(input);
        if (!Path.IsPathFullyQualified(input) || path.StartsWith(@"\\", StringComparison.Ordinal))
            throw new IOException();
        using var file = File.OpenHandle(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
        var result = new StringBuilder(4096);
        uint count = GetFinalPathNameByHandle(file, result, (uint)result.Capacity, 0);
        if (count == 0 || count >= result.Capacity) throw new IOException();
        string final = result.ToString();
        if (final.StartsWith(@"\\?\", StringComparison.Ordinal)) final = final[4..];
        if (final.StartsWith(@"UNC\", StringComparison.OrdinalIgnoreCase) || final.IndexOf(':', 2) >= 0) throw new IOException();
        return final;
    }

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern uint GetFinalPathNameByHandle(SafeFileHandle handle, StringBuilder path, uint length, uint flags);
}
