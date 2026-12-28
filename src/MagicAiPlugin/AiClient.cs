using System.IO;
using System.Net;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using Magic.ToolbarExtension;

namespace MagicAiPlugin;

internal sealed record ImageAttachment(string FileName, string MimeType, string Base64Data);

internal sealed record ChatMessage(string Role, string Content, int ImageCount = 0);

internal static class ChatHistoryStore
{
    internal const int MaxMessages = 40;

    internal static string HistoryPath =>
        Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "MagicAiPlugin", "history.json");

    internal static List<ChatMessage> TrimWindow(IEnumerable<ChatMessage> messages, int maxMessages = MaxMessages)
    {
        var list = messages
            .Where(m => m.Role is "user" or "assistant")
            .ToList();
        return list.Count <= maxMessages ? list : list.Skip(list.Count - maxMessages).ToList();
    }

    internal static List<ChatMessage> Load()
    {
        try
        {
            if (!File.Exists(HistoryPath)) return [];
            var info = new FileInfo(HistoryPath);
            if (info.Length > 2 * 1024 * 1024) return [];
            var loaded = JsonSerializer.Deserialize<List<ChatMessage>>(File.ReadAllText(HistoryPath, Encoding.UTF8), AiConfig.Json);
            return loaded is null ? [] : TrimWindow(loaded);
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or JsonException)
        {
            return [];
        }
    }

    internal static void Save(IEnumerable<ChatMessage> messages)
    {
        try
        {
            var trimmed = TrimWindow(messages);
            string path = HistoryPath;
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            string tmp = path + ".tmp";
            File.WriteAllText(tmp, JsonSerializer.Serialize(trimmed, AiConfig.Json), new UTF8Encoding(false));
            File.Move(tmp, path, overwrite: true);
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            // Keep UI responsive if disk write fails.
        }
    }

    internal static void Clear()
    {
        try
        {
            if (File.Exists(HistoryPath)) File.Delete(HistoryPath);
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
        }
    }
}

internal sealed class AiToolExecutor
{
    private readonly Action<ToolbarContent> applyToolbar;
    private readonly Action resetToolbar;
    private readonly string exportDirectory;

