using System.Diagnostics;
using System.IO;
using System.IO.Pipes;
using System.Runtime.InteropServices;
using System.Text;
using Microsoft.Win32.SafeHandles;

namespace MagicCommunity;

// Session-local, connected only after Explorer invokes a verb. There is no
// forwarding of arbitrary Program arguments or user-supplied device IDs.
internal sealed class ExplorerInvocation : IDisposable
{
    internal const string Gate=@"Local\MagicCommunity.Interconnect.Explorer.v1";
    private static string Name { get { using var self=Process.GetCurrentProcess();return "MagicCommunity.Interconnect.Explorer.v1."+self.SessionId; } }
    private static readonly UnicodeEncoding Strict=new(false,false,true);
    private readonly CancellationTokenSource stop = new();
    private readonly NamedPipeServerStream server;
    private readonly Task loop;
    private readonly EventWaitHandle? enabled;
    internal static bool Valid(string? path)=>path==null||path.Length<=32000&&DesktopDeviceMenu.Local(path)&&
        path.IndexOfAny(['"','<','>','|','?','*'])<0&&Path.GetFullPath(path)==path;
    private readonly string expected;
    private bool SameImage(uint pid){
        using var peer=Process.GetProcessById(checked((int)pid));
        using var self=Process.GetCurrentProcess();
        return peer.SessionId==self.SessionId&&string.Equals(peer.MainModule?.FileName,expected,StringComparison.OrdinalIgnoreCase);
    }
    internal ExplorerInvocation(Action<string?> post,string? testName=null,string? testExecutable=null)
    {
        expected=testName==null?Path.Combine(AppContext.BaseDirectory,"MagicNativeEntry.exe"):
            testExecutable??throw new ArgumentException(nameof(testExecutable));
        server=new(testName??Name,PipeDirection.InOut,1,PipeTransmissionMode.Byte,PipeOptions.Asynchronous|PipeOptions.CurrentUserOnly);
        try{
            // An Explorer surrogate can still hold the event across a disable/enable.
            // Initial state is ignored when opening an existing named event.
            enabled=new EventWaitHandle(false,EventResetMode.ManualReset,testName==null?Gate:@"Local\"+testName);
            enabled.Set();
            loop=Listen(post,stop.Token);
        }catch{enabled?.Dispose();server.Dispose();throw;}
    }
    private async Task Listen(Action<string?> post,CancellationToken token)
    {
        while(!token.IsCancellationRequested){
            bool attached=false;
            try{
                await server.WaitForConnectionAsync(token).ConfigureAwait(false);
                attached=true;
                using var deadline=CancellationTokenSource.CreateLinkedTokenSource(token);
                deadline.CancelAfter(2000);
                if(!GetNamedPipeClientProcessId(server.SafePipeHandle,out uint pid)||!SameImage(pid))continue;
                byte[] size=new byte[4];
                await server.ReadExactlyAsync(size,deadline.Token).ConfigureAwait(false);
                int n=BitConverter.ToInt32(size);
                if(n<0||n>64000||n%2!=0)continue;
                byte[] data=new byte[n];
                if(n!=0)await server.ReadExactlyAsync(data,deadline.Token).ConfigureAwait(false);
                string? file=n==0?null:Strict.GetString(data);
                if(!Valid(file))continue;
                deadline.Token.ThrowIfCancellationRequested();
                post(file);
                await server.WriteAsync(new byte[]{1},deadline.Token).ConfigureAwait(false);
                // DisconnectNamedPipe can discard an unread acknowledgement.
                await server.ReadAsync(size.AsMemory(0,1),deadline.Token).ConfigureAwait(false);
            }catch(Exception ex)when(ex is not OutOfMemoryException){
                if(token.IsCancellationRequested)return;
                if(!attached)return;
            }finally{
                try{if(!token.IsCancellationRequested&&attached)server.Disconnect();}catch(IOException){}catch(InvalidOperationException){}
            }
        }
    }
    public void Dispose(){
        if(stop.IsCancellationRequested)return;
        try{enabled?.Reset();}
        finally{enabled?.Dispose();stop.Cancel();server.Dispose();}
        _=loop.ContinueWith(_=>stop.Dispose(),TaskScheduler.Default);
    }
    [DllImport("kernel32.dll")] private static extern bool GetNamedPipeClientProcessId(SafePipeHandle pipe,out uint process);
}
