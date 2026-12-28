using MagicCommunity;
using System.Text.Json;
using System.Text.Json.Nodes;

internal static class NetworkPanelChecks
{
    internal static void Run(string directory){
        directory=Path.GetFullPath(directory);Directory.CreateDirectory(directory);
        var checks=new Dictionary<string,bool>();void Check(string name,bool ok){checks.Add(name,ok);if(!ok)throw new Exception(name);}
        var variants=new[]{
            new{ssidHex="4f776e6564",authentication=7,cipher=4,profile="Magic-4f776e6564",signal=70,secured=true,connected=true},
            new{ssidHex="4f776e6564",authentication=7,cipher=4,profile="Magic-4f776e6564",signal=25,secured=true,connected=false},
            new{ssidHex="4f776e6564",authentication=9,cipher=4,profile="",signal=80,secured=true,connected=false},
            new{ssidHex="4f776e6564",authentication=1,cipher=0,profile="",signal=60,secured=false,connected=false}};
        NativeSystemPanel Build(object networks){
            var wifi=JsonSerializer.SerializeToElement(new{available=true,networkDetailsRequested=true,interfaces=new[]{new{id="owned-adapter",name="Owned Wi-Fi adapter",radioOn=true,state=1,networks}}});
            var empty=JsonSerializer.SerializeToElement(new{});return NativeSystemPanel.Build("@magic/network-popup",new NativeSystemPresentationSession.Published(empty,empty,new Dictionary<string,JsonElement>{{"wifi",wifi}}));
        }
        var panel=Build(variants);var rows=panel.Data["rows"]!.AsArray();
        var header=rows.Single(r=>r!["id"]!.GetValue<string>().StartsWith("wifi-group:"))!;
        Check("SSID has one disclosure and connected preference",header["label"]!.GetValue<string>()=="Owned"&&header["connected"]!.GetValue<bool>());
        var actions=rows.Where(r=>r?["networkTarget"] is not null&&r?["networkChoice"] is null).ToArray();
        Check("identical saved-network observations coalesce",actions.Length==9);
        foreach(var group in actions.GroupBy(r=>r!["networkTarget"]!.GetValue<string>())){
            var trio=group.ToArray();Check("ordered short action trio "+checks.Count,trio.Select(r=>r!["label"]!.GetValue<string>()).SequenceEqual(new[]{"连接","断开","不保存"}));
            Check("one connection direction enabled "+checks.Count,trio.Take(2).Count(r=>r!["enabled"]!.GetValue<bool>())==1);
        }
        Check("all security variants remain individually selectable",rows.Count(r=>r?["networkChoice"]?.GetValue<bool>()==true)==3);
        Check("saved connected configuration is preferred",header["networkPreferred"]!.GetValue<string>()==actions[0]!["networkTarget"]!.GetValue<string>());
        Check("forget offered only for saved profiles",panel.Commands.Count(x=>x.Value.Arguments["action"]?.GetValue<string>()=="forget-profile")==1);
        foreach(var command in panel.Commands.Values.Where(c=>c.Local=="wifi-connect"))Check("connect retains exact security target "+checks.Count,command.Arguments["authentication"] is not null&&command.Arguments["cipher"] is not null&&command.Arguments["interfaceId"]!.GetValue<string>()=="owned-adapter");
        foreach(var value in new[]{"{}","{\"confirmed\":false}","{\"confirmed\":\"true\"}","{\"confirmed\":1}"})using(var doc=JsonDocument.Parse(value))Check("reject unconfirmed forget "+checks.Count,!NativeSystemPanel.WifiForgetConfirmed(doc.RootElement));
        Check("explicit second click can confirm forget",NativeSystemPanel.WifiForgetConfirmed(JsonSerializer.SerializeToElement(new{confirmed=true})));
        foreach(int auth in new[]{7,9})Check("personal network password policy "+auth,NativeSystemPanel.WifiDirectSupported(auth,4)&&NativeSystemPanel.WifiPasswordRequired(auth,4));
        Check("OWE and open networks do not ask for passwords",NativeSystemPanel.WifiDirectSupported(10,4)&&!NativeSystemPanel.WifiPasswordRequired(10,4)&&NativeSystemPanel.WifiDirectSupported(1,0)&&!NativeSystemPanel.WifiPasswordRequired(1,0));
        Check("enterprise and mismatched ciphers stay on Windows authentication",!NativeSystemPanel.WifiDirectSupported(6,4)&&!NativeSystemPanel.WifiDirectSupported(9,2));
        var password=NativeSystemPanel.WifiPassword(JsonSerializer.SerializeToElement(new{interfaceId="owned-adapter",ssidHex="4f776e6564",authentication=9,cipher=4,name="Owned WPA3"}));
        Check("password panel retains WPA3 identity and value channel",password.Commands["connect-network"].Arguments["authentication"]!.GetValue<long>()==9&&password.Commands["connect-network"].Arguments["cipher"]!.GetValue<long>()==4&&password.Commands["connect-network"].ValueField=="password");
        Check("password never appears in initial panel data",!password.Data.ToJsonString().Contains("keyMaterial")&&!password.Commands["connect-network"].Arguments.ContainsKey("password"));
        var single=Build(variants.Take(1));
        Check("single configuration needs no extra chooser",single.Data["rows"]!.AsArray().All(r=>r?["networkChoice"] is null));
        var fixtures=new JsonObject{{"multiple",panel.Data.DeepClone()},{"single",single.Data.DeepClone()},{"password",password.Data.DeepClone()}};
        File.WriteAllText(Path.Combine(directory,"wifi-fixtures.json"),fixtures.ToJsonString(new(){WriteIndented=true}));
        File.WriteAllText(Path.Combine(directory,"wifi-panel-managed.json"),JsonSerializer.Serialize(new{allPass=true,count=checks.Count,checks,realNetworkActions=false},new JsonSerializerOptions{WriteIndented=true}));
        Console.WriteLine(JsonSerializer.Serialize(new{allPass=true,count=checks.Count,realNetworkActions=false}));
    }
}
