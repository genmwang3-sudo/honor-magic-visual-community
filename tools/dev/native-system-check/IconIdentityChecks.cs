using System.Runtime.InteropServices;
using System.Text.Json;
using MagicCommunity;
internal static class IconIdentityChecks
{
    internal static void Run(string output)
    {
        string owned=Path.Combine(Path.GetDirectoryName(Path.GetFullPath(output))!,"icon-identity-owned");
        if(Directory.Exists(owned))throw new IOException("Use a fresh owned fixture directory.");Directory.CreateDirectory(owned);
        var checks=new Dictionary<string,bool>();void Check(string name,bool pass){checks[name]=pass;if(!pass)throw new InvalidDataException(name);}
        string exe=Path.Combine(owned,"msedge.exe"),custom=Path.Combine(owned,"custom.ico"),steam=Path.Combine(owned,"steam.exe");
        foreach(var file in new[]{exe,custom,steam})File.WriteAllText(file,"Owned fixture, never executed");
        Check("executable-identity",ApplicationIconIdentity.Resolve(exe)==exe);
        Check("missing-file-never-themed",ApplicationIconIdentity.Resolve(Path.Combine(owned,"QQ.exe"))=="");
        Check("display-name-not-trusted",ApplicationIconIdentity.Resolve(Path.Combine(owned,"ChatGPT.txt"))=="");
        Check("unc-not-resolved",ApplicationIconIdentity.Resolve(@"\\invalid\share\QQ.exe")=="");
        Check("real-target-wins-unrecognized-aumid",ApplicationIconIdentity.Resolve(exe,"unrecognized.custom.id")==exe);
        Check("system-package-case-folding",ApplicationIconIdentity.Resolve("","Windows.ImmersiveControlPanel_cw5n1h2txyewy!Microsoft.Windows.ImmersiveControlPanel")=="aumid:windows.immersivecontrolpanel_cw5n1h2txyewy!microsoft.windows.immersivecontrolpanel");
        Check("package-identity-retained",ApplicationIconIdentity.Resolve("","Fixture_123!App")=="aumid:Fixture_123!App");
        Check("generic-shell-arguments-not-themed",ApplicationIconIdentity.Target(steam,"-silent")=="");
        Check("steam-app-id",ApplicationIconIdentity.Target(steam,"-applaunch 730")=="steam:730");
        Check("pwa-target-not-browser",ApplicationIconIdentity.Target(exe,"--app-id=owned")=="");
        string url=Path.Combine(owned,"Renamed game.url");File.WriteAllText(url,"[InternetShortcut]\r\nURL=steam://rungameid/431960\r\n");Check("steam-shortcut",ApplicationIconIdentity.Resolve(url)=="steam:431960");
        File.WriteAllText(url,"[InternetShortcut]\r\nURL=https://example.invalid/QQ.exe");Check("website-not-application",ApplicationIconIdentity.Resolve(url)=="");
        Exception? failure=null;var thread=new Thread(()=>{
            object? shell=null,link=null;
            try{
                shell=Activator.CreateInstance(Type.GetTypeFromProgID("WScript.Shell",true)!);
                string path=Path.Combine(owned,"Misleading QQ name.lnk");link=((dynamic)shell!).CreateShortcut(path);((dynamic)link).TargetPath=exe;((dynamic)link).Save();
                var before=File.ReadAllBytes(path);Check("shortcut-uses-real-target",ApplicationIconIdentity.Resolve(path)==exe);Check("resolution-does-not-rewrite-shortcut",before.SequenceEqual(File.ReadAllBytes(path)));
                ((dynamic)link).IconLocation=custom;((dynamic)link).Save();Check("custom-shortcut-icon-kept",ApplicationIconIdentity.Resolve(path)=="");
            }catch(Exception e){failure=e;}finally{foreach(var value in new[]{link,shell})if(value is not null&&Marshal.IsComObject(value))Marshal.FinalReleaseComObject(value);}
        }){IsBackground=true};thread.SetApartmentState(ApartmentState.STA);thread.Start();if(!thread.Join(15000))throw new TimeoutException("Owned STA probe timed out");if(failure is not null)throw failure;
        Check("virtual-this-pc-identity", ApplicationIconIdentity.Resolve("", ApplicationIconIdentity.ThisPc) ==
            ApplicationIconIdentity.AppIdentity(ApplicationIconIdentity.ThisPc.ToLowerInvariant()));
        Check("browser-hosted-app-keeps-registered-identity", ApplicationIconIdentity.Resolve(exe, "Fixture_Web!App") ==
            "aumid:Fixture_Web!App");
        Check("browser-app-argument-does-not-identify-as-edge", ApplicationIconIdentity.Target(exe, "--app=https://example.invalid") == "");
        CheckDockProjection(Check);
        File.WriteAllText(output,JsonSerializer.Serialize(new{allPass=true,checks,scope="Owned fake files and shortcuts; no application executed or user shortcuts changed"},new JsonSerializerOptions{WriteIndented=true}));
    }

