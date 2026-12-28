using System.IO;
using System.Runtime.InteropServices;
using System.Xml.Linq;

namespace MagicCommunity;

internal static class Win32LogonTask
{
    internal const string NamePrefix = "MagicCommunityDesktop.Logon.";
    internal const string Source = "MagicCommunity.LogonTask/1";
    internal const string Arguments = "--logon --scheduled-logon";
    private const int InteractiveToken = 3;
    private const int Create = 2;
    private const int Update = 4;
    private static readonly XNamespace Schema = "http://schemas.microsoft.com/windows/2004/02/mit/task";

    internal static string Definition(string codeRoot, string sid)
    {
        XElement Node(string name, object value) => new(Schema + name, value);
        return new XElement(Schema + "Task", new XAttribute("version", "1.2"),
            Node("RegistrationInfo", new[] { Node("Source", Source), Node("Description", "Magic 视界社区版 · 登录启动") }),
            Node("Triggers", Node("LogonTrigger", new[] { Node("Enabled", true), Node("UserId", sid) })),
            Node("Principals", new XElement(Schema + "Principal", new XAttribute("id", "Account"),
                Node("UserId", sid), Node("LogonType", "InteractiveToken"), Node("RunLevel", "LeastPrivilege"))),
            Node("Settings", new[]
            {
                Node("MultipleInstancesPolicy", "IgnoreNew"),
                Node("DisallowStartIfOnBatteries", false), Node("StopIfGoingOnBatteries", false),
                Node("ExecutionTimeLimit", "PT0S")
            }),
            new XElement(Schema + "Actions", new XAttribute("Context", "Account"),
                Node("Exec", new[] { Node("Command", Path.Combine(codeRoot, "MagicNativeEntry.exe")),
                    Node("Arguments", Arguments), Node("WorkingDirectory", codeRoot) })))
            .ToString(SaveOptions.DisableFormatting);
    }

    internal static bool Owns(string text, string codeRoot, string sid)
    {
        if (text.Length > 65536) return false;
        var task = XDocument.Parse(text, LoadOptions.None).Root;
        if (task?.Name != Schema + "Task" || (string?)task.Element(Schema + "RegistrationInfo")?.Element(Schema + "Source") != Source)
            return false;
        var principals = task.Element(Schema + "Principals")?.Elements().Take(2).ToArray();
        var actions = task.Element(Schema + "Actions")?.Elements().Take(2).ToArray();
        if (principals is not { Length: 1 } || actions is not { Length: 1 } || actions[0].Name != Schema + "Exec")
            return false;
        return (string?)principals[0].Element(Schema + "UserId") == sid &&
            (string?)principals[0].Element(Schema + "LogonType") == "InteractiveToken" &&
            ((string?)principals[0].Element(Schema + "RunLevel") is null or "LeastPrivilege") &&
            string.Equals((string?)actions[0].Element(Schema + "Command"), Path.Combine(codeRoot, "MagicNativeEntry.exe"), StringComparison.OrdinalIgnoreCase) &&
            (string?)actions[0].Element(Schema + "Arguments") == Arguments;
    }

    internal static void Enable(string codeRoot, string sid) => WithFolder(folder =>
    {
        string name = NamePrefix + sid;
        object? prior = Find(folder, name), registered = null;
        try
        {
            if (prior is not null && !Owns((string)((dynamic)prior).Xml, codeRoot, sid))
                throw new InvalidDataException("现有登录任务的归属无法核验。");
            registered = folder.RegisterTask(name, Definition(codeRoot, sid), prior is null ? Create : Create | Update,
                sid, null, InteractiveToken, null);
            if (registered is null || !((dynamic)registered).Enabled ||
                !Owns((string)((dynamic)registered).Xml, codeRoot, sid))
                throw new IOException("任务计划程序未确认社区版登录任务。");
        }
        finally { Release(registered); Release(prior); }
    });

    internal static void Disable(string codeRoot, string sid) => WithFolder(folder =>
    {
        object? prior = Find(folder, NamePrefix + sid);
        try
        {
            if (prior is not null && Owns((string)((dynamic)prior).Xml, codeRoot, sid))
                ((dynamic)prior).Enabled = false;
        }
        finally { Release(prior); }
    });

    private static object? Find(dynamic folder, string name)
    {
        try { return folder.GetTask(name); }
        // COM interop may map ERROR_FILE_NOT_FOUND to FileNotFoundException.
        catch (Exception error) when (error.HResult == unchecked((int)0x80070002)) { return null; }
    }

    private static void WithFolder(Action<dynamic> action)
    {
        object? service = null, folder = null;
        try
        {
            service = Activator.CreateInstance(Type.GetTypeFromProgID("Schedule.Service", true)!)!;
            ((dynamic)service).Connect();
            folder = ((dynamic)service).GetFolder("\\");
            action(folder!);
        }
        finally { Release(folder); Release(service); }
    }

    private static void Release(object? value)
    {
        if (value is not null && Marshal.IsComObject(value)) Marshal.ReleaseComObject(value);
    }
}
