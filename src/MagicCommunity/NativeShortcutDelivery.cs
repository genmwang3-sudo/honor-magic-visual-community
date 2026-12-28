using System.Text.Json;
namespace MagicCommunity;
// One atomic sequence/mode snapshot from the backend. Separate mode epochs are
// retained for old backends; they must not reorder coalesced Win/A/N requests.
internal readonly record struct NativeShortcutDelivery(bool Ordered,long Sequence,int Mode)
{
    internal static NativeShortcutDelivery Read(JsonElement snapshot)
    {
        static double Number(JsonElement e,string key)=>e.ValueKind==JsonValueKind.Object&&e.TryGetProperty(key,out var v)&&v.ValueKind==JsonValueKind.Number&&v.TryGetDouble(out var n)?n:0;
        double sequence=Number(snapshot,"shortcutSequence"),mode=Number(snapshot,"shortcutMode");
        return sequence>=1&&sequence<=9007199254740991&&Math.Truncate(sequence)==sequence&&mode is 1 or 2 or 4 or 8
            ?new(true,(long)sequence,(int)mode):default;
    }
}
