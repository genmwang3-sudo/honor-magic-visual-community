namespace MagicCommunity;

public sealed partial class DesktopContextMenu
{
    private readonly Func<bool?> recycleQuery;
    private readonly Action recycleEmpty;
    private readonly Func<bool> recycleRename;
    public DesktopContextMenu():this(RecycleBinWatch.QueryFull,EmptyRecycleBin,RecycleBinRename.Run){}
    // Per-session adapters keep side-effectful namespace commands replaceable
    // by exact owned Shell fixtures; no mutable global command hook.
    internal DesktopContextMenu(Func<bool?> query,Action empty,Func<bool> rename){recycleQuery=query;recycleEmpty=empty;recycleRename=rename;}

    // Canonical Shell verbs are case-insensitive; keep Entry.Verb and Index
    // untouched so the same queried COM command is invoked, including providers.
    internal static string? RecycleKey(string? verb)=>verb?.ToLowerInvariant() switch{
        "open"=>"open","empty"=>"empty-bin","link"=>"link","rename"=>"rename",
        "pintohome"=>"pintohome","pintostartscreen"=>"pintostartscreen","properties"=>"properties",_=>null};
    internal static Entry[] RecyclePrimary(IEnumerable<Entry> rows)=>
        new[]{"rename","open","empty-bin","link","pintohome","pintostartscreen","properties"}
            .Select(key=>rows.FirstOrDefault(row=>!row.Separator&&row.Key==key)).OfType<Entry>().ToArray();

    // Match the Dock's independent STA transaction and foreground handshake.
    // The menu worker may end with the desktop; the confirmation worker must not.
    internal static void EmptyRecycleBin()=>RecycleBinCommand.Execute().GetAwaiter().GetResult();
}
