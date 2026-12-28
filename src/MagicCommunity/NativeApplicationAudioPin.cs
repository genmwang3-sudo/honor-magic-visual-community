using System.IO;
using System.Text;
using System.Text.Json;

namespace MagicCommunity;

// Audio associations are separate from real Dock placement/icon configuration.
// A link remembers ownership so removing audio never deletes a pre-existing pin.
internal sealed class NativeApplicationAudioPin
{
    internal sealed record DockLink(NativeApplicationAudio.Identity App, string RowId, bool Owned);
    private sealed record Preferences(NativeApplicationAudio.Identity? Card = null, DockLink[]? Dock = null);
    internal const int MaximumDockLinks = 32, MaximumBytes = 1024 * 1024;
    private readonly object gate = new();
    private readonly string? path;
    private readonly Action<string, string>? write;
    private NativeApplicationAudio.Identity? card;
    private DockLink[] dock = [];
    internal NativeApplicationAudio.Identity? Card { get { lock (gate) return card; } }
    internal DockLink[] Dock { get { lock (gate) return dock.ToArray(); } }
    internal static bool Valid(DockLink? value) => value is { App: not null, RowId: { Length: > 0 and <= 96 } } && NativeApplicationAudio.Valid(value.App) && !value.RowId.Any(char.IsControl) && (!value.Owned || value.RowId == NativeApplicationAudio.DockId(value.App));
    internal NativeApplicationAudioPin(string? directory = null, Action<string, string>? write = null)
    {
        this.write = write;
        if (directory is null) return;
        path = Path.Combine(directory, "application-audio-pins.json");
        try {
            if (File.Exists(path) && new FileInfo(path).Length <= MaximumBytes && (File.GetAttributes(path) & FileAttributes.ReparsePoint) == 0) {
                var stored = JsonSerializer.Deserialize<Preferences>(File.ReadAllText(path));
                if (NativeApplicationAudio.Valid(stored?.Card)) card = stored!.Card;
                dock = (stored?.Dock ?? []).Where(Valid).GroupBy(x => x.App.Key, StringComparer.Ordinal).Where(x => x.Count() == 1).Select(x => x.Single()).Take(MaximumDockLinks).ToArray();
            }
        } catch (Exception error) when (error is IOException or UnauthorizedAccessException or JsonException or ArgumentException) { }
    }
    private void Save(NativeApplicationAudio.Identity? nextCard, DockLink[] nextDock)
    {
        string value = JsonSerializer.Serialize(new Preferences(nextCard, nextDock));
        if (Encoding.UTF8.GetByteCount(value) > MaximumBytes) throw new InvalidDataException("应用音频固定记录已达到大小上限。");
        if (path is not null && write is not null) write(path, value);
        card = nextCard; dock = nextDock;
    }
    internal void Set(NativeApplicationAudio.Identity? app)
    {
        if (app is not null && !NativeApplicationAudio.Valid(app)) throw new InvalidDataException("应用身份已变化，请重新选择。");
        lock (gate) Save(app, dock);
    }
    internal void SetDock(string key, DockLink? link)
    {
        if (link is not null && (!Valid(link) || link.App.Key != key)) throw new InvalidDataException("Dock 应用身份已变化。");
        lock (gate) {
            var next = dock.Where(x => x.App.Key != key).ToList();
            if (link is not null) next.Add(link);
            if (next.Count > MaximumDockLinks) throw new InvalidDataException("最多关联 32 个应用音频来源。");
            Save(card, next.ToArray());
        }
    }
}
