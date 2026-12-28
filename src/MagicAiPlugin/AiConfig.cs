using System.IO;
using System.Text;
using System.Text.Json;

namespace MagicAiPlugin;

internal sealed class AiConfig
{
    public string BaseUrl { get; set; } = "https://api.openai.com/v1";
    public string Model { get; set; } = "gpt-4o-mini";
    public string ApiKey { get; set; } = "";
    public string SystemPrompt { get; set; } = "";
    public string ToolbarLabel { get; set; } = "AI 助手";
    public bool EnableTools { get; set; } = true;

    internal static readonly JsonSerializerOptions Json = new()
    {
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
        PropertyNameCaseInsensitive = true,
        WriteIndented = true
    };

    internal static string ConfigPath =>
        Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "MagicAiPlugin", "config.json");

    internal static AiConfig Load()
    {
        try
        {
            if (!File.Exists(ConfigPath)) return new AiConfig();
            var info = new FileInfo(ConfigPath);
            if (info.Length > 65536) return new AiConfig();
            return JsonSerializer.Deserialize<AiConfig>(File.ReadAllText(ConfigPath, Encoding.UTF8), Json) ?? new AiConfig();
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or JsonException)
        {
            return new AiConfig();
        }
    }

    internal void Save()
    {
        string path = ConfigPath;
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        string tmp = path + ".tmp";
        File.WriteAllText(tmp, JsonSerializer.Serialize(this, Json), new UTF8Encoding(false));
        File.Move(tmp, path, overwrite: true);
    }

    internal string ResolveApiKey()
    {
        if (!string.IsNullOrWhiteSpace(ApiKey)) return ApiKey.Trim();
        string? magicKey = Environment.GetEnvironmentVariable("MAGIC_AI_API_KEY");
        if (!string.IsNullOrWhiteSpace(magicKey)) return magicKey.Trim();
        string? openAiKey = Environment.GetEnvironmentVariable("OPENAI_API_KEY");
        return string.IsNullOrWhiteSpace(openAiKey) ? "" : openAiKey.Trim();
    }
}
