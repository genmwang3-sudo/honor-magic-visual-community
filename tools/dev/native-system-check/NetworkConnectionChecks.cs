using MagicCommunity;
using System.Text.Json;
using System.Text.Json.Nodes;

internal static class NetworkConnectionChecks
{
    internal static void Run(string output,string? nativeReport=null)
    {
        Directory.CreateDirectory(output);var checks=new Dictionary<string,bool>();var fixtures=new JsonArray();
        void Check(string name,bool pass){checks[name]=pass;if(!pass)throw new InvalidDataException(name);}
        using var config=JsonDocument.Parse("""
        {"protocol":"Magic.System.Configuration/1","schemaVersion":1,"toolbar":{"sections":{"left":[{"id":"net","kind":"module","module":"magic.network"}],"center":[],"right":[]}},"dock":{"sections":{"left":[],"center":[],"right":[{"id":"net","kind":"module","module":"magic.network"}]}}}
        """);
        using var snapshot=JsonDocument.Parse("""{"protocol":"Magic.System.Native/1","windows":[],"displays":[{"id":"owned","left":0,"top":0,"width":1920,"height":1080,"dpi":96,"primary":true}]}""");
        JsonElement Value(object value)=>JsonSerializer.SerializeToElement(value);
        var radios=new[]{new{id="wireless-one",state=1,radioOn=true,signal=18},new{id="wireless-two",state=1,radioOn=true,signal=73}};
        void Case(string name,JsonElement provider,string medium,bool connected,string icon,bool known=true,double? signal=null)
        {
            var value=NativeNetworkConnection.Read(provider);Check(name+":selected-medium",value.Medium==medium&&value.Connected==connected&&value.Known==known&&value.Icon==icon);
            if(signal.HasValue)Check(name+":selected-adapter-signal",value.Signal==signal.Value);
            var providers=new Dictionary<string,JsonElement>{{"wifi",provider}};
            var projection=NativeSystemPresentation.Project(snapshot.RootElement,config.RootElement,providers);
            foreach(string surface in new[]{"toolbar","dock"}){
                var row=new[]{"left","center","right"}.SelectMany(section=>projection[surface]![section]!.AsArray()).Single(n=>n?["nativeModule"]?.GetValue<string>()=="magic.network")!.AsObject();
                Check(name+":"+surface+"-state",row["networkMedium"]!.GetValue<string>()==medium&&row["dockOnline"]!.GetValue<bool>()==(connected&&icon is not ("wifi-off" or "unplug"))&&row["networkStateKnown"]!.GetValue<bool>()==known&&row["dockWifi"]!.GetValue<bool>()==(medium=="wifi"));
                Check(name+":"+surface+"-label",row["label"]!.GetValue<string>()==value.Label&&row["tooltip"]!.GetValue<string>()==value.Label);
                if(signal.HasValue)Check(name+":"+surface+"-signal",row["wifiSignal"]!.GetValue<double>()==signal.Value);
                fixtures.Add(new JsonObject{["name"]=name+":"+surface,["row"]=row.DeepClone(),["expectedIcon"]=icon});
            }
            var panel=NativeSystemPanel.Build("@magic/quick-settings",new(default,default,providers));
            var tile=panel.Data["rows"]!.AsArray().Single(row=>row?["id"]?.GetValue<string>()=="quick-network")!;
            Check(name+":control-center-icon",tile["centerIcon"]!.GetValue<string>()==icon);
            if(!value.Online)Check(name+":center-status",tile["label"]!.GetValue<string>()==value.Label);
            Check(name+":navigation-preserved",panel.Commands["quick-network"].Local=="panel");
            if(medium=="ethernet")Check(name+":wired-tile-state",tile["active"]!.GetValue<bool>()==connected&&!tile["label"]!.GetValue<string>().Contains("未知"));
        }
        Case("wired-while-two-wifi-connected",Value(new{available=true,connection=new{known=true,connected=true,medium="ethernet",adapterId="wired",internetAvailable=true},interfaces=radios}),"ethernet",true,"cable");
        Case("wired-without-wlan",Value(new{available=true,wirelessAvailable=false,connection=new{known=true,connected=true,medium="ethernet",internetAvailable=true},interfaces=Array.Empty<object>()}),"ethernet",true,"cable");
        Case("wired-local-without-internet",Value(new{available=true,connection=new{known=true,connected=true,medium="ethernet",internetAvailable=false},interfaces=Array.Empty<object>()}),"ethernet",true,"unplug");
        Case("wired-profile-disconnected",Value(new{available=true,connection=new{known=true,connected=false,medium="ethernet"},interfaces=Array.Empty<object>()}),"ethernet",false,"unplug");
        foreach(bool online in new[]{true,false,true}){
            var status=Value(new{available=true,connection=new{known=true,connected=true,medium="wifi",adapterId="wireless-two",internetAvailable=online},interfaces=radios});
            Case("wifi-transition-"+checks.Count,status,"wifi",true,online?"wifi":"wifi-off",signal:73);
            Check("wifi-status-"+checks.Count,NativeNetworkConnection.Read(status).Label==(online?"Wi-Fi（已联网）":"Wi-Fi（无 Internet）"));
        }
        Case("wifi-selected-not-first-adapter",Value(new{available=true,connection=new{known=true,connected=true,medium="wifi",adapterId="WIRELESS-TWO"},interfaces=radios}),"wifi",true,"wifi",signal:73);
        Case("vpn-or-other-medium",Value(new{available=true,connection=new{known=true,connected=true,medium="other"},interfaces=radios}),"other",true,"network");
        Case("no-selected-connection",Value(new{available=true,connection=new{known=true,connected=false,medium="none"},interfaces=Array.Empty<object>()}),"none",false,"unplug");
        Case("explicit-read-failure-not-inferred-from-wifi",Value(new{available=false,connection=new{known=false,connected=false,medium="unknown"},interfaces=radios}),"unknown",false,"network",known:false);
        Case("legacy-wlan",Value(new{available=true,interfaces=radios}),"wifi",true,"wifi",signal:18);
        Case("legacy-disconnected",Value(new{available=true,interfaces=new[]{new{id="off",state=4,radioOn=false}}}),"wifi",false,"wifi-off");
        Case("legacy-unavailable",Value(new{available=false,interfaces=Array.Empty<object>()}),"unknown",false,"network",known:false);
        Case("legacy-stale-rows-after-failure",Value(new{available=false,interfaces=radios}),"unknown",false,"network",known:false);
        Check("connection-query-failure-keeps-no-false-cable",NativeNetworkConnection.Read(Value(new{connection=new{known=false,medium="ethernet",connected=false}})).Icon=="network");
        if(nativeReport is not null){
            using var native=JsonDocument.Parse(File.ReadAllText(nativeReport));
            foreach(var entry in native.RootElement.GetProperty("fixtures").EnumerateArray()){
                var connection=entry.GetProperty("connection");string medium=connection.GetProperty("medium").GetString()!;
                string icon=!connection.GetProperty("known").GetBoolean()?"network":
                    !connection.GetProperty("internetAvailable").GetBoolean()?(medium=="wifi"?"wifi-off":"unplug"):
                    medium=="ethernet"?"cable":medium=="wifi"?"wifi":"network";
                Case("native:"+entry.GetProperty("name").GetString(),Value(new{available=true,connection,interfaces=radios}),medium,connection.GetProperty("connected").GetBoolean(),icon,connection.GetProperty("known").GetBoolean());
            }
        }
        File.WriteAllText(Path.Combine(output,"fixtures.json"),fixtures.ToJsonString());
        File.WriteAllText(Path.Combine(output,"checks.json"),JsonSerializer.Serialize(new{allPass=checks.Values.All(x=>x),checks,scope="Actual production projection/control-center with owned JSON; no network or desktop changes."},new JsonSerializerOptions{WriteIndented=true}));
    }
}
