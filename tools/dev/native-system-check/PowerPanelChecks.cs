using System.Text.Json;
using System.Text.Json.Nodes;
using MagicCommunity;

static class PowerPanelChecks
{
    public static JsonArray Run(Dictionary<string,bool> checks)
    {
        void Check(string key,bool ok){checks[key]=ok;if(!ok)throw new InvalidOperationException(key);}
        var fixtures=new JsonArray();
        NativeSystemPanel Build(string power,bool honor=true, NativeSystemPanel.HonorView? view=null){
            using var config=JsonDocument.Parse("{}");using var snapshot=JsonDocument.Parse("{\"system\":{\"power\":"+power+"}}");
            return NativeSystemPanel.Build("@magic/quick-settings",new(config.RootElement,snapshot.RootElement,new Dictionary<string,JsonElement>()),true,honorServices:honor,honorMode:view);
        }
        var unsigned=Build("{\"batteryPercent\":62}",false);
        Check("unsigned-honor-controls-absent",!unsigned.Commands.ContainsKey("honor-manager")&&!unsigned.Data["rows"]!.AsArray().Any(x=>x!["id"]!.GetValue<string>().StartsWith("honor-")));
        var full=Build("""{"batteryPercent":62,"acLineStatus":0,"powerSaver":1,"mode":"performance","batteries":[{"id":"0","name":"Battery A","healthPercent":84.28,"cycleCount":201},{"id":"1","name":"Battery B","healthPercent":null,"cycleCount":null}]}""");
        JsonObject Row(NativeSystemPanel panel,string id)=>panel.Data["rows"]!.AsArray().First(x=>x!["id"]!.GetValue<string>()==id)!.AsObject();
        Check("power-mode-shows-real-state",Row(full,"power-mode")["detail"]!.GetValue<string>()=="最佳性能");
        Check("saver-shows-real-state",Row(full,"saver")["detail"]!.GetValue<string>()=="已开启");
        Check("battery-model-health-cycles-retained",Row(full,"battery:0")["label"]!.GetValue<string>()=="Battery A"&&Row(full,"battery:0")["detail"]!.GetValue<string>().Contains("84%")&&Row(full,"battery:0")["detail"]!.GetValue<string>().Contains("201"));
        Check("missing-driver-fields-stay-unavailable",Row(full,"battery:1")["detail"]!.GetValue<string>()=="电池健康度 暂不可用 · 循环次数 暂不可用");
        Check("settings-links-retained",full.Commands["power-mode"].Local=="settings-uri"&&full.Commands["honor-manager"].Local=="honor-power");
        Check("honor-state-not-inferred",Row(full,"honor-mode")["detail"]!.GetValue<string>()=="读取中"&&!full.Commands.ContainsKey("honor-mode"));
        var testState = new HonorPerformance.State(0, [new(0, "智能", true, ""), new(1, "高能", false, "请连接电源"), new(3, "Hunter", true, "")]);
        var choices = Build("{}", true, new(testState, true, false));
        Check("honor-menu-expanded", choices.Commands["honor-mode"].Local=="honor-expand" && choices.Commands["honor-refresh"].Local=="honor-refresh");
        Check("honor-current-disabled",Row(choices,"honor-choice:0")["active"]!.GetValue<bool>()&&!choices.Commands.ContainsKey("honor-choice:0"));
        Check("honor-power-reason",Row(choices,"honor-choice:1")["label"]!.GetValue<string>().Contains("请连接电源")&&!choices.Commands.ContainsKey("honor-choice:1"));
        Check("honor-offered-id",choices.Commands["honor-choice:3"].Local=="honor-select"&&choices.Commands["honor-choice:3"].Arguments["mode"]!.GetValue<int>()==3);
        Check("honor-busy-no-action",!Build("{}",true,new(testState,true)).Commands.Keys.Any(k=>k.StartsWith("honor-choice:")||k=="honor-mode"));
        Check("honor-signout-hides-even-cached",!Build("{}",false,new(testState,true,false)).Data["rows"]!.AsArray().Any(x=>x!["id"]!.GetValue<string>().StartsWith("honor-")));
        Check("honor-failure-refresh-only",Build("{}",true,new(HonorPerformance.State.Unavailable("失败"),true,false)).Commands["honor-mode"].Local=="honor-refresh");
        foreach(var pair in new[]{("balanced","平衡"),("efficiency","更长续航"),("unknown","暂不可用")})Check("power-mode-"+pair.Item1,Row(Build("{\"mode\":\""+pair.Item1+"\"}"),"power-mode")["detail"]!.GetValue<string>()==pair.Item2);
        foreach (var component in new[] { "MagicFunctionHost.exe", "PerfModeSdk.dll", "Util.dll", "secure_c.dll", "log4cplus.dll" })
        {
            var absentFile=HonorSensorHost.MissingModeFile(path=>Path.GetFileName(path)!=component);
            Check("mode-missing-id-"+component,absentFile==component);
            var state=HonorPerformance.MissingModeSource(component,true);
            var recovery=Build("{}",true,new(state,false,false));
            Check("mode-missing-fallback-"+component,state.Current<0 && state.Modes.Length==0 &&
                recovery.Commands["honor-mode"].Local=="honor-power" && !recovery.Commands.ContainsKey("honor-refresh"));
        }
        Check("mode-installed", HonorSensorHost.MissingModeFile(_=>true)==null);
        var noManager=Build("{}",true,new(HonorPerformance.MissingModeSource("MagicFunctionHost.exe",false),false,false));
        Check("mode-missing-no-dead-action",!noManager.Commands.ContainsKey("honor-mode") && !noManager.Commands.ContainsKey("honor-manager"));
        var missing=Build("{\"batteryPercent\":50}");Check("battery-permission-failure-visible",Row(missing,"battery:unknown")["detail"]!.GetValue<string>().Contains("暂不可用"));
        Check("missing-saver-not-off",Row(missing,"saver")["detail"]!.GetValue<string>()=="暂不可用");
        var absent=Build("null");Check("no-battery-not-fabricated",!absent.Data["rows"]!.AsArray().Any(x=>x!["id"]!.GetValue<string>().StartsWith("battery:")));
        Check("missing-power-snapshot-safe",Row(absent,"power-mode")["detail"]!.GetValue<string>()=="暂不可用");
        foreach(var pair in new[]{("power-restored",full),("power-unavailable",missing)})fixtures.Add(new JsonObject{["id"]=pair.Item1,["kind"]="@magic/quick-settings",["width"]=360,["height"]=650,["data"]=pair.Item2.Data.DeepClone()});
        return fixtures;
    }
}