    internal AiToolExecutor(Action<ToolbarContent> applyToolbar, Action resetToolbar, string? exportDirectory = null)
    {
        this.applyToolbar = applyToolbar;
        this.resetToolbar = resetToolbar;
        this.exportDirectory = exportDirectory
            ?? Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "MagicAiPlugin", "exports");
    }

    internal static JsonArray BuildToolDefinitions() =>
    [
        FunctionTool(
            "update_toolbar",
            "实时热更新 Magic 视界社区版顶栏显示内容（遵循 Magic.ToolbarExtension/1 协议）。",
            new JsonObject
            {
                ["type"] = "object",
                ["properties"] = new JsonObject
                {
                    ["content"] = new JsonObject
                    {
                        ["type"] = "object",
                        ["description"] = "合法的 ToolbarContent 对象，含 segments（1-16 段）与可选 overlay、maxWidth。"
                    }
                },
                ["required"] = new JsonArray("content")
            }),
        FunctionTool(
            "reset_toolbar",
            "将 Magic 视界顶栏还原为默认的 Magic AI 助手胶囊。",
            new JsonObject
            {
                ["type"] = "object",
                ["properties"] = new JsonObject()
            }),
        FunctionTool(
            "get_system_info",
            "读取本机当前时间、星期和物理内存使用情况（只读）。",
            new JsonObject
            {
                ["type"] = "object",
                ["properties"] = new JsonObject()
            }),
        FunctionTool(
            "export_magic_plugin",
            "将合法的顶栏内容导出为静态 .magicplugin 文件到本地 exports 目录。",
            new JsonObject
            {
                ["type"] = "object",
                ["properties"] = new JsonObject
                {
                    ["idSlug"] = new JsonObject { ["type"] = "string", ["description"] = "插件标识后缀，仅限小写字母/数字/连字符。" },
                    ["displayName"] = new JsonObject { ["type"] = "string", ["description"] = "插件可读名称。" },
                    ["content"] = new JsonObject { ["type"] = "object", ["description"] = "合法的 ToolbarContent 对象。" }
                },
                ["required"] = new JsonArray("idSlug", "displayName", "content")
            })
    ];

    private static JsonObject FunctionTool(string name, string description, JsonObject parameters) => new()
    {
        ["type"] = "function",
        ["function"] = new JsonObject
        {
            ["name"] = name,
            ["description"] = description,
            ["parameters"] = parameters
        }
    };

    internal (bool Ok, string Summary) Execute(string name, string argumentsJson)
    {
        try
        {
            switch (name)
            {
                case "update_toolbar":
                {
                    using var doc = JsonDocument.Parse(string.IsNullOrWhiteSpace(argumentsJson) ? "{}" : argumentsJson);
                    var contentEl = doc.RootElement.TryGetProperty("content", out var nested) ? nested : doc.RootElement;
                    var content = JsonSerializer.Deserialize<ToolbarContent>(contentEl.GetRawText(), ToolbarProtocol.Json)
                        ?? throw new InvalidDataException("无法解析 ToolbarContent。");
                    ToolbarProtocol.Validate(content);
                    var live = ToolbarPluginExtractor.BuildLiveContent(content);
                    applyToolbar(live);
                    return (true, "已热更新顶栏显示");
                }
                case "reset_toolbar":
                {
                    resetToolbar();
                    return (true, "已还原默认顶栏");
                }
                case "get_system_info":
                {
                    var now = DateTime.Now;
                    var status = new MemoryStatusEx { Length = (uint)Marshal.SizeOf<MemoryStatusEx>() };
                    if (!GlobalMemoryStatusEx(ref status))
                        return (false, "读取内存状态失败");
                    double totalGb = status.TotalPhysical / (1024.0 * 1024.0 * 1024.0);
                    double availGb = status.AvailablePhysical / (1024.0 * 1024.0 * 1024.0);
                    string payload = JsonSerializer.Serialize(new
                    {
                        time = now.ToString("yyyy-MM-dd HH:mm:ss"),
                        weekday = now.ToString("dddd"),
                        memoryLoadPercent = status.MemoryLoad,
                        totalMemoryGb = Math.Round(totalGb, 2),
                        availableMemoryGb = Math.Round(availGb, 2)
                    });
                    return (true, payload);
                }
                case "export_magic_plugin":
                {
                    using var doc = JsonDocument.Parse(string.IsNullOrWhiteSpace(argumentsJson) ? "{}" : argumentsJson);
                    var root = doc.RootElement;
                    string slug = root.TryGetProperty("idSlug", out var s) && s.ValueKind == JsonValueKind.String ? s.GetString()! : "ai-custom";
                    string displayName = root.TryGetProperty("displayName", out var d) && d.ValueKind == JsonValueKind.String ? d.GetString()! : "AI 定制插件";
                    if (!root.TryGetProperty("content", out var contentEl))
                        return (false, "缺少 content 参数");
                    var content = JsonSerializer.Deserialize<ToolbarContent>(contentEl.GetRawText(), ToolbarProtocol.Json)
                        ?? throw new InvalidDataException("无法解析 ToolbarContent。");
                    string json = ToolbarPluginExtractor.BuildLocalMagicPluginJson(slug, displayName, content);
                    string safeSlug = ToolbarPluginExtractor.SanitizeSlug(slug);
                    Directory.CreateDirectory(exportDirectory);
                    string filePath = Path.Combine(exportDirectory, safeSlug + ".magicplugin");
                    File.WriteAllText(filePath, json, new UTF8Encoding(false));
                    return (true, "已导出：" + filePath);
                }
                default:
                    return (false, "未知工具：" + name);
            }
        }
        catch (Exception ex) when (ex is JsonException or InvalidDataException or IOException or UnauthorizedAccessException)
        {
            return (false, ex.Message);
        }
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct MemoryStatusEx
    {
        public uint Length, MemoryLoad;
        public ulong TotalPhysical, AvailablePhysical, TotalPageFile, AvailablePageFile, TotalVirtual, AvailableVirtual, AvailableExtendedVirtual;
    }

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool GlobalMemoryStatusEx(ref MemoryStatusEx value);
}

internal sealed class AiClient : IDisposable
{
    private const int MaxToolRounds = 4;
    private readonly HttpClient http = new() { Timeout = TimeSpan.FromSeconds(60) };

    internal static JsonNode BuildUserMessagePayload(string text, IReadOnlyList<ImageAttachment>? images)
    {
        if (images is null || images.Count == 0)
            return JsonValue.Create(text)!;

        var parts = new JsonArray
        {
            new JsonObject
            {
                ["type"] = "text",
                ["text"] = string.IsNullOrWhiteSpace(text) ? "请查看这张图片。" : text
            }
        };
        foreach (var img in images)
        {
            parts.Add(new JsonObject
            {
                ["type"] = "image_url",
                ["image_url"] = new JsonObject
                {
                    ["url"] = $"data:{img.MimeType};base64,{img.Base64Data}"
                }
            });
        }
        return parts;
    }

