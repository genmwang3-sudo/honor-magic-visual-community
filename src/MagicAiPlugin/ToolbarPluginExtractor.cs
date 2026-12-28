using System.IO;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;
using Magic.ToolbarExtension;

namespace MagicAiPlugin;

internal sealed record ExtractedToolbarPlugin(string DisplayName, string IdSlug, ToolbarContent Content);

internal static class ToolbarPluginExtractor
{
    internal const string ProtocolGuide = """
你是 Magic 视界社区版的 AI 助手，并且完整掌握社区版顶栏插件协议 Magic.ToolbarExtension/1。
当用户要求「定制顶栏显示」「把状态放到顶栏」「生成顶栏插件 / .magicplugin」时，请用中文简短说明，并在回复中附带一个合法的 ```json 代码块，格式如下：
```json
{
  "protocol": "Magic.ToolbarExtension/1",
  "id": "local.custom-status",
  "displayName": "自定义状态",
  "content": {
    "segments": [
      {
        "id": "status",
        "runs": [
          { "text": "专注中", "bold": true },
          { "text": " · 25:00" }
        ],
        "indicator": { "semantic": "positive", "size": 6 }
      }
    ],
    "maxWidth": 320
  }
}
```
严格遵守以下协议限制：
- segments：1 到 16 项，每项 id 唯一且只含小写字母/数字/`_`/`-`/`.`，以小写字母开头。
- runs：每段 1 到 8 项，text 长度 <= 256，绝对不能包含换行等控制字符。
- indicator.semantic 仅限 positive | busy | attention | inactive，size 为 3 到 12。
- 可选 overlay：{ "source": "来源", "text": "主消息", "count": 1, "attention": false }，不得包含控制字符。
- maxWidth 范围 80..1200，gap 范围 0..24，blinkPeriodMs 范围 350..2000。
- 禁止添加脚本、命令、文件路径或 HTML。
若用户只是普通问答，正常回答即可，不需要强行输出 JSON。
""";

    private static readonly Regex FencedJson = new(@"```(?:json)?\s*(\{[\s\S]*?\})\s*```", RegexOptions.IgnoreCase | RegexOptions.Compiled);
    private static readonly Regex NonSlug = new(@"[^a-z0-9_.-]+", RegexOptions.Compiled);

    internal static bool TryExtract(string reply, out ExtractedToolbarPlugin? result, out string? error)
    {
        result = null;
        error = null;
        if (string.IsNullOrWhiteSpace(reply)) return false;

        foreach (string candidate in EnumerateCandidates(reply))
        {
            if (TryParseCandidate(candidate, out result, out error))
                return true;
        }
        return false;
    }

    private static IEnumerable<string> EnumerateCandidates(string reply)
    {
        foreach (Match match in FencedJson.Matches(reply))
            yield return match.Groups[1].Value.Trim();

        int first = reply.IndexOf('{');
        int last = reply.LastIndexOf('}');
        if (first >= 0 && last > first)
            yield return reply[first..(last + 1)].Trim();
    }

