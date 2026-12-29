using System.Text;
using System.Text.RegularExpressions;

namespace Magic.Interconnect.Host;

internal static class Program
{
    private static LaunchSettings Options(string[] args)
    {
        var values = new Dictionary<string,string>(StringComparer.Ordinal);
        string[] allowed = ["-HostAddress","-InterfaceId","-InterfaceName","-UsbOnly","-CheckInterfaceId","-ExpectedPeerId","-SessionRoot","-SessionName","-Port","-DownloadPort","-PanelPort","-NativePort"];
        for (int i = 1; i < args.Length; i += 2)
            if (i+1 >= args.Length || !allowed.Contains(args[i]) || !values.TryAdd(args[i], args[i+1])) throw new IOException("invalid_start_arguments");
        string name = values["-SessionName"];
        string root = values["-SessionRoot"];
        if (!Regex.IsMatch(name, "^[a-zA-Z0-9-]{1,64}$") || !Path.IsPathFullyQualified(root) || root.StartsWith(@"\\"))
            throw new IOException("invalid_session");
        if (values.TryGetValue("-UsbOnly",out var mode) && mode != "1") throw new IOException("invalid_usb_mode");
        int? Port(string key) => values.TryGetValue(key, out var value) ? int.Parse(value) : null;
        return new(Path.Combine(Path.GetFullPath(root),name), values["-HostAddress"],
            values.GetValueOrDefault("-CheckInterfaceId") ?? values["-InterfaceId"], values.GetValueOrDefault("-ExpectedPeerId"),
            Port("-Port"),Port("-DownloadPort"),Port("-PanelPort"),Port("-NativePort"),mode=="1");
    }
    internal static async Task<int> Main(string[] args)
    {
        Console.InputEncoding = Console.OutputEncoding = new UTF8Encoding(false);
        try
        {
            switch(args)
            {
                case ["protect"] or ["unprotect"]:
                    var buffer = new char[4096]; var input = new StringBuilder();
                    int count;
                    while ((count = Console.In.Read(buffer,0,buffer.Length)) > 0)
                    {
                        if (input.Length+count > Platform.TextLimit) throw new IOException("credential_size");
                        input.Append(buffer,0,count);
                    }
                    Console.Out.Write(Platform.Credential(input.ToString(), args[0] == "protect"));
                    return 0;
                case ["downloads"] or ["open-downloads"]:
                    Console.Out.Write(Platform.Downloads(args[0] == "open-downloads"));
                    return 0;
                case ["verify-lan" or "verify-usb", var candidate, var adapter, var name]:
                    bool usbOnly=args[0]=="verify-usb";
                    var selected=MagicCommunity.InterconnectLanMonitor.Select(
                        new MagicCommunity.InterconnectLanMonitor.WindowsAdapters().Read(usbOnly),adapter,usbOnly);
                    return selected.Id==adapter&&selected.Name==name&&selected.Host==candidate?0:1;
                case ["renew", var directory, var address, var peer]:
                    if (!Path.IsPathFullyQualified(directory) || !Regex.IsMatch(peer,"^[a-f0-9]{64}$")) throw new IOException("invalid_identity_request");
                    Platform.Identity(directory,address,peer,DateTimeOffset.UtcNow);
                    return 0;
                case ["start", ..]:
                    await ReceiverSession.Start(Options(args), Path.GetFullPath(Path.Combine(AppContext.BaseDirectory,"..")), Console.In, Console.Out);
                    return 0;
                default: return 2;
            }
        }
        catch (Exception e)
        {
            // Library errors can contain user data. Only our fixed diagnostic codes leave this process.
            Console.Error.WriteLine(e is IOException && Regex.IsMatch(e.Message,"^[a-zA-Z_]{1,80}$") ? e.Message : "interconnect_host_failed");
            return 1;
        }
    }
}