    internal async Task<string> CompleteAsync(
        AiConfig config,
        IReadOnlyList<ChatMessage> history,
        IReadOnlyList<ImageAttachment>? currentImages,
        AiToolExecutor? tools,
        Action<string>? onToolTrace,
        CancellationToken cancellation)
    {
        string baseUrl = (config.BaseUrl ?? "").Trim().TrimEnd('/');
        if (string.IsNullOrWhiteSpace(baseUrl))
            throw new InvalidOperationException("请先在「模型设置」中填写 API Base URL。");
        string model = (config.Model ?? "").Trim();
        if (string.IsNullOrWhiteSpace(model))
            throw new InvalidOperationException("请先在「模型设置」中填写模型名称。");

        string endpoint = baseUrl.EndsWith("/chat/completions", StringComparison.OrdinalIgnoreCase)
            ? baseUrl
            : baseUrl + "/chat/completions";

        string systemContent = ToolbarPluginExtractor.ProtocolGuide;
        if (config.EnableTools && tools is not null)
        {
            systemContent += "\n\n你还可以调用以下工具直接操作或查询：update_toolbar（热更新顶栏）、reset_toolbar（还原顶栏）、get_system_info（查询时间与内存）、export_magic_plugin（导出静态 .magicplugin 文件）。需要实时更新顶栏或查询本机信息时请优先调用工具。";
        }
        if (!string.IsNullOrWhiteSpace(config.SystemPrompt))
            systemContent += "\n\n用户附加指令：\n" + config.SystemPrompt.Trim();

        var requestMessages = new JsonArray
        {
            new JsonObject { ["role"] = "system", ["content"] = systemContent }
        };

        var windowed = ChatHistoryStore.TrimWindow(history);
        for (int i = 0; i < windowed.Count; i++)
        {
            var item = windowed[i];
            bool attachImages = i == windowed.Count - 1 && item.Role == "user" && currentImages is { Count: > 0 };
            requestMessages.Add(new JsonObject
            {
                ["role"] = item.Role,
                ["content"] = attachImages
                    ? BuildUserMessagePayload(item.Content, currentImages)
                    : JsonValue.Create(item.Content)!
            });
        }

        bool useTools = config.EnableTools && tools is not null;
        for (int round = 0; round <= MaxToolRounds; round++)
        {
            cancellation.ThrowIfCancellationRequested();

            var bodyObj = new JsonObject
            {
                ["model"] = model,
                ["messages"] = JsonNode.Parse(requestMessages.ToJsonString())
            };
            if (useTools)
                bodyObj["tools"] = AiToolExecutor.BuildToolDefinitions();

            var (statusCode, raw) = await PostAsync(endpoint, config.ResolveApiKey(), bodyObj.ToJsonString(), cancellation);
            if (statusCode == HttpStatusCode.BadRequest && useTools &&
                raw.Contains("tool", StringComparison.OrdinalIgnoreCase))
            {
                useTools = false;
                round--;
                continue;
            }
            if ((int)statusCode is < 200 or >= 300)
            {
                string snippet = raw.Length > 260 ? raw[..260] + "…" : raw;
                throw new HttpRequestException($"模型接口返回 {(int)statusCode}：{snippet}");
            }

            using var doc = JsonDocument.Parse(raw);
            if (!doc.RootElement.TryGetProperty("choices", out var choices) || choices.GetArrayLength() == 0)
                throw new InvalidOperationException("模型未返回有效回复（choices 为空）。");

            var choice = choices[0];
            var message = choice.GetProperty("message");

            if (useTools && tools is not null &&
                message.TryGetProperty("tool_calls", out var toolCalls) &&
                toolCalls.ValueKind == JsonValueKind.Array &&
                toolCalls.GetArrayLength() > 0 &&
                round < MaxToolRounds)
            {
                requestMessages.Add(JsonNode.Parse(message.GetRawText())!);

                foreach (var call in toolCalls.EnumerateArray())
                {
                    cancellation.ThrowIfCancellationRequested();
                    string callId = call.TryGetProperty("id", out var idEl) ? idEl.GetString() ?? "" : "";
                    var fn = call.GetProperty("function");
                    string fnName = fn.GetProperty("name").GetString() ?? "";
                    string fnArgs = fn.TryGetProperty("arguments", out var argsEl)
                        ? (argsEl.ValueKind == JsonValueKind.String ? argsEl.GetString() ?? "{}" : argsEl.GetRawText())
                        : "{}";

                    var (ok, summary) = tools.Execute(fnName, fnArgs);
                    string shortSummary = summary.Length > 90 ? summary[..90] + "…" : summary;
                    onToolTrace?.Invoke($"工具调用：{fnName} → {(ok ? shortSummary : "失败：" + shortSummary)}");

                    requestMessages.Add(new JsonObject
                    {
                        ["role"] = "tool",
                        ["tool_call_id"] = callId,
                        ["content"] = JsonSerializer.Serialize(new { ok, result = summary })
                    });
                }
                continue;
            }

            if (message.TryGetProperty("content", out var contentEl))
            {
                if (contentEl.ValueKind == JsonValueKind.String)
                    return contentEl.GetString() ?? "";
                if (contentEl.ValueKind == JsonValueKind.Null)
                    return "";
                return contentEl.GetRawText();
            }
            return "";
        }

        return "已达到最大工具调用轮次。";
    }

    private async Task<(HttpStatusCode Status, string Body)> PostAsync(string endpoint, string apiKey, string bodyJson, CancellationToken cancellation)
    {
        using var request = new HttpRequestMessage(HttpMethod.Post, endpoint)
        {
            Content = new StringContent(bodyJson, Encoding.UTF8, "application/json")
        };
        if (!string.IsNullOrEmpty(apiKey))
            request.Headers.Authorization = new AuthenticationHeaderValue("Bearer", apiKey);

        using var response = await http.SendAsync(request, HttpCompletionOption.ResponseHeadersRead, cancellation);
        string raw = await response.Content.ReadAsStringAsync(cancellation);
        return (response.StatusCode, raw);
    }

    public void Dispose() => http.Dispose();
}
