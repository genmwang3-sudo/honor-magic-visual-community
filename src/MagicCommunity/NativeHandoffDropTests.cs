using System.Diagnostics;
using System.IO;
using System.Reflection;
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
internal static class NativeHandoffDropTests
{
    internal static void Run(string fixture,Action<string,bool> check){
        NativeHandoffParagraphTests.RequireInactiveDesktop();string root=Path.Combine(fixture,"drop-owned");Directory.CreateDirectory(root);
        string file=Path.Combine(root,"外部原件.txt"),picture=Path.Combine(root,"外部图片.png");File.WriteAllText(file,"original file stays here");File.Copy(Path.Combine(fixture,"attachment-owned","图片预览.png"),picture);
        var originalFile=File.ReadAllBytes(file);var originalImage=File.ReadAllBytes(picture);
        // Keep owned paste-<guid>.png below the existing 260-character storage
        // contract even when the report directory has a descriptive long name.
        var controller=new AppController(Path.Combine(Path.GetDirectoryName(fixture)!,"d-"+Guid.NewGuid().ToString("N")[..8]));var board=controller.State.Boards.First();var card=new DesktopCard{Type="system.handoff",Columns=4,Rows=2};
        string full=new('文',1500);card.Settings=NativeHandoffStorage.Write(JsonSerializer.SerializeToElement(new{}),[new("text",full)],controller.Store.DirectoryPath,card.Id);
        board.Cards=[card];board.Grid??=new();board.Grid.Placements[DesktopCards.Key(card)]=new(0,0,4,2);string layout=JsonSerializer.Serialize(board.Grid.Placements);
        using var origin=new HwndSource(new HwndSourceParameters("Owned drop origin",800,600){WindowStyle=unchecked((int)0x80000000),PositionX=-30000,PositionY=-30000});NativeHandoffInputHost? host=null;
        using var service=new NativeHandoffCards(controller,()=>{},null,(source,path)=>host=new(source,path,isolated:true));var prior=SynchronizationContext.Current;SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext());
        void Pump(Task task){while(!task.IsCompleted){var frame=new DispatcherFrame();Dispatcher.CurrentDispatcher.BeginInvoke(DispatcherPriority.Background,()=>frame.Continue=false);Dispatcher.PushFrame(frame);}task.GetAwaiter().GetResult();}
        DesktopCard Current()=>DesktopCards.Require(controller.State.Boards.Single(b=>b.Id==board.Id),card.Id);
        Node[] Stored()=>NativeHandoffStorage.Read(Current().Settings,controller.Store.DirectoryPath,card.Id).Nodes;
        bool Reject(IEnumerable<string> files){try{Pump(service.AppendFiles(board.Id,card.Id,files));return false;}catch(LayoutEditException){return true;}}
        var timings=new List<object>();
        try{
            var watch=Stopwatch.StartNew();Pump(service.AppendFiles(board.Id,card.Id,[file,picture]));timings.Add(new{operation="closed card two file reference persistence",milliseconds=watch.Elapsed.TotalMilliseconds});
            check("desktop append persists file and image references without opening an editor",host is null&&Stored().Count(n=>n.Type=="file")==2&&Stored().Last().Kind=="image");
            check("desktop append retains complete externally stored text",NativeHandoffStorage.FullText(Stored()[0],controller.Store.DirectoryPath,card.Id)==full);
            long revision=controller.State.Revision;check("missing file rejects the entire batch",Reject([file,Path.Combine(root,"missing.txt")])&&controller.State.Revision==revision);
            check("directory and network drops are not attachment files",Reject([root])&&Reject([@"\\host\share\file.txt"])&&controller.State.Revision==revision);
            check("over one hundred files are rejected before changing content",Reject(Enumerable.Repeat(file,101))&&controller.State.Revision==revision);
            var pending=service.AppendFiles(board.Id,card.Id,[file]);check("only one attachment preparation runs per service",Reject([picture]));Pump(pending);
            controller.Commit(state=>DesktopCards.Require(state.Boards.Single(b=>b.Id==board.Id),card.Id).Settings=NativeHandoffStorage.Write(Current().Settings,[new("text","左右")],controller.Store.DirectoryPath,card.Id),"owned input fixture");
            Pump(service.Show(board.Id,card.Id,new(origin.Handle)));host!.Window.UpdateLayout();var input=(RichTextBox)host.Root.Children[0];
            var text=((Paragraph)input.Document.Blocks.FirstBlock!).Inlines.OfType<Run>().First();var caret=text.ContentStart.GetPositionAtOffset(1)!;var at=caret.GetCharacterRect(LogicalDirection.Forward);var point=new Point(at.Left+1,(at.Top+at.Bottom)/2);
            DragEventArgs Event(IDataObject data,DragDropEffects allowed,RoutedEvent routed){var ctor=typeof(DragEventArgs).GetConstructors(BindingFlags.Instance|BindingFlags.NonPublic).Single(c=>c.GetParameters().Length==5);var args=(DragEventArgs)ctor.Invoke([data,DragDropKeyStates.ShiftKey,allowed,input,point]);args.RoutedEvent=routed;return args;}
            var data=new DataObject(DataFormats.FileDrop,new[]{file,picture});data.SetData("MagicCommunity.CompositionTrial.v1",JsonSerializer.Serialize(new{session="owned-source",revision=1,board=board.Id,keys=new[]{"item:file","item:picture"}}));
            check("editor input fixture provides both community drag and Windows file formats",data.GetDataPresent("MagicCommunity.CompositionTrial.v1")&&data.GetDataPresent(DataFormats.FileDrop));
            var over=Event(data,DragDropEffects.Copy|DragDropEffects.Move,DragDrop.PreviewDragOverEvent);input.RaiseEvent(over);
            check("real WPF drag route advertises copy even with Shift",over.Handled&&over.Effects==DragDropEffects.Copy);
            var move=Event(data,DragDropEffects.Move,DragDrop.PreviewDropEvent);var previous=service.AttachmentOperation;input.RaiseEvent(move);check("move-only source cannot start an editor attachment drop",move.Handled&&move.Effects==DragDropEffects.None&&ReferenceEquals(previous,service.AttachmentOperation));
            var drop=Event(data,DragDropEffects.Copy|DragDropEffects.Move,DragDrop.PreviewDropEvent);watch.Restart();input.RaiseEvent(drop);Pump(service.AttachmentOperation);timings.Add(new{operation="editor routed drop two references and save",milliseconds=watch.Elapsed.TotalMilliseconds});
            var nodes=NativeHandoffCards.ReadDocument(input.Document);check("real WPF drop inserts file and image at the pointer in document order",drop.Effects==DragDropEffects.Copy&&nodes.Select(n=>n.Type).SequenceEqual(["text","file","file","text"])&&nodes.First().Text=="左"&&nodes.Last().Text=="右");
            check("editor drop saves the same ordered file references",Stored().Select(n=>n.Type).SequenceEqual(nodes.Select(n=>n.Type))&&Stored().Where(n=>n.Type=="file").Select(n=>n.Path).SequenceEqual([file,picture]));
            host.Window.Activate();input.Focus();input.Undo();check("multi file editor drop is a single WPF undo unit",NativeHandoffCards.ReadDocument(input.Document).All(n=>n.Type=="text"));input.Redo();check("redo restores both named attachment chips",NativeHandoffCards.ReadDocument(input.Document).Count(n=>n.Type=="file")==2);
            var source=new BitmapImage(new Uri(picture));source.Freeze();var paste=new DataObjectPastingEventArgs(new DataObject(DataFormats.Bitmap,source),false,DataFormats.Bitmap){RoutedEvent=DataObject.PastingEvent};
            watch.Restart();input.RaiseEvent(paste);Pump(service.AttachmentOperation);timings.Add(new{operation="bitmap paste background encode and save",milliseconds=watch.Elapsed.TotalMilliseconds});
            var pasted=Stored().Last(n=>n.Type=="file");check("actual bitmap paste stores a named owned PNG through the shared attachment path",paste.CommandCancelled&&pasted.Kind=="image"&&pasted.Name.EndsWith(".png",StringComparison.OrdinalIgnoreCase)&&NativeHandoffStorage.Owned(controller.Store.DirectoryPath,card.Id,pasted.Path));
            var preview=service.AttachmentCache.Read(pasted,CancellationToken.None);Pump(preview);check("pasted PNG can be lazily previewed after background encoding",preview.Result?.Image is not null);
            var random=new byte[3000*2000*4];new Random(17).NextBytes(random);var large=BitmapSource.Create(3000,2000,96,96,PixelFormats.Bgra32,null,random,3000*4);large.Freeze();
            revision=controller.State.Revision;int ownedBefore=Directory.GetFiles(NativeHandoffStorage.DirectoryFor(controller.Store.DirectoryPath,card.Id),"paste-*.png").Length;bool bounded=false;
            watch.Restart();try{Pump(service.AppendBitmap(board.Id,card.Id,large,input.CaretPosition));}catch(LayoutEditException error){bounded=error.Message.Contains("20 MiB",StringComparison.Ordinal);}timings.Add(new{operation="oversized real PNG background rejection",milliseconds=watch.Elapsed.TotalMilliseconds});
            check("real oversized PNG encoding stops at the byte limit with no layout or owned file write",bounded&&controller.State.Revision==revision&&Directory.GetFiles(NativeHandoffStorage.DirectoryFor(controller.Store.DirectoryPath,card.Id),"paste-*.png").Length==ownedBefore);
            check("editor drop leaves desktop card placement unchanged",layout==JsonSerializer.Serialize(controller.State.Boards.Single(b=>b.Id==board.Id).Grid!.Placements));
            check("closing the independent editor flushes its normal draft",host.TryClose());
            // Use the real command handler with a private controller, its own
            // unconnected pipe and no native desktop process or bridge.
            var flags=BindingFlags.Instance|BindingFlags.NonPublic;
            var constructor=typeof(CompositionDesktopRuntime).GetConstructors(flags).Single(c=>c.GetParameters().Length==4);
            using(var runtime=(CompositionDesktopRuntime)constructor.Invoke([controller,null,Path.Combine(root,"protocol-log"),false])){
                var visible=(HashSet<string>)typeof(CompositionDesktopRuntime).GetField("visible",flags)!.GetValue(runtime)!;visible.Add(board.Id);
                string session=(string)typeof(CompositionDesktopRuntime).GetField("session",flags)!.GetValue(runtime)!;
                var execute=typeof(CompositionDesktopRuntime).GetMethod("Execute",flags)!;
                JsonElement Call(int allowed,string[] files){var command=JsonSerializer.SerializeToElement(new{id=1,op="card-action",kind="handoff-attach",board=board.Id,cardId=card.Id,revision=controller.State.Revision,session,allowedEffects=allowed,paths=files});var task=(Task<object>)execute.Invoke(runtime,[command])!;Pump(task);return JsonSerializer.SerializeToElement(task.Result);}
                revision=controller.State.Revision;var response=Call(1,[file]);check("authenticated real backend attachment command persists then reports copy",response.GetProperty("ok").GetBoolean()&&response.GetProperty("result").GetProperty("effect").GetInt32()==1&&controller.State.Revision==revision+1&&Stored().Last().Path==file);
                revision=controller.State.Revision;response=Call(2,[file]);check("real backend rejects a move only attachment command",!response.GetProperty("ok").GetBoolean()&&controller.State.Revision==revision);
                response=Call(1,[Path.Combine(root,"gone.txt")]);check("real backend rejects missing sources without a partial saved batch",!response.GetProperty("ok").GetBoolean()&&controller.State.Revision==revision);
                visible.Clear();response=Call(1,[file]);check("real backend rejects a card that is no longer visible",!response.GetProperty("ok").GetBoolean()&&controller.State.Revision==revision);
            }
            controller.Commit(state=>DesktopCards.Require(state.Boards.Single(b=>b.Id==board.Id),card.Id).Settings=NativeHandoffStorage.Write(Current().Settings,Enumerable.Range(0,512).Select(_=>new Node("text","x")),controller.Store.DirectoryPath,card.Id),"owned full fixture");
            revision=controller.State.Revision;check("full card rejects append without truncation or partial persistence",Reject([file])&&controller.State.Revision==revision&&Stored().Length==512);
            check("all drop routes keep original source file and image bytes",File.ReadAllBytes(file).SequenceEqual(originalFile)&&File.ReadAllBytes(picture).SequenceEqual(originalImage));
            check("attachment OLE action uses the deferred backend command route",CompositionDesktopRuntime.IsDeferredCardAction("card-action","handoff-attach")&&!CompositionDesktopRuntime.IsDeferredCardAction("handoff-info","handoff-attach"));
            File.WriteAllText(Path.Combine(fixture,"attachment-save-timings.json"),JsonSerializer.Serialize(timings,new JsonSerializerOptions{WriteIndented=true}));
        }finally{SynchronizationContext.SetSynchronizationContext(prior);}
    }
}
