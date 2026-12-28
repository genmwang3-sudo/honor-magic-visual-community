using System.Diagnostics;
using System.IO;
using System.Net;
using System.Net.Sockets;
using System.Security.Cryptography;
namespace MagicCommunity;
// Exactly one owned helper per native session; no machine-wide discovery or Python install.
internal sealed class BilibiliCompanion(string root,string code) : IDisposable
{
    private Process? child;
    internal string Token {get;private set;}="";
    internal Uri? Endpoint {get;private set;}
    internal bool Running=>child is {HasExited:false};
    internal void Ensure()
    {
        if(Running)return;
        Dispose();
        string executable=Path.Combine(code,"companions","bilibili","BiliDynamicCardService.exe");
        if(!File.Exists(executable))throw new FileNotFoundException("动态服务未包含在此构建中，请使用包含服务的完整安装包。");
        using var listener=new TcpListener(IPAddress.Loopback,0);listener.Start();int port=((IPEndPoint)listener.LocalEndpoint).Port;listener.Stop();
        Token=Convert.ToHexString(RandomNumberGenerator.GetBytes(32));Endpoint=new($"http://127.0.0.1:{port}/");
        var info=new ProcessStartInfo(executable){UseShellExecute=false,CreateNoWindow=true,WorkingDirectory=Path.GetDirectoryName(executable)!,RedirectStandardInput=true,RedirectStandardOutput=true,RedirectStandardError=true};
        info.Environment["BILI_CARD_HOST"]="127.0.0.1";info.Environment["BILI_CARD_PORT"]=port.ToString(System.Globalization.CultureInfo.InvariantCulture);info.Environment["BILI_CARD_TOKEN"]=Token;
        info.Environment["BILI_CARD_DATA_DIR"]=Path.Combine(root,"data","bilibili-card");info.Environment["BILI_CARD_CORS"]="http://127.0.0.1";
        info.Environment["BILI_CARD_POLL_MINUTES"]="10";info.Environment["BILI_CARD_MIN_INTERVAL"]="3";info.Environment["BILI_CARD_MAX_PAGES"]="3";
        child=Process.Start(info)??throw new IOException("无法启动动态服务。");
        // Drain without writing remote bodies, QR login URLs or account data to host logs.
        _=child.StandardOutput.BaseStream.CopyToAsync(Stream.Null);_=child.StandardError.BaseStream.CopyToAsync(Stream.Null);
    }
    public void Dispose()
    {
        var owned=child;child=null;Endpoint=null;Token="";
        if(owned is null)return;
        try{owned.StandardInput.Close();}catch(IOException){}
        _=Task.Run(()=>{try{if(!owned.WaitForExit(4000)&&!owned.HasExited)owned.Kill(entireProcessTree:true);}catch(InvalidOperationException){}finally{owned.Dispose();}});
    }
}