    private static bool TryParseCandidate(string json, out ExtractedToolbarPlugin? result, out string? error)
    {
        result = null;
        error = null;
        try
        {
            using var doc = JsonDocument.Parse(json, new JsonDocumentOptions { MaxDepth = 24 });
            var root = doc.RootElement;
            if (root.ValueKind != JsonValueKind.Object) return false;

            string displayName = "AI 定制顶栏";
            string idSlug = "ai-custom";
            JsonElement contentElement;

            if (root.TryGetProperty("content", out var nested) && nested.ValueKind == JsonValueKind.Object)
            {
                if (root.TryGetProperty("protocol", out var proto) && proto.ValueKind == JsonValueKind.String &&
                    proto.GetString() != ToolbarProtocol.Name)
                {
                    error = "协议版本不是 " + ToolbarProtocol.Name;
                    return false;
                }
                if (root.TryGetProperty("displayName", out var dn) && dn.ValueKind == JsonValueKind.String && !string.IsNullOrWhiteSpace(dn.GetString()))
                    displayName = dn.GetString()!.Trim();
                if (root.TryGetProperty("id", out var id) && id.ValueKind == JsonValueKind.String && !string.IsNullOrWhiteSpace(id.GetString()))
                {
                    string raw = id.GetString()!.Trim();
                    idSlug = raw.StartsWith("local.", StringComparison.OrdinalIgnoreCase) ? raw[6..] : raw;
                }
                contentElement = nested;
            }
            else if (root.TryGetProperty("segments", out _))
            {
                contentElement = root;
            }
            else
            {
                return false;
            }

            var content = JsonSerializer.Deserialize<ToolbarContent>(contentElement.GetRawText(), ToolbarProtocol.Json);
            if (content is null)
            {
                error = "无法解析 ToolbarContent。";
                return false;
            }
            ToolbarProtocol.Validate(content);
            result = new ExtractedToolbarPlugin(displayName, SanitizeSlug(idSlug), content);
            return true;
        }
        catch (Exception ex) when (ex is JsonException or InvalidDataException)
        {
            error = ex.Message;
            return false;
        }
    }

    internal static ToolbarContent BuildLiveContent(ToolbarContent source)
    {
        var segments = source.Segments
            .Select(s => new ToolbarSegment(s.Id, s.Runs, s.Indicator, "open-chat", "open-settings"))
            .ToArray();
        ToolbarOverlay? overlay = source.Overlay is { } o
            ? new ToolbarOverlay(o.Source, o.Text, o.Count, o.Attention, "open-chat", new ToolbarAction("dismiss-overlay", "收起"))
            : null;
        var live = new ToolbarContent(segments, overlay, source.Gap, source.MaxWidth, source.BlinkPeriodMs);
        ToolbarProtocol.Validate(live);
        return live;
    }

    internal static string BuildLocalMagicPluginJson(string idSlug, string displayName, ToolbarContent source)
    {
        string safeName = string.IsNullOrWhiteSpace(displayName) ? "AI 定制插件" : displayName.Trim();
        if (safeName.Length > 128) safeName = safeName[..128];
        string fullId = "local." + SanitizeSlug(idSlug);
        if (!ToolbarProtocol.ValidId(fullId)) fullId = "local.ai-custom";

        var cleanSegments = source.Segments
            .Select(s => new ToolbarSegment(s.Id, s.Runs, s.Indicator, null, null))
            .ToArray();
        var cleanContent = new ToolbarContent(cleanSegments, null, source.Gap, source.MaxWidth, source.BlinkPeriodMs);
        ToolbarProtocol.Validate(cleanContent);

        var root = new JsonObject
        {
            ["protocol"] = ToolbarProtocol.Name,
            ["category"] = "toolbar",
            ["id"] = fullId,
            ["displayName"] = safeName,
            ["content"] = JsonNode.Parse(JsonSerializer.Serialize(cleanContent, ToolbarProtocol.Json))
        };
        if (root["content"] is JsonObject contentObj)
        {
            contentObj.Remove("overlay");
            if (contentObj["segments"] is JsonArray segs)
            {
                foreach (var node in segs)
                {
                    if (node is JsonObject seg)
                    {
                        seg.Remove("clickAction");
                        seg.Remove("contextAction");
                        if (seg["indicator"] is null) seg.Remove("indicator");
                    }
                }
            }
        }
        string output = root.ToJsonString(new JsonSerializerOptions { WriteIndented = true });
        if (Encoding.UTF8.GetByteCount(output) > ToolbarProtocol.MaximumFrameBytes)
            throw new InvalidDataException("生成的 .magicplugin 超出 65536 字节上限。");
        return output;
    }

    internal static string SanitizeSlug(string raw)
    {
        string lower = (raw ?? "").Trim().ToLowerInvariant();
        string cleaned = NonSlug.Replace(lower, "-").Trim('-');
        if (cleaned.Length == 0 || !char.IsAsciiLetter(cleaned[0]))
            cleaned = "ai-" + cleaned.TrimStart('-');
        if (cleaned.Length > 80) cleaned = cleaned[..80];
        return cleaned;
    }
}
