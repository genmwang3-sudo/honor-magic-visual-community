using System.Text.Json.Serialization;

namespace MagicCommunity;

// Visual identities only. These values cannot perform, repeat or roll back a
// file operation; publish them only with the successfully committed layout.
internal static class NativeFolderDissolveMotionData
{
    internal const int MemberLimit=128; // Optional visual metadata, never a file-operation limit.
    internal sealed record Member(
        [property: JsonPropertyName("sourceKey")] string SourceKey,
        [property: JsonPropertyName("destinationKey")] string DestinationKey);

    internal static object Virtual(Box folder,long revision)
    {
        var members=folder.Items.Select(item=>DesktopGridActions.ItemKey(item)).Distinct(StringComparer.Ordinal).Take(MemberLimit)
            .Select(key=>new Member(key,key)).ToArray();
        return new{ok=true,revision,folderId=folder.Id,releasedItems=members};
    }

    internal static object Physical(WindowsFolderDissolve.Plan plan,string? warning)
        =>new{ok=true,folderId=plan.Folder,physicalOperation="dissolve",warning,
            releasedItems=plan.Entries.Take(MemberLimit).Select(entry=>new Member(
                DesktopGridActions.ItemKey(new(){Target=entry.Source}),
                DesktopGridActions.ItemKey(new(){Target=entry.Destination}))).ToArray()};
}
