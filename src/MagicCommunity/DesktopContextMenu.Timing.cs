using System.Diagnostics;

namespace MagicCommunity;

public sealed partial class DesktopContextMenu
{
    // Scalars only. Never record command strings, menu labels, CLSIDs, paths or
    // encoded pixels; these counters live only for the synchronous STA request.
    private sealed class ReadTiming
    {
        internal int Rows, VerbCalls, ArtworkCalls, InitCalls;
        internal double VerbMs, ArtworkMs, InitMs;
        internal long IconChars;
        internal RowMetrics Snapshot()=>new(Rows,VerbCalls,VerbMs,ArtworkCalls,ArtworkMs,InitCalls,InitMs,IconChars);
    }
    private ReadTiming? readTiming;
    private Func<IContextMenu>? timingProvider;
    internal sealed record RowMetrics(int rows,int verbCalls,double verbMs,int artworkCalls,double artworkMs,
        int initPopupCalls,double initPopupMs,long iconChars);
    internal sealed record RootMetrics(double bindMs,double queryMs,double readMs,double totalMs,double preparationMs,
        double classicReadMs,double supplementsMs,double modernMs,double projectMs,RowMetrics detail,
        int backgroundSource,BackgroundFailure[] backgroundFailures);
    internal sealed record ArtworkMetrics(int lookups,int hits,int sourceQueries,int encoded,int smallEncoded,double loadMs,double sourceMs,double encodeMs);
    internal sealed record ChildMetrics(string kind,bool cached,double totalMs,double rootProbeMs,double resolveMs,
        double readMs,double newArtworkMs,ArtworkMetrics newArtwork,RowMetrics detail);
    internal ChildMetrics? ChildrenTiming {get;private set;}
}
