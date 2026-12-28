using System.IO;
using System.Text.Json;
using System.Windows;
using System.Windows.Threading;

namespace MagicCommunity;
internal static class InterconnectOwnedChecks
{
    internal static int Run(string root,string session,string report)
    {
        Directory.CreateDirectory(root);var app=new Application{ShutdownMode=ShutdownMode.OnExplicitShutdown};
        new NativeWpfTheme().ApplyInteractions(app.Resources);app.Resources.MergedDictionaries.Add(new ResourceDictionary{Source=new Uri("/MagicCommunity;component/ScrollbarStyles.xaml",UriKind.Relative)});
        var checks=new List<object>();int failures=0;
        void Check(string name,bool pass){checks.Add(new{name,pass});if(!pass)failures++;}
        try{
            InterconnectSettingsTests.Run(Path.Combine(root,"contracts"),Check);
            Check("port conflicts have a useful startup message",InterconnectServiceHost.StartupFailureMessage(new IOException("Error: listen EADDRINUSE" )).Contains("端口被占用"));
            Check("explicit port conflicts have the same useful startup message",InterconnectServiceHost.StartupFailureMessage(new IOException("INTERCONNECT_PORT_BUSY: 127.0.0.1:18451")).Contains("端口被占用"));
            Check("unexpected startup details stay in the diagnostic log",!InterconnectServiceHost.StartupFailureMessage(new IOException("owned internal stack trace")).Contains("internal stack"));
            if(File.Exists(Path.Combine(AppContext.BaseDirectory,"native-launch.json"))){
                string companion=Path.Combine(AppContext.BaseDirectory,"companions","interconnect");
                Check("complete r4 resolves its installed receiver",InterconnectServiceHost.LocateReceiver(AppContext.BaseDirectory)==Path.Combine(companion,"receiver"));
                Check("installed managed host and bundled dotnet exist",InterconnectServiceHost.ManagedAvailable(AppContext.BaseDirectory));
                var child=new System.Diagnostics.ProcessStartInfo();InterconnectServiceHost.ReceiverEnvironment(child,AppContext.BaseDirectory);
                Check("receiver uses the installed runtime",child.Environment["DOTNET_ROOT"]==Path.Combine(AppContext.BaseDirectory,"dotnet")&&child.Environment["DOTNET_MULTILEVEL_LOOKUP"]=="0");
                // Exercise explicit managed startup, port selection and authenticated attachment.
                // This separate owned session never pairs with or sends to a phone.
                string startupRoot=Path.Combine(root,"explicit-startup");
                using var startup=InterconnectServiceHost.ForRoot(startupRoot);
                var before=startup.Read(CancellationToken.None);Wait(before);
                Check("opening settings does not launch a receiver",!Directory.Exists(Path.Combine(startupRoot,"data","interconnect","phone")));
                using var deadline=new CancellationTokenSource(TimeSpan.FromSeconds(35));
                var enable=startup.Execute(new(InterconnectSettingsAction.StartService,before.Result.Revision),deadline.Token);Wait(enable,40000);
                Check("explicit enable really starts and attaches the bundled receiver",enable.Result.Outcome==InterconnectSettingsOutcome.Applied&&enable.Result.Snapshot?.Pairing?.QrPng is {Length:>24});
                if(enable.Result.Outcome!=InterconnectSettingsOutcome.Applied)throw new IOException(enable.Result.Message);
                string config=Path.Combine(startupRoot,"data","interconnect","phone","config.json");
                using(var started=JsonDocument.Parse(File.ReadAllText(config))){
                    int[] ports=[started.RootElement.GetProperty("port").GetInt32(),started.RootElement.GetProperty("downloadPort").GetInt32(),started.RootElement.GetProperty("panelPort").GetInt32(),started.RootElement.GetProperty("nativePort").GetInt32()];
                    Check("all four startup listeners use distinct valid ports",ports.Distinct().Count()==4&&ports.All(p=>p is >=1024 and <=65535));
                    Check("the selected phone endpoint remains compatible with the shipped APK",new[]{18443,18444,18445,18449,18451,18453}.Contains(ports[0]));
                    Check("session never selects an executable",!started.RootElement.TryGetProperty("pwshPath",out _));
                }
                var disable=startup.Execute(new(InterconnectSettingsAction.StopService,enable.Result.Snapshot!.Revision),deadline.Token);Wait(disable);
                Check("the owned receiver can be stopped through the same backend",disable.Result.Outcome==InterconnectSettingsOutcome.Applied&&!disable.Result.Snapshot!.Actions.Contains(InterconnectSettingsAction.StopService));
            }
            using var host=InterconnectServiceHost.ForRoot(Path.Combine(root,"live-ui"));host.Attach(session);
            var reading=host.Read(CancellationToken.None);Wait(reading);var state=reading.Result;
            Check("real receiver settings are available",state.Available);
            Check("real receiver has a non-placeholder endpoint",state.Local.Address?.StartsWith("https://")==true);
            Check("real QR is a bounded PNG",state.Pairing?.QrPng is {Length:>24 and <262144} bytes&&bytes[0]==137&&bytes[1]==80);
            Check("web panel is an explicit action",state.Actions.Contains(InterconnectSettingsAction.OpenPanel));
            Check("all six feature controls are actually backed",state.Features.Count(f=>f.Available)==6);
            var integrationResult=host.Execute(new(InterconnectSettingsAction.ContextMenu,state.Revision,Enabled:true),CancellationToken.None);Wait(integrationResult);
            Check("context menu is a Community setting stored only under the owned root",integrationResult.Result.Snapshot?.Integration.ContextMenu==true&&File.Exists(Path.Combine(root,"live-ui","data","interconnect-integration.json")));
            var controller=new AppController(Path.Combine(root,"settings-fixture"));
            var window=new CommunitySettingsWindow(controller,null,host){Left=-20000,Top=-20000,ShowActivated=false,ShowInTaskbar=false};
            window.Navigate("互联");window.Show();
            var bound=(InterconnectSettingsSession)typeof(CommunitySettingsWindow).GetField("interconnect",System.Reflection.BindingFlags.Instance|System.Reflection.BindingFlags.NonPublic)!.GetValue(window)!;
            Until(()=>!bound.Busy&&bound.Snapshot.Pairing is not null);
            window.ExportPage("互联",Path.Combine(root,"live-settings.png"),1100);window.Close();
            Check("real settings page rendered",File.Exists(Path.Combine(root,"live-settings.png")));
        }catch(Exception e){checks.Add(new{name="exception",pass=false,error=e.ToString()});failures++;}
        var result=new{allPass=failures==0,passed=checks.Count-failures,failed=failures,checks,scope="Owned offscreen UI and local receiver only; no browser opened, real desktop switched, phone accessed or formal installation changed"};
        File.WriteAllText(report,JsonSerializer.Serialize(result,new JsonSerializerOptions{WriteIndented=true}));app.Shutdown();return failures==0?0:1;
    }
    private static void Pump(){var frame=new DispatcherFrame();Dispatcher.CurrentDispatcher.BeginInvoke(DispatcherPriority.ContextIdle,()=>frame.Continue=false);Dispatcher.PushFrame(frame);}
    private static void Until(Func<bool> done,int milliseconds=10000){long end=Environment.TickCount64+milliseconds;while(!done()){if(Environment.TickCount64>end)throw new TimeoutException("Owned UI did not settle");Pump();Thread.Sleep(1);}}
    private static void Wait(Task task,int milliseconds=10000){Until(()=>task.IsCompleted,milliseconds);task.GetAwaiter().GetResult();Pump();}
}
