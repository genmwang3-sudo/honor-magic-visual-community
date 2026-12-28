using System.Net;
using System.Net.Sockets;
using System.Security.Cryptography;
using System.Security.Cryptography.X509Certificates;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using Magic.Interconnect.Host;
using MagicCommunity;

internal static class Checks
{
    private const string Address="192.168.42.10", Nic="stage-a-owned-nic";
    private static readonly InterconnectLanMonitor.Adapter Adapter = new(Nic,"Owned Wi-Fi",true,true,[Address],2);
    private static void Check(bool value, string name) { if (!value) throw new Exception(name); }
    private static bool Rejected(Action action)
    {
        try {action();return false;} catch(IOException){return true;}
    }
    private static int MainCheck(string directory)
    {
        Directory.CreateDirectory(directory);
        foreach (string address in new[] {"10.0.2.2","172.16.1.1","172.31.255.254","192.168.1.10"})
        {
            var adapter = Adapter with {Addresses=[address]};
            Check(InterconnectLanMonitor.SelectLegacy([adapter],address,Nic).Id == Nic, "original interface " + address);
            string identityDir = Path.Combine(directory,"private-" + address);
            Directory.CreateDirectory(identityDir);
            Platform.Identity(identityDir,address,null,DateTimeOffset.UtcNow);
            using var certificate = X509Certificate2.CreateFromPem(File.ReadAllText(Path.Combine(identityDir,"server-cert.pem")));
            Check(certificate.MatchesHostname(address), "SAN for original private address " + address);
            Check(Rejected(() => InterconnectLanMonitor.SelectLegacy([adapter],address,"other-interface")), "refuse unrelated NIC " + address);
        }
        foreach (string address in new[] {"172.15.255.254","172.32.0.1","192.167.255.254","192.169.0.1","100.64.0.1","127.0.0.1","8.8.8.8","010.0.2.2"})
        {
            Check(!InterconnectLanMonitor.Private(address), "outside private allowlist " + address);
            Check(Rejected(() => Platform.Identity(directory,address,null,DateTimeOffset.UtcNow)), "no certificate for " + address);
        }
        string ip = Address;
        string key = Path.Combine(directory,"server-key.dpapi"), cert = Path.Combine(directory,"server-cert.pem");
        var now=DateTimeOffset.UtcNow;
        Platform.Identity(directory,ip,null,now);
        using var first=X509Certificate2.CreateFromPem(File.ReadAllText(cert));
        string peer=Convert.ToHexStringLower(SHA256.HashData(first.PublicKey.ExportSubjectPublicKeyInfo()));
        var originalKey=File.ReadAllBytes(key);var firstCert=File.ReadAllBytes(cert);
        Platform.Identity(directory,"192.168.42.21",peer,now.AddHours(1));
        Check(firstCert.SequenceEqual(File.ReadAllBytes(cert)),"same valid certificate");
        Check(Rejected(()=>Platform.Identity(directory,ip,new string('b',64),now.AddDays(90))),"refuse another peer");
        Platform.Identity(directory,ip,peer,now.AddDays(90));
        using var renewed=X509Certificate2.CreateFromPem(File.ReadAllText(cert));
        Check(originalKey.SequenceEqual(File.ReadAllBytes(key)) && first.PublicKey.ExportSubjectPublicKeyInfo().SequenceEqual(renewed.PublicKey.ExportSubjectPublicKeyInfo()) && !firstCert.SequenceEqual(File.ReadAllBytes(cert)),"same key renewal");
        string incomplete=Path.Combine(directory,"incomplete");
        Directory.CreateDirectory(incomplete);File.WriteAllText(Path.Combine(incomplete,"pairing-state-v2.json"),"{}");
        Check(Rejected(()=>Platform.Identity(incomplete,ip,null,now))&&!File.Exists(Path.Combine(incomplete,"server-key.dpapi")),"missing paired key");
        File.Copy(cert,Path.Combine(incomplete,"server-cert.pem"));using(var other=RSA.Create(2048))
            File.WriteAllText(Path.Combine(incomplete,"server-key.dpapi"),Platform.Credential(other.ExportPkcs8PrivateKeyPem(),true));
        Check(Rejected(()=>Platform.Identity(incomplete,ip,null,now)),"certificate mismatch");

        var used=new HashSet<int>();
        using var taken=new TcpListener(IPAddress.Loopback,0);taken.Start();
        int busy=((IPEndPoint)taken.LocalEndpoint).Port;
        Check(Rejected(()=>ReceiverSession.SelectPort(IPAddress.Loopback,busy,null,busy,used)),"locked fixed port");
        int replacement=ReceiverSession.SelectPort(IPAddress.Loopback,busy,busy,null,used);
        Check(replacement!=busy && used.Contains(replacement),"alternate port");
        Check(Rejected(()=>ReceiverSession.SelectPort(IPAddress.Loopback,18451,null,12345,used,ReceiverSession.PhonePorts)),"unsupported phone port");
        var old=new JsonObject {["host"]=Address};
        var legacy=new LaunchSettings(Path.Combine(directory,"data","interconnect","phone"),Address,Nic,peer,null,null,null,null);
        Check(ReceiverSession.Validate(legacy,[Adapter],old).Id==Nic,"legacy matching adapter");
        Check(Rejected(()=>ReceiverSession.Validate(legacy,[Adapter with {Id="different"}],old)),"wrong adapter");
        Check(Rejected(()=>ReceiverSession.Validate(legacy,[Adapter,Adapter with {Id="duplicate"}],old)),"duplicate legacy address");
        Check(Rejected(()=>ReceiverSession.Validate(legacy with {ExpectedPeer=null},[Adapter],old)),"missing stable lease");
        string data=Path.Combine(directory,"data");Directory.CreateDirectory(data);
        File.WriteAllText(Path.Combine(data,"interconnect-interface.json"),JsonSerializer.Serialize(new InterconnectLanMonitor.Selection(Nic,Adapter.Name,Address,2)));
        Check(ReceiverSession.Validate(legacy with {ExpectedPeer=null},[Adapter],old).Id==Nic,"stable authorized adapter");
        Console.WriteLine("identity, port collision and authorized NIC checks passed");
        return 0;
    }
    public static async Task<int> Main(string[] args)
    {
        Console.InputEncoding=Console.OutputEncoding=new UTF8Encoding(false);
        try
        {
            if(args is ["check",var root])return MainCheck(root);
            if(args is ["session",var component,var session,var peer])
            {
                var options=new LaunchSettings(session,Address,Nic,peer=="-"?null:peer,null,null,null,null);
                // Only the adapter snapshot and socket address are synthetic. The actual
                // selection, configuration, identity, startup pipes, Node and APIs execute.
                await ReceiverSession.Start(options,component,Console.In,Console.Out,()=>[Adapter],
                    (settings,selection,config)=>ReceiverSession.Config(settings,selection with {Host="127.0.0.1"},config));
                return 0;
            }
            return 2;
        }
        catch(Exception error){Console.Error.WriteLine(error is IOException?error.Message:error.GetType().Name+": "+error.Message);return 1;}
    }
}
