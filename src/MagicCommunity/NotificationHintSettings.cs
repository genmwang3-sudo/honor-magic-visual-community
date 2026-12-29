using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;
using static MagicCommunity.NativeSystemPanel;

namespace MagicCommunity;

internal enum NotificationHintKind { InputMethod, Volume, Brightness, Application, Browser }

internal sealed record NotificationHintPreferences
{
    public bool InputMethod { get; init; } = true;
    public bool Volume { get; init; } = true;
    public bool Brightness { get; init; } = true;
    public bool Application { get; init; } = true;
    public bool Browser { get; init; } = true;

    internal NotificationHintPreferences With(NotificationHintKind kind, bool enabled) => kind switch
    {
        NotificationHintKind.InputMethod => this with { InputMethod = enabled },
        NotificationHintKind.Volume => this with { Volume = enabled },
        NotificationHintKind.Brightness => this with { Brightness = enabled },
        NotificationHintKind.Application => this with { Application = enabled },
        NotificationHintKind.Browser => this with { Browser = enabled },
        _ => throw new ArgumentOutOfRangeException(nameof(kind))
    };

    internal void Project(JsonObject projected, JsonElement snapshot, JsonElement notifications, bool quiet)
    {
        var flyouts = projected["flyouts"]?.AsObject() ?? new JsonObject();
        if (flyouts.Parent is null) projected["flyouts"] = flyouts;
        flyouts["showInputMethodChange"] = InputMethod;
        flyouts["showVolumeChange"] = Volume;
        flyouts["showBrightnessChange"] = Brightness;
        flyouts["showNotifications"] = Application;
        flyouts["showBrowserNotifications"] = Browser;
        // Windows DND mutes all banners. With mixed routing the Windows
        // banners must stay available for the category sent back to Windows.
        projected["silenceWindowsNotificationBanners"] = quiet || (Application && Browser &&
            projected["notificationAccess"]?.GetValue<bool>() == true);
        projected.Remove("notification");
        if (!Application && !Browser) return;
        foreach (var item in Array(notifications, "notifications")
            .OrderByDescending(item => Text(item, "createdFileTime"), StringComparer.Ordinal))
        {
            string appId = Text(item, "appId");
            bool browser = NativeNotificationWindows.BrowserSource(appId, snapshot, []);
            if (!(browser ? Browser : Application)) continue;
            projected["notification"] = new JsonObject
            {
                ["key"] = Text(item, "id"),
                ["appId"] = appId,
                ["title"] = Text(item, "appName"),
                ["originIconPath"] = Text(notifications,"access")=="allowed" ? NotificationOrigin(item) : "",
                ["detail"] = string.Join("\n", Array(item, "text").Select(value => value.GetString() ?? "")),
                ["time"] = NotificationHintIcon.Time(item),
                ["browser"] = browser
            };
            return;
        }
    }
}

internal sealed class NotificationHintSettings
{
    private const string RelativePath = "data/notification-hints.json";
    private readonly string path;
    private readonly object gate = new();
    private readonly SemaphoreSlim writer = new(1, 1);
    private NotificationHintPreferences current, committed;
    internal NotificationHintPreferences Current { get { lock (gate) return current; } }
    internal NotificationHintPreferences Committed { get { lock (gate) return committed; } }
    internal event Action? Changed;

    internal NotificationHintSettings(string root)
    {
        path = Path.Combine(root, RelativePath);
        current = committed = Read();
    }

    internal Task Set(NotificationHintKind kind, bool enabled)
    {
        NotificationHintPreferences edited;
        lock (gate)
        {
            edited = current.With(kind, enabled);
            if (edited == current) return Task.CompletedTask;
            current = edited;
        }
        return Flush(edited);
    }

    private async Task Flush(NotificationHintPreferences edited)
    {
        await writer.WaitAsync().ConfigureAwait(false);
        try
        {
            lock (gate)
                if (!ReferenceEquals(current, edited) || committed == edited) return;
            await Task.Run(() =>
            {
                CheckTarget();
                StateStore.AtomicWrite(path, JsonSerializer.Serialize(edited), null);
            }).ConfigureAwait(false);
            lock (gate) committed = edited;
            Changed?.Invoke();
        }
        catch
        {
            lock (gate)
                if (ReferenceEquals(current, edited)) current = committed;
            throw;
        }
        finally { writer.Release(); }
    }

    private void CheckTarget()
    {
        if (File.Exists(path) && (File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0)
            throw new IOException("通知提醒设置不能保存到链接。");
    }

    private NotificationHintPreferences Read()
    {
        try
        {
            CheckTarget();
            using var file = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
            if (file.Length <= 1024 && JsonSerializer.Deserialize<NotificationHintPreferences>(file) is { } saved)
                return saved;
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or JsonException)
        { System.Diagnostics.Debug.WriteLine(error); }
        return new();
    }
}
