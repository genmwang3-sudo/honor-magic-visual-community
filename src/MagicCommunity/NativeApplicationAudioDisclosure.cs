namespace MagicCommunity;

// One music-popup lifetime. A persisted display preference never persists an
// expanded drawer; replies/close from an old popup cannot alter its replacement.
internal sealed class NativeApplicationAudioDisclosure
{
    private readonly object gate = new();
    private long generation;
    private bool expanded;
    internal long Generation { get { lock (gate) return generation; } }
    internal bool Wanted(bool shown) { lock (gate) return shown && generation > 0 && expanded; }
    internal void Open(long next) { lock (gate) { generation = next; expanded = false; } }
    internal bool Set(long owner, bool next) { lock (gate) { if (owner <= 0 || owner != generation) return false; expanded = next; return true; } }
    internal bool Close(long owner) { lock (gate) { if (owner <= 0 || owner != generation) return false; generation = 0; expanded = false; return true; } }
}
