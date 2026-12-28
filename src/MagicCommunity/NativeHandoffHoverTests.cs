using System.IO;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Documents;
using System.Windows.Input;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using Node=MagicCommunity.NativeHandoffStorage.Node;

namespace MagicCommunity;
internal static class NativeHandoffHoverTests
{
    internal static void Run(string fixture,Action<string,bool> check)
    {
        NativeHandoffParagraphTests.RequireInactiveDesktop();Directory.CreateDirectory(fixture);
        string picture=Path.Combine(fixture,"悬停图片.png");var pixels=new byte[120*80*4];
        for(int i=0;i<pixels.Length;i+=4){pixels[i]=72;pixels[i+1]=156;pixels[i+2]=220;pixels[i+3]=255;}
        var image=BitmapSource.Create(120,80,96,96,PixelFormats.Bgra32,null,pixels,480);image.Freeze();
        var encoder=new PngBitmapEncoder();encoder.Frames.Add(BitmapFrame.Create(image));using(var stream=File.Create(picture))encoder.Save(stream);
        var controller=new AppController(Path.Combine(fixture,"state"));var board=controller.State.Boards.First();var card=new DesktopCard{Type="system.handoff",Columns=4,Rows=2};
        Node attachment=new("file",Path:picture,Name:"悬停图片.png",Extension:"PNG",Kind:"image",Bytes:new FileInfo(picture).Length);
        card.Settings=NativeHandoffStorage.Write(card.Settings,[new("text","中文 English "),attachment,new("text"," 后续文字")],controller.Root,card.Id);
        board.Cards=[card];board.Grid??=new();board.Grid.Placements[DesktopCards.Key(card)]=new(0,0,4,2);
        using var origin=new HwndSource(new HwndSourceParameters("Owned hover origin",800,600){WindowStyle=unchecked((int)0x80000000),PositionX=-30000,PositionY=-30000});
        NativeHandoffInputHost? host=null;using var service=new NativeHandoffCards(controller,()=>{},null,(source,path)=>host=new(source,path,isolated:true));
        var prior=SynchronizationContext.Current;SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext());var moves=new List<object>();
        try{
            Pump(service.Show(board.Id,card.Id,new(origin.Handle)));host!.Window.UpdateLayout();var input=(RichTextBox)host.Root.Children[0];host.Window.Activate();input.Focus();Pump(Task.Delay(40));
            var inline=input.Document.Blocks.OfType<Paragraph>().SelectMany(p=>p.Inlines.OfType<InlineUIContainer>()).Single();var chip=(Border)inline.Child;
            input.AddHandler(Mouse.PreviewMouseMoveEvent,new MouseEventHandler((_,args)=>moves.Add(new{source=args.OriginalSource.GetType().FullName,documentEnabled=input.IsDocumentEnabled,chipEnabled=chip.IsEnabled,position=args.GetPosition(input).ToString()})),true);
            bool configured=input.IsDocumentEnabled;
            // Explicitly reproduce the old disabled Inline failure, then restore
            // the production setting. No direct preview.Show invocation.
            input.IsDocumentEnabled=false;host.Window.UpdateLayout();Move(host,input,new(20,90));Move(host,chip,new(chip.ActualWidth/2,chip.ActualHeight/2));Pump(Task.Delay(600));
            var legacy=new{documentEnabled=input.IsDocumentEnabled,chipEnabled=chip.IsEnabled,open=service.AttachmentPreview!.Open,events=moves.Count};
            check("disabled inline negative does not expose an interactive attachment",!chip.IsEnabled&&!service.AttachmentPreview!.Open);
            check("production editor enables document attachment interaction",configured);
            input.IsDocumentEnabled=configured;host.Window.UpdateLayout();var observation=Stopwatch.StartNew();Move(host,input,new(20,90));Move(host,chip,new(chip.ActualWidth/2,chip.ActualHeight/2));Pump(Task.Delay(650));
            var initial=new{service.AttachmentPreview!.Open,service.AttachmentPreview.Caption,service.AttachmentPreview.SizeCaption,service.AttachmentPreview.HasImage,elapsedMs=observation.ElapsedMilliseconds};
            // The production contract includes the 400ms hover delay and a
            // bounded 4s decode. Do not mistake a metadata-first frame at 650ms
            // for a permanently missing image on a busy build host.
            while(!service.AttachmentPreview.HasImage&&observation.ElapsedMilliseconds<NativeHandoffPreviewRead.BudgetMilliseconds+800)Pump(Task.Delay(25));
            var enabled=new{input.IsDocumentEnabled,chip.IsEnabled,service.AttachmentPreview!.Open,service.AttachmentPreview.Caption,service.AttachmentPreview.SizeCaption,service.AttachmentPreview.HasImage,events=moves.Count};
            File.WriteAllText(Path.Combine(fixture,"actual-move-probe.json"),JsonSerializer.Serialize(new{configured,legacy,initial,enabled,elapsedMs=observation.ElapsedMilliseconds,moves},new JsonSerializerOptions{WriteIndented=true}));
            check("self HWND WM_MOUSEMOVE reaches the real WPF routed Move handler",moves.Count>0);
            check("enabled inline actual Move reveals name size and image",service.AttachmentPreview.Open&&service.AttachmentPreview.Caption=="悬停图片.png"&&service.AttachmentPreview.HasImage&&service.AttachmentPreview.SizeCaption.Length>0);
            host.Window.ForceClose();
        }finally{ReleaseMouse();SynchronizationContext.SetSynchronizationContext(prior);}
    }
    internal static void Move(NativeHandoffInputHost host,FrameworkElement target,Point local){
        // Native capture belongs solely to this HWND on the unswitched private
        // desktop. WPF then consumes an actual mouse message and performs hit
        // testing itself. Never move the user's physical cursor or call Show.
        var point=target.PointToScreen(local);var at=new NativePoint{X=(int)point.X,Y=(int)point.Y};ScreenToClient(host.Handle,ref at);SetCapture(host.Handle);
        if(GetCapture()!=host.Handle)throw new InvalidOperationException("Owned mouse capture unavailable.");SendMessage(host.Handle,0x200,IntPtr.Zero,(IntPtr)((at.Y&0xffff)<<16|(at.X&0xffff)));
        // There is deliberately no physical cursor on this private desktop.
        // Cancel its automatic physical leave tracking; explicit leave cases
        // still travel through the real HWND/WPF route.
        var tracking=new Tracking{Size=Marshal.SizeOf<Tracking>(),Flags=0x80000002,Window=host.Handle};TrackMouseEvent(ref tracking);Pump(Task.Delay(25));
    }
    internal static void ReleaseMouse()=>ReleaseCapture();
    internal static void Pump(Task task){if(!task.IsCompleted){var dispatcher=Dispatcher.CurrentDispatcher;var frame=new DispatcherFrame();_=task.ContinueWith(_=>dispatcher.BeginInvoke(DispatcherPriority.Background,()=>frame.Continue=false),TaskScheduler.Default);Dispatcher.PushFrame(frame);}task.GetAwaiter().GetResult();}
    [StructLayout(LayoutKind.Sequential)]private struct NativePoint{public int X,Y;}
    [StructLayout(LayoutKind.Sequential)]private struct Tracking{public int Size;public uint Flags;public IntPtr Window;public uint Time;}
    [DllImport("user32.dll")]private static extern bool TrackMouseEvent(ref Tracking tracking);
    [DllImport("user32.dll")]private static extern bool ScreenToClient(IntPtr hwnd,ref NativePoint point);
    [DllImport("user32.dll")]private static extern IntPtr SetCapture(IntPtr hwnd);
    [DllImport("user32.dll")]private static extern IntPtr GetCapture();
    [DllImport("user32.dll")]private static extern bool ReleaseCapture();
    [DllImport("user32.dll",EntryPoint="SendMessageW")]private static extern IntPtr SendMessage(IntPtr hwnd,uint message,IntPtr w,IntPtr l);
}
