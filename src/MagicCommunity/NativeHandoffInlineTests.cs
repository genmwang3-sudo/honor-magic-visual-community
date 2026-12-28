using System.IO;
using System.Runtime.InteropServices;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Documents;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

namespace MagicCommunity;
// Retains the test entrypoint name for the isolated WPF runner. The production
// editor now owns a separate top-level window, never an inline child.
internal static class NativeHandoffInlineTests
{
    internal static void Run(string fixture, Action<string, bool> check)
    {
        string root = Path.Combine(fixture, "window-owned");
        var controller = new AppController(root);
        var board = controller.State.Boards.First();string boardId=board.Id;
        var card = new DesktopCard { Type = "system.handoff", Columns = 4, Rows = 2 };
        card.Settings = NativeHandoffStorage.Write(JsonSerializer.SerializeToElement(new { }),
            [new("text", "中英混排 English "), new("file", Path: Path.Combine(root,"说明.txt"), Name:"说明.txt", Extension:"TXT"), new("text"," 后续文字\n换行内容")], controller.Store.DirectoryPath, card.Id);
        board.Cards = [card]; board.Grid ??= new(); board.Grid.Placements[DesktopCards.Key(card)] = new(0,0,4,2);
        string placements=JsonSerializer.Serialize(board.Grid.Placements);
        using var activation=new NativeHandoffActivationProbe(fixture);
        using var parent = new HwndSource(new HwndSourceParameters("Owned editor launch origin", 800, 600) { WindowStyle=unchecked((int)0x80000000), PositionX=-30000,PositionY=-30000 });
        NativeHandoffInputHost? host=null;
        using var service = new NativeHandoffCards(controller,()=>{},null,(origin,directory)=>{host=new(origin,directory,isolated:true);activation.Track(host.Window);return host;});
        void Pump(Task task) {
            while(!task.IsCompleted) { var next=new DispatcherFrame();Dispatcher.CurrentDispatcher.BeginInvoke(DispatcherPriority.Background,()=>next.Continue=false);Dispatcher.PushFrame(next); }
            task.GetAwaiter().GetResult();
        }
        var previous=SynchronizationContext.Current;SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext());
        try {
            bool invalid=false;try{NativeHandoffInputHost.Validate(new(IntPtr.Zero));}catch(InvalidDataException){invalid=true;}
            check("independent editor rejects an invalid launch origin",invalid);
            var origin=new NativeHandoffInputHost.Origin(parent.Handle);
            activation.Phase="initial open";
            Pump(service.Show(boardId,card.Id,origin));
            Dispatcher.CurrentDispatcher.Invoke(()=>{},DispatcherPriority.ContextIdle);activation.Sample("initial open settled");
            var active=host!;var input=(RichTextBox)active.Root.Children[0];
            check("editor is an independent top-level HWND",active.Alive&&(GetWindowLongPtr(active.Handle,-16).ToInt64()&0x40000000)==0&&GetAncestor(active.Handle,2)==active.Handle);
            check("desktop renderer is not the editor owner",GetWindow(active.Handle,4)!=parent.Handle&&active.Window.Owner is null);
            check("opening leaves the desktop card placement unchanged",placements==JsonSerializer.Serialize(controller.State.Boards.Single(b=>b.Id==boardId).Grid!.Placements));
            GetWindowRect(active.Handle,out var rectangle);check("isolated editor remains outside the visible desktop",rectangle.Right<0&&rectangle.Bottom<0);
            check("observer sees the owned editor show lifecycle",activation.ObservedCreation);
            check("isolated editor receives no transient activation or native keyboard focus",activation.NoActivation&&!active.Window.IsActive);
            var paragraph=(Paragraph)input.Document.Blocks.FirstBlock!;
            check("mixed editor content uses common line and capsule heights",input.Document.LineHeight==28&&paragraph.LineHeight==28&&paragraph.LineStackingStrategy==LineStackingStrategy.BlockLineHeight&&paragraph.Inlines.OfType<InlineUIContainer>().All(i=>i.Child is Border{Height:24}));
            check("independent editor uses the shared recessed input template",input.Template?.FindName("InputGroove",input) is Border);
            for(int dpi=96;dpi<=288;dpi+=48) {
                active.Window.Width=640;active.Window.Height=420;active.Window.UpdateLayout();
                var surface=(FrameworkElement)active.Window.Content;surface.UpdateLayout();
                int width=(int)Math.Ceiling(surface.RenderSize.Width*dpi/96),height=(int)Math.Ceiling(surface.RenderSize.Height*dpi/96);
                var bitmap=new RenderTargetBitmap(width,height,dpi,dpi,PixelFormats.Pbgra32);bitmap.Render(surface);
                var encoder=new PngBitmapEncoder();encoder.Frames.Add(BitmapFrame.Create(bitmap));using var stream=File.Create(Path.Combine(fixture,$"editor-window-{dpi}.png"));encoder.Save(stream);
                check("independent editor content renders at DPI "+dpi,bitmap.PixelWidth==width&&width>0&&height>0);
            }
            SendMessage(active.Handle,0x6,IntPtr.Zero,IntPtr.Zero);SendMessage(active.Handle,0x202,IntPtr.Zero,IntPtr.Zero);
            check("deactivation and launching mouse release do not close input",active.Alive&&active.Visible);
            service.Demand([]);check("hiding the desktop page does not close the independent editor",active.Alive&&active.Visible);
            Pump(service.Show(boardId,card.Id,origin));check("opening the same card reuses its editor",ReferenceEquals(host,active));
            input.AppendText("\n已编辑 updated");check("explicit completion closes the independent editor",active.TryClose()&&!active.Alive);
            var saved=DesktopCards.Require(controller.State.Boards.Single(b=>b.Id==boardId),card.Id);
            check("edit saves text and preserves attachment flow",NativeHandoffStorage.Read(saved.Settings,controller.Store.DirectoryPath,card.Id).Nodes.Any(n=>n.Type=="text"&&n.Text.Contains("updated"))&&NativeHandoffStorage.Read(saved.Settings,controller.Store.DirectoryPath,card.Id).Nodes.Count(n=>n.Type=="file")==1);
            Pump(service.Show(boardId,card.Id,origin));active=host!;input=(RichTextBox)active.Root.Children[0];
            check("reopened editor reads its persisted text",new TextRange(input.Document.ContentStart,input.Document.ContentEnd).Text.Contains("updated"));
            input.AppendText(" 尚未保存的草稿");var current=DesktopCards.Require(controller.State.Boards.Single(b=>b.Id==boardId),card.Id);var before=current.Settings.Clone();current.Settings=JsonSerializer.SerializeToElement(new{future="external edit"});
            check("save conflict cancels window close and retains the draft",!active.TryClose()&&active.Visible&&new TextRange(input.Document.ContentStart,input.Document.ContentEnd).Text.Contains("尚未保存"));
            check("save conflict explains why the editor remains open",active.Window.Status.Text.Contains("修改"));current.Settings=before;
            parent.Dispose();check("destroying the renderer source does not destroy the independent window",active.Alive&&active.Visible);
            check("editor can save and close after its launch origin exits",active.TryClose()&&!active.Alive);
            check("finishing never moves or resizes the desktop card",placements==JsonSerializer.Serialize(controller.State.Boards.Single(b=>b.Id==boardId).Grid!.Placements));
            Dispatcher.CurrentDispatcher.Invoke(()=>{},DispatcherPriority.ContextIdle);activation.Sample("all editor lifetimes settled");
            check("all isolated editor lifetimes retain zero activation or native keyboard focus",activation.NoActivation);
        } finally { SynchronizationContext.SetSynchronizationContext(previous); }
    }
    [StructLayout(LayoutKind.Sequential)]private struct Rectangle{public int Left,Top,Right,Bottom;}
    [DllImport("user32.dll")]private static extern bool GetWindowRect(IntPtr window,out Rectangle rectangle);
    [DllImport("user32.dll",EntryPoint="GetWindowLongPtrW")] private static extern IntPtr GetWindowLongPtr(IntPtr window,int index);
    [DllImport("user32.dll")] private static extern IntPtr GetAncestor(IntPtr window,uint flag);
    [DllImport("user32.dll")] private static extern IntPtr GetWindow(IntPtr window,uint command);
    [DllImport("user32.dll",EntryPoint="SendMessageW")] private static extern IntPtr SendMessage(IntPtr window,uint message,IntPtr w,IntPtr l);
}