    private static void CheckDockProjection(Action<string, bool> check)
    {
        JsonElement Rows(string pinId, string shellId, string resolvedPath, bool custom, string arguments, string windowExe, string windowId, string extraAumid = "")
        {
            var pin = new { kind = "application", id = "pin", target = @"C:\Fixture\QQ.lnk", displayName = "QQ", pinned = true, aumid = pinId };
            var config = JsonSerializer.SerializeToElement(new
            {
                protocol = "Magic.System.Configuration/1", schemaVersion = 1,
                toolbar = new { }, dock = new { sections = new { left = new[] { pin } } }
            });
            var windows = new List<object> { new { id = "running", hwnd = "101", title = "Active window", executable = windowExe, aumid = windowId } };
            if (extraAumid.Length != 0)
                windows.Add(new { id = "other", hwnd = "102", title = "Other window", executable = windowExe, aumid = extraAumid,
                    applicationName = "Installed website" });
            var snapshot = JsonSerializer.SerializeToElement(new { protocol = NativeSystemClient.Protocol, windows });
            var launches = JsonSerializer.SerializeToElement(new { items = new[] { new { id = "pin", target = resolvedPath, aumid = shellId, customIcon = custom, arguments } } });
            var view = NativeSystemPresentation.Project(snapshot, config, new Dictionary<string, JsonElement> { ["launches"] = launches });
            return JsonSerializer.SerializeToElement(view["dock"]!["left"]!.AsArray().Concat(view["dock"]!["center"]!.AsArray()).ToArray());
        }
        const string qq = @"C:\Fixture\QQ.exe", link = @"C:\Fixture\QQ.lnk", id = "Fixture.Tencent.QQ";
        var matched = Rows("", id, link, false, "", qq, id);
        check("opaque-pin-associates-by-shortcut-app-id", matched.GetArrayLength() == 1 &&
            matched[0].GetProperty("windows").GetArrayLength() == 1 && matched[0].GetProperty("iconIdentity").GetString() == qq);
        check("pin-keeps-original-launch-target", matched[0].GetProperty("path").GetString() == link);
        var custom = Rows("", id, link, true, "", qq, id);
        check("exact-match-respects-explicit-shortcut-artwork", custom.GetArrayLength() == 1 && custom[0].GetProperty("customIcon").GetBoolean());
        var separate = Rows("", "", @"C:\Other\QQ.exe", false, "", qq, "");
        check("same-executable-name-alone-does-not-merge", separate.GetArrayLength() == 2);
        const string browser = @"C:\Fixture\msedge.exe", webId = "Fixture.PWA!App";
        var shared = Rows(webId, "", browser, false, "--app-id=fixture", browser, webId, "Fixture.Browser");
        check("shared-browser-keeps-distinct-application-ids", shared.GetArrayLength() == 2 &&
            shared[0].GetProperty("windows").GetArrayLength() == 1 && shared[0].GetProperty("iconIdentity").GetString() == "aumid:" + webId);
        var unknown = Rows(webId, "", browser, false, "--app-id=fixture", browser, "");
        check("browser-with-unknown-id-cannot-claim-the-web-pin", unknown.GetArrayLength() == 2 && unknown[0].GetProperty("windows").GetArrayLength() == 0);
        var browserPin = Rows("", "", browser, false, "", browser, webId, "Fixture.Browser");
        check("unqualified-browser-pin-does-not-claim-a-separate-web-app", browserPin.GetArrayLength() == 2 &&
            browserPin[0].GetProperty("windows").GetArrayLength() == 1 &&
            browserPin[1].GetProperty("iconIdentity").GetString() == "aumid:" + webId &&
            browserPin[1].GetProperty("path").GetString() == "");
        var site = Rows("MSEdge", "", browser, false, "", browser, "MSEdge", webId)[1];
        check("site-name-comes-from-windows-registration-rather-than-the-browser-or-document-title",
            site.GetProperty("label").GetString() == "Installed website" &&
            site.GetProperty("umid").GetString() == webId &&
            site.GetProperty("path").GetString() == "");
    }
}
