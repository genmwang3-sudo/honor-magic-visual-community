using MagicCommunity;
using System.Text.Json;
using System.Text.RegularExpressions;

var checks = new Dictionary<string, bool>();
void Check(string name, bool pass) { checks.Add(name, pass); if (!pass) throw new InvalidOperationException(name); }
var options = new JsonSerializerOptions { WriteIndented = true };
try
{
    var expected = new Dictionary<string, string> {
        ["installed-apps"]="uri", ["mobility"]="process", ["power-options"]="uri", ["event-viewer"]="process",
        ["system"]="uri", ["device-manager"]="process", ["network"]="uri", ["disk-management"]="process",
        ["computer-management"]="process", ["powershell"]="process", ["powershell-admin"]="process",
        ["task-manager"]="process", ["settings"]="uri", ["explorer"]="process", ["search"]="uri", ["run"]="run",
        ["sign-out"]="process", ["sleep"]="power", ["restart"]="power", ["shutdown"]="power", ["desktop"]="desktop"
    };
    string renderer = File.ReadAllText(args[1]);
    var menuKeys = Regex.Matches(renderer, "\\{L\"[^\"]*\",L\"([^\"]+)\",L\"[^\"]*\"\\}")
        .Select(match => match.Groups[1].Value).Where(key => key != "power-menu").ToArray();
    Check("every-rendered-destination-has-an-exact-handler", menuKeys.Length == expected.Count && menuKeys.Distinct().Count() == menuKeys.Length && expected.Keys.ToHashSet().SetEquals(menuKeys));
    foreach (var (key, kind) in expected)
    {
        var plan = NativeWindowsQuickLinks.Resolve(key);
        Check(key + "-domain", plan.Kind == kind);
        if (kind is "uri" or "process")
        {
            var info = NativeWindowsQuickLinks.StartInfo(plan);
            Check(key + "-uses-shell-with-fixed-target", info.UseShellExecute && info.FileName == plan.Target);
            Check(key + "-elevates-only-explicit-admin", (info.Verb == "runas") == (key == "powershell-admin"));
            if (kind == "process") Check(key + "-absolute-existing-system-target", Path.IsPathFullyQualified(info.FileName) && File.Exists(info.FileName));
        }
    }
    foreach (string key in new[] { "event-viewer", "device-manager", "disk-management", "computer-management" })
    {
        var info = NativeWindowsQuickLinks.StartInfo(NativeWindowsQuickLinks.Resolve(key));
        Check(key + "-fixed-mmc-file-argument", Path.GetFileName(info.FileName).Equals("mmc.exe", StringComparison.OrdinalIgnoreCase) && info.ArgumentList.Count == 1 && File.Exists(info.ArgumentList[0]));
    }
    foreach (string key in new[] { "powershell", "powershell-admin" })
    {
        var info = NativeWindowsQuickLinks.StartInfo(NativeWindowsQuickLinks.Resolve(key));
        string directory = key == "powershell" ? Environment.GetFolderPath(Environment.SpecialFolder.UserProfile) : Environment.SystemDirectory;
        Check(key + "-explicit-default-directory", Path.IsPathFullyQualified(info.WorkingDirectory) && info.WorkingDirectory.Equals(directory, StringComparison.OrdinalIgnoreCase));
        Check(key + "-default-directory-exists", Directory.Exists(info.WorkingDirectory));
        Check(key + "-preserves-profile-and-empty-arguments", info.ArgumentList.Count == 0 && info.Arguments.Length == 0);
        string previous = Environment.CurrentDirectory;
        try
        {
            Environment.CurrentDirectory = Path.GetTempPath();
            Check(key + "-does-not-inherit-host-directory", NativeWindowsQuickLinks.StartInfo(NativeWindowsQuickLinks.Resolve(key)).WorkingDirectory == info.WorkingDirectory);
        }
        finally { Environment.CurrentDirectory = previous; }
    }
    foreach (string key in expected.Where(pair => pair.Value is "process" or "uri").Select(pair => pair.Key).Except(new[] { "powershell", "powershell-admin" }))
        Check(key + "-retains-existing-directory-policy", NativeWindowsQuickLinks.StartInfo(NativeWindowsQuickLinks.Resolve(key)).WorkingDirectory.Length == 0);
    Check("logout-has-no-force-or-arbitrary-arguments", NativeWindowsQuickLinks.StartInfo(NativeWindowsQuickLinks.Resolve("sign-out")).ArgumentList.SequenceEqual(new[] { "/l" }));
    foreach (string key in new[] { "", "C:\\Windows\\System32\\cmd.exe", "powershell -Command whoami", "SHUTDOWN", "run\n", "https://example.invalid" })
    {
        bool denied = false; try { NativeWindowsQuickLinks.Resolve(key); } catch (InvalidDataException) { denied = true; }
        Check("reject-" + checks.Count, denied);
    }
    Check("start-dock-projection-accepted", NativeWindowsQuickLinks.OfferedBy(JsonSerializer.SerializeToElement(new { nativeModule="magic.start", nativeSurface="dock", type="Plugin" })));
    foreach (var projection in new object[] { new { nativeModule="magic.start", nativeSurface="toolbar", type="Plugin" }, new { nativeModule="magic.recycle", nativeSurface="dock", type="Plugin" }, new { nativeModule="magic.start", nativeSurface="dock", type="AppOrFile" }, new { nativeModule=1, nativeSurface="dock", type="Plugin" }, new { } })
        Check("reject-unoffered-module-" + checks.Count, !NativeWindowsQuickLinks.OfferedBy(JsonSerializer.SerializeToElement(projection)));
    File.WriteAllText(args[0], JsonSerializer.Serialize(new { allPass=true, count=checks.Count, checks, scope="Production action resolver and renderer catalog; validates real system paths only. No process launch, UAC, power, desktop or Run action performed." }, options));
    return 0;
}
catch (Exception error)
{
    File.WriteAllText(args[0], JsonSerializer.Serialize(new { allPass=false, count=checks.Count, checks, error=error.ToString() }, options));
    return 1;
}
