using System.Text.Json;

namespace MagicCommunity;

// Read the selected Windows connection, not the presence or name of an adapter.
// Old provider snapshots retain their WLAN-only interpretation.
internal readonly record struct NativeNetworkConnection(bool Known,bool Connected,string Medium,string AdapterId,
    bool InternetAvailable,double Signal,bool InternetKnown=false)
{
    // Legacy WLAN snapshots only report link state. Never infer Internet loss from an absent field.
    internal bool Online => Known && Connected && (!InternetKnown || InternetAvailable);
    internal string Status => !Known ? "状态未知" : !Connected ? "未连接" :
        !InternetKnown ? "已连接" : InternetAvailable ? "已联网" : "无 Internet";
    internal string Label => (Medium switch { "ethernet"=>"以太网", "wifi"=>"Wi-Fi", _=>"网络" }) + "（" + Status + "）";
    internal string Icon => !Known?"network":!Online?(Medium=="wifi"?"wifi-off":"unplug"):
        Medium=="ethernet"?"cable":Medium=="wifi"?"wifi":"network";
    private static bool HasInternet(JsonElement row) => row.ValueKind==JsonValueKind.Object &&
        row.TryGetProperty("internetAvailable",out var flag) && flag.ValueKind is JsonValueKind.True or JsonValueKind.False;
    internal static NativeNetworkConnection Read(JsonElement provider)
    {
        var interfaces=NativeSystemPanel.Array(provider,"interfaces");
        if(provider.ValueKind==JsonValueKind.Object&&provider.TryGetProperty("connection",out var active)&&active.ValueKind==JsonValueKind.Object){
            string medium=NativeSystemPanel.Text(active,"medium");
            if(medium is not ("ethernet" or "wifi" or "other" or "none"))medium="unknown";
            string id=NativeSystemPanel.Text(active,"adapterId");
            var adapter=interfaces.FirstOrDefault(row=>StringComparer.OrdinalIgnoreCase.Equals(NativeSystemPanel.Text(row,"id"),id));
            return new(NativeSystemPanel.Flag(active,"known"),NativeSystemPanel.Flag(active,"connected"),medium,id,
                NativeSystemPanel.Flag(active,"internetAvailable"),SignalOf(adapter),HasInternet(active));
        }
        // A missing modern connection field is not permission to reuse stale
        // WLAN rows when the provider explicitly reports a failed read.
        if(provider.ValueKind!=JsonValueKind.Object||provider.TryGetProperty("available",out var available)&&available.ValueKind==JsonValueKind.False||interfaces.Length==0)
            return new(false,false,"unknown","",false,0);
        var connected=interfaces.FirstOrDefault(row=>NativeSystemPanel.Number(row,"state")==1);
        return new(interfaces.Length>0,connected.ValueKind==JsonValueKind.Object,"wifi",NativeSystemPanel.Text(connected,"id"),
            NativeSystemPanel.Flag(connected,"internetAvailable"),SignalOf(connected),HasInternet(connected));
    }
    private static double SignalOf(JsonElement adapter)
    {
        if(adapter.ValueKind==JsonValueKind.Object&&adapter.TryGetProperty("signal",out var signal)&&signal.ValueKind==JsonValueKind.Number&&signal.TryGetDouble(out double n)&&double.IsFinite(n))return Math.Clamp(n,0,100);
        var network=NativeSystemPanel.Array(adapter,"networks").FirstOrDefault(row=>NativeSystemPanel.Flag(row,"connected"));
        return NativeSystemPanel.Number(network,"signal",100);
    }
}
