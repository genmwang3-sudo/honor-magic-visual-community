using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Documents;
using System.Windows.Input;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using Microsoft.VisualBasic.FileIO;
using Node=MagicCommunity.NativeHandoffStorage.Node;
namespace MagicCommunity;
internal sealed partial class NativeHandoffCards : IDisposable{
    private readonly AppController controller;private readonly string root;private readonly Action changed;
    private readonly Dictionary<string,bool> present=new(StringComparer.OrdinalIgnoreCase);private readonly Dictionary<string,(string Card,string Path)> retired=new(StringComparer.OrdinalIgnoreCase);
    private readonly object gate=new();private string demandKey="";private string[] desired=[];private Task? sampling;private int copyPending;private bool disposed,listening;
    private int editorPreparing;private long cleanupRevision=-1;private int cleanupBusy;private readonly Dispatcher dispatcher=Dispatcher.CurrentDispatcher;private readonly HashSet<string> retiredOwners=new(StringComparer.Ordinal);
    private NativeHandoffInputHost? editor;private string editing="";private HwndSource? clipboardWindow;
    private long editorEpoch;private Func<bool>? closeEditor;
    private readonly Func<NativeHandoffInputHost.Origin,string,NativeHandoffInputHost> createEditor;
    private readonly NativeHandoffAttachmentCache attachmentCache=new();private NativeHandoffAttachmentPreview? attachmentPreview;private Action? saveEditor;
    internal NativeHandoffCards(AppController controller,Action changed,Func<DesktopItem,string?>? icon,Func<NativeHandoffInputHost.Origin,string,NativeHandoffInputHost>? createEditor=null){this.controller=controller;root=controller.Store.DirectoryPath;this.changed=changed;this.createEditor=createEditor??((origin,directory)=>new(origin,directory));ReadRetired();}
    private DesktopCard Require(string board,string id){var card=DesktopCards.Require(controller.State.Boards.Single(b=>b.Id==board),id);if(card.Type!="system.handoff")throw new LayoutEditException("交接卡片已变化。");return card;}
    private static string Stamp(JsonElement settings)=>JsonNode.Parse(settings.GetRawText())!.ToJsonString();
    internal void Demand(IEnumerable<DesktopCard> cards){
        if(disposed)return;if(cleanupRevision!=controller.State.Revision){cleanupRevision=controller.State.Revision;if(retired.Count>0)dispatcher.BeginInvoke(DispatcherPriority.ContextIdle,new Action(CollectRetired));}
        var active=cards.ToArray();if(editor is {} host&&!controller.State.Boards.SelectMany(DesktopCards.Items).Any(c=>c.Type=="system.handoff"&&c.Id==editing))closeEditor?.Invoke();
        if(editor is null&&!active.Any(c=>c.Type=="system.handoff"))attachmentCache.Clear();
        var paths=new HashSet<string>(StringComparer.OrdinalIgnoreCase);var stamp=new StringBuilder();
        foreach(var card in active.Where(c=>c.Type=="system.handoff")){stamp.Append(card.Id).Append(card.Settings.GetRawText());try{foreach(var n in NativeHandoffStorage.Read(card.Settings,root,card.Id).Nodes.Where(n=>n.Type=="file").Take(16))if(paths.Count<64)paths.Add(n.Path);}catch(Exception e)when(e is not OutOfMemoryException){}}
        string key=stamp.ToString();lock(gate){if(disposed||demandKey==key)return;demandKey=key;desired=paths.ToArray();foreach(string old in present.Keys.Except(paths,StringComparer.OrdinalIgnoreCase).ToArray())present.Remove(old);if(sampling is {IsCompleted:false})return;sampling=Task.Run(Sample);}
    }
    internal void ObservePresence(string path,bool exists){bool different;lock(gate){if(disposed||!desired.Contains(path,StringComparer.OrdinalIgnoreCase))return;different=!present.TryGetValue(path,out bool old)||old!=exists;present[path]=exists;}if(different)changed();}
    private void Sample(){
        while(true){string[] wanted;string version;lock(gate){if(disposed)return;wanted=desired;version=demandKey;}var found=new Dictionary<string,bool>(StringComparer.OrdinalIgnoreCase);foreach(string path in wanted){if(disposed)return;found[path]=File.Exists(path);}
            lock(gate){if(disposed)return;if(version!=demandKey)continue;present.Clear();foreach(var p in found)present[p.Key]=p.Value;}changed();return;
        }
    }
    internal object Projection(IEnumerable<DesktopCard> cards){
        var values=new List<object>();
        foreach(var card in cards.Where(c=>c.Type=="system.handoff")){
            try{var state=NativeHandoffStorage.Read(card.Settings,root,card.Id);int chars=state.Nodes.Where(n=>n.Type=="text").Sum(n=>n.Chars),images=state.Nodes.Count(n=>n.Type=="file"&&n.Kind=="image"),files=state.Nodes.Count(n=>n.Type=="file"&&n.Kind!="image"),textBudget=1024;var flow=new List<object>();
                foreach(var node in state.Nodes.Take(16)){
                    if(node.Type=="text"){string preview=node.Text[..Math.Min(node.Text.Length,textBudget)];textBudget-=preview.Length;flow.Add(new{t="text",v=preview,chars=node.Chars});if(textBudget==0)break;}
                    else{bool? exists;lock(gate)exists=present.TryGetValue(node.Path,out bool found)?found:null;flow.Add(new{t="file",name=NativeHandoffAttachmentCache.Name(node),ext=node.Extension,kind=node.Kind,bytes=node.Bytes,path=node.Path,missing=exists==false,png=(string?)null});}
                }values.Add(new{id=card.Id,chars,images,files,flow,editing=editing==card.Id,invalid=state.Skipped,error=state.Skipped>0?$"有 {state.Skipped} 项格式无效，原设置保留。":""});
            }catch(Exception e)when(e is not OutOfMemoryException){values.Add(new{id=card.Id,error=e.Message,flow=Array.Empty<object>(),editing=false,chars=0,images=0,files=0});}
        }return values;
    }
    internal async Task<string> Copy(string board,string id,bool onlyText){
        if(Interlocked.CompareExchange(ref copyPending,1,0)!=0)return "正在准备上一次交接，请稍候。";try{
            var state=NativeHandoffStorage.Read(Require(board,id).Settings,root,id);if(state.Nodes.Length==0)return "还没有内容";
            var packet=await Task.Run(()=>NativeHandoffClipboard.Prepare(state.Nodes,root,id,onlyText));if(disposed)return "";
            if(!onlyText)foreach(var node in state.Nodes.Where(n=>n.Type=="file"))ObservePresence(node.Path,packet.Files.Contains(node.Path,StringComparer.OrdinalIgnoreCase));
            NativeHandoffClipboard.Put(ClipboardWindow().Handle,packet,onlyText);int attachments=state.Nodes.Count(n=>n.Type=="file"),missing=attachments-packet.Files.Length;
            return onlyText?"已复制 · 仅文本":(state.Nodes.Any(n=>n.Type=="text")?"已复制 · 文本":"已复制")+(packet.Files.Length>0?$" + {packet.Files.Length} 个附件":"")+(missing>0?$" · {missing} 个缺失或重复附件未加入文件对象":"");
        }finally{Volatile.Write(ref copyPending,0);}
    }
    private HwndSource ClipboardWindow(){if(clipboardWindow is not null)return clipboardWindow;clipboardWindow=new(new HwndSourceParameters("Magic handoff clipboard"){ParentWindow=new IntPtr(-3)});clipboardWindow.AddHook((IntPtr h,int message,IntPtr w,IntPtr l,ref bool handled)=>{if(message==0x31d&&listening)Dispatcher.CurrentDispatcher.BeginInvoke(new Action(CollectRetired));return IntPtr.Zero;});return clipboardWindow;}
    private IEnumerable<string> OwnedFiles(Node[] nodes,string id)=>nodes.Select(n=>n.Type=="text"&&n.Reference.Length>0?NativeHandoffStorage.ReferencePath(root,id,n.Reference):n.Type=="file"?n.Path:"").Where(p=>p.Length>0&&NativeHandoffStorage.Owned(root,id,p));
    private HashSet<string>? Protected(){
        var result=new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        try{foreach(var card in controller.State.Boards.SelectMany(DesktopCards.Items).Where(c=>c.Type=="system.handoff"))foreach(string p in OwnedFiles(NativeHandoffStorage.Read(card.Settings,root,card.Id).Nodes,card.Id))result.Add(p);if(File.Exists(controller.Store.BackupPath)){if(new FileInfo(controller.Store.BackupPath).Length>8*1024*1024)return null;var backup=JsonSerializer.Deserialize<LayoutState>(File.ReadAllText(controller.Store.BackupPath),StateStore.Json);if(backup is not null)foreach(var card in backup.Boards.SelectMany(DesktopCards.Items).Where(c=>c.Type=="system.handoff"))foreach(string p in OwnedFiles(NativeHandoffStorage.Read(card.Settings,root,card.Id).Nodes,card.Id))result.Add(p);}
            // RichTextBox undo records can still own removed inline screenshots.
            if(editor is not null&&editing.Length>0){string directory=NativeHandoffStorage.DirectoryFor(root,editing);if(Directory.Exists(directory)){NativeHandoffStorage.NoLinks(root,directory);foreach(string path in Directory.EnumerateFiles(directory).Take(1024))if(NativeHandoffStorage.Owned(root,editing,path))result.Add(path);}}
            if(Clipboard.ContainsFileDropList())foreach(string? p in Clipboard.GetFileDropList())if(p is not null)result.Add(p);
        }catch(Exception e)when(e is not OutOfMemoryException){return null;}return result;
    }
    private void PersistRetired(string id){
        string directory=NativeHandoffStorage.DirectoryFor(root,id);if(!Directory.Exists(directory))return;string path=Path.Combine(directory,".retired.json");NativeHandoffStorage.NoLinks(root,path);
        StateStore.AtomicWrite(path,JsonSerializer.Serialize(new{schemaVersion=1,cardId=id,owner=NativeHandoffStorage.Owner(id),files=retired.Values.Where(v=>v.Card==id).Select(v=>Path.GetFileName(v.Path))}),null);
    }
    private void ReadRetired(){
        string directory=Path.Combine(root,"handoff");if(!Directory.Exists(directory))return;
        try{NativeHandoffStorage.NoLinks(root,directory);foreach(string owner in Directory.EnumerateDirectories(directory).Take(128)){
            string path=Path.Combine(owner,".retired.json");NativeHandoffStorage.NoLinks(root,path);if(!File.Exists(path)||new FileInfo(path).Length>131072)continue;using var doc=JsonDocument.Parse(File.ReadAllText(path));string id=doc.RootElement.GetProperty("cardId").GetString()??"";
            if(Path.GetFileName(owner)!=NativeHandoffStorage.Owner(id))continue;retiredOwners.Add(id);foreach(var value in doc.RootElement.GetProperty("files").EnumerateArray().Take(1024)){string name=value.GetString()??"";if(name!=Path.GetFileName(name))continue;string file=Path.Combine(owner,name);if(NativeHandoffStorage.Owned(root,id,file))retired[file]=(id,file);}
        }if(retired.Count>0)dispatcher.BeginInvoke(DispatcherPriority.ContextIdle,new Action(CollectRetired));}catch(Exception e)when(e is not OutOfMemoryException){controller.Log("handoff_retired_records_unavailable",new{type=e.GetType().Name});}
    }
    private void Retire(string id,IEnumerable<string> paths){bool any=false;foreach(string path in paths)if(NativeHandoffStorage.Owned(root,id,path)){retired[path]=(id,path);any=true;}if(!any)return;retiredOwners.Add(id);PersistRetired(id);CollectRetired();}
    private void CollectRetired(){
        if(disposed)return;if(retired.Count==0){if(listening&&clipboardWindow is not null){RemoveClipboardFormatListener(clipboardWindow.Handle);listening=false;}return;}
        if(Interlocked.CompareExchange(ref cleanupBusy,1,0)!=0)return;var keep=Protected();var next=keep is null?[]:retired.Values.Where(v=>!keep.Contains(v.Path)&&NativeHandoffStorage.Owned(root,v.Card,v.Path)).Take(32).ToArray();
        if(retired.Count>0&&!listening)listening=AddClipboardFormatListener(ClipboardWindow().Handle);else if(retired.Count==0&&listening){RemoveClipboardFormatListener(ClipboardWindow().Handle);listening=false;}
        if(next.Length==0){Volatile.Write(ref cleanupBusy,0);return;}
        var thread=new Thread(()=>{
            try{var existing=next.Where(v=>File.Exists(v.Path)&&NativeHandoffStorage.Owned(root,v.Card,v.Path)).Select(v=>v.Path).ToArray();if(existing.Length>0)ShellFileMove.RecycleMany(existing);}
            catch(Exception e)when(e is not OutOfMemoryException){controller.Log("handoff_resource_recycle_failed",new{type=e.GetType().Name});}
            finally{if(!dispatcher.HasShutdownStarted)dispatcher.BeginInvoke(new Action(()=>{int removed=0;foreach(var v in next)if(!File.Exists(v.Path)){retired.Remove(v.Path);removed++;}foreach(string id in next.Select(v=>v.Card).Distinct())PersistRetired(id);Volatile.Write(ref cleanupBusy,0);if(!disposed&&removed>0)CollectRetired();}));else Volatile.Write(ref cleanupBusy,0);}
        }){IsBackground=true,Name="Magic handoff owned resource recycling"};thread.SetApartmentState(ApartmentState.STA);thread.Start();
    }
    internal void Removed(string id){
        string directory=NativeHandoffStorage.DirectoryFor(root,id);if(!Directory.Exists(directory))return;NativeHandoffStorage.NoLinks(root,directory);var owned=Directory.EnumerateFiles(directory).Take(1024).Where(p=>NativeHandoffStorage.Owned(root,id,p)).ToArray();Retire(id,owned);
    }
    internal void RefreshImages(){} // Attachment chips are vectors; previews load only on hover.
    internal NativeHandoffAttachmentPreview? AttachmentPreview=>attachmentPreview;
    internal NativeHandoffAttachmentCache AttachmentCache=>attachmentCache;
    internal static NativeHandoffStorage.Node[] ReadDocument(FlowDocument document){
        IEnumerable<Node> Inlines(InlineCollection values){foreach(Inline inline in values){if(inline is Run run){if(run.Text.Length>0)yield return new("text",run.Text,Chars:run.Text.Length,Original:NativeHandoffDocumentTags.ReadText(run.Tag));}else if(inline is LineBreak)yield return new("text","\n");else if(inline is Span span)foreach(var node in Inlines(span.Inlines))yield return node;else if(inline is InlineUIContainer container&&container.Child is FrameworkElement child)yield return NativeHandoffDocumentTags.ReadAttachment(child.Tag);}}
        var result=new List<Node>();bool first=true;foreach(var block in document.Blocks){if(!first)result.Add(new("text","\n"));first=false;if(block is Paragraph paragraph)result.AddRange(Inlines(paragraph.Inlines));else throw new LayoutEditException("请使用文字和文件的行内交接内容。");}return result.ToArray();
    }
    internal async Task Show(string board,string id,NativeHandoffInputHost.Origin origin){
        NativeHandoffInputHost.Validate(origin);
        if(editor is {} open&&editing==id&&open.Alive){open.Show(origin);open.Focus();return;}
        if(Interlocked.CompareExchange(ref editorPreparing,1,0)!=0)throw new LayoutEditException("编辑器正在准备，请稍候。");long epoch=++editorEpoch;try{
        var card=Require(board,id);string originalStamp=Stamp(card.Settings);var initial=NativeHandoffStorage.Read(card.Settings,root,id);if(initial.Skipped>0)throw new LayoutEditException("交接数据含有无法识别的条目，原内容已保留，请先检查数据。");
        var expanded=await Task.Run(()=>{int bytes=0;return initial.Nodes.Select(n=>{if(n.Type!="text")return n;string text=NativeHandoffStorage.FullText(n,root,id);bytes+=Encoding.UTF8.GetByteCount(text);if(bytes>NativeHandoffStorage.CopyTextLimit)throw new LayoutEditException("文字过大，原内容保留；请使用文件附件。");return n with{Text=text,Chars=text.Length};}).ToArray();});
        if(disposed||epoch!=editorEpoch)return;if(Stamp(Require(board,id).Settings)!=originalStamp)throw new LayoutEditException("读取期间卡片已变化，请重新打开。");
        if(editor is not null&&closeEditor?.Invoke()!=true)throw new LayoutEditException("另一张交接卡片尚未保存，请先核对草稿。");
        var window=createEditor(origin,controller.Root);editor=window;editing=id;var theme=new NativeWpfTheme();
        void Message(string text)=>window.Window.Status.Text=text;
        var paragraph=new Paragraph{Margin=new(0),LineHeight=28,LineStackingStrategy=LineStackingStrategy.BlockLineHeight};
        var document=new FlowDocument(paragraph){PagePadding=new(6),FontFamily=CommunityFont.Family,FontSize=12.5,Foreground=theme.Ink,LineHeight=28,LineStackingStrategy=LineStackingStrategy.BlockLineHeight,IsOptimalParagraphEnabled=false};
        document.Resources[typeof(Paragraph)]=new Style(typeof(Paragraph)){Setters={
            new Setter(Block.MarginProperty,new Thickness(0)),new Setter(Block.LineHeightProperty,28d),
            new Setter(Block.LineStackingStrategyProperty,LineStackingStrategy.BlockLineHeight)}};
        var input=new RichTextBox(document){IsDocumentEnabled=true,Padding=new(0),Background=Brushes.Transparent,BorderThickness=new(0),Foreground=theme.Ink,CaretBrush=theme.Ink,SelectionBrush=theme.Selection,VerticalScrollBarVisibility=ScrollBarVisibility.Auto,AcceptsReturn=true,UndoLimit=20,AllowDrop=true};
        window.Root.Children.Add(input);
        attachmentPreview=new(window.Window,input,attachmentCache);
        window.Window.PaletteChanged+=palette=>{
            theme=palette;input.Foreground=input.CaretBrush=document.Foreground=palette.Ink;input.SelectionBrush=palette.Selection;
            foreach(var line in document.Blocks.OfType<Paragraph>())foreach(var attachment in line.Inlines.OfType<InlineUIContainer>())if(attachment.Child is Border capsule){capsule.Background=palette.WindowCard;capsule.BorderBrush=palette.Divider;}
        };
        var uncommitted=new HashSet<string>(StringComparer.OrdinalIgnoreCase);trackEditorAsset=path=>uncommitted.Add(path);bool building=true,saving=false,dirty=false;long textEpoch=0;string saved=Stamp(card.Settings);var timer=new DispatcherTimer{Interval=TimeSpan.FromMilliseconds(380)};
        Inline Attachment(Node node,TextPointer? insertion=null){
            string full=NativeHandoffAttachmentCache.Name(node),suffix=Path.GetExtension(full),stem=full[..(full.Length-suffix.Length)];var panel=new StackPanel{Orientation=Orientation.Horizontal,Margin=new(5,0,5,0)};
            panel.Children.Add(CommunityLucideIcon.Create(node.Kind=="image"?"image":"file",theme.Muted));
            panel.Children.Add(new TextBlock{Text=stem,MaxWidth=230,TextTrimming=TextTrimming.CharacterEllipsis,VerticalAlignment=VerticalAlignment.Center,Margin=new(5,0,0,0)});
            panel.Children.Add(new TextBlock{Text=suffix,VerticalAlignment=VerticalAlignment.Center});
            // RichTextBox's restrictive undo reader replaces custom element
            // subclasses with Grid. Keep a standard document Border and apply
            // the same frozen parent contour without changing document nodes.
            var border=new Border{Child=panel,Tag=NativeHandoffDocumentTags.Attachment(node),Height=24,Background=theme.WindowCard,BorderBrush=theme.Divider,BorderThickness=new(1),CornerRadius=new(6),Padding=new(0),Margin=new(2,0,2,0)};NativeContinuousCorners.ClipSurface(border,6,preserveOriginal:false);return insertion is null?new InlineUIContainer(border){BaselineAlignment=BaselineAlignment.Center}:new InlineUIContainer(border,insertion){BaselineAlignment=BaselineAlignment.Center};}
        foreach(var node in expanded){if(node.Type=="text")paragraph.Inlines.Add(new Run(node.Text){Tag=NativeHandoffDocumentTags.Text(node.Original)});else paragraph.Inlines.Add(Attachment(node));}
        Node[] Nodes()=>ReadDocument(input.Document);
        bool Save(){
            timer.Stop();if(building||saving||!dirty)return true;saving=true;try{var current=Require(board,id);if(Stamp(current.Settings)!=saved)throw new LayoutEditException("卡片已被其它操作修改，当前草稿保留，请重新核对。");var previous=NativeHandoffStorage.Read(current.Settings,root,id).Nodes;var nodes=Nodes();var next=NativeHandoffStorage.Write(current.Settings,nodes,root,id,uncommitted);
                controller.Commit(state=>{var target=DesktopCards.Require(state.Boards.Single(b=>b.Id==board),id);if(Stamp(target.Settings)!=saved)throw new LayoutEditException("交接卡片已变化。");target.Settings=next;},"已保存交接内容。");saved=Stamp(next);dirty=false;Message($"{nodes.Count(n=>n.Type=="file"&&n.Kind=="image")} 张图 · {nodes.Count(n=>n.Type=="file"&&n.Kind!="image")} 个文件");var keep=OwnedFiles(NativeHandoffStorage.Read(next,root,id).Nodes,id).ToHashSet(StringComparer.OrdinalIgnoreCase);Retire(id,OwnedFiles(previous,id).Concat(uncommitted).Where(p=>!keep.Contains(p)));uncommitted.Clear();return true;
            }catch(Exception e)when(e is not OutOfMemoryException){Message(e.Message);return false;}finally{saving=false;}}
        void RestoreAttachmentContours(){foreach(var line in input.Document.Blocks.OfType<Paragraph>())foreach(var attachment in line.Inlines.OfType<InlineUIContainer>())if(attachment.Child is Border capsule)NativeContinuousCorners.ClipSurface(capsule,6,preserveOriginal:false);}
        var attachmentSelection=new NativeHandoffAttachmentSelection(input);
        saveEditor=()=>Save();timer.Tick+=(_,_)=>Save();input.TextChanged+=(_,e)=>{++textEpoch;if(building)return;RestoreAttachmentContours();
            dirty=true;timer.Stop();timer.Start();};building=false;
        insertEditorFiles=(entries,position)=>{
            if(Nodes().Length+entries.Length>512)throw new LayoutEditException("交接条目最多 512 项，原内容保留。");
            var cursor=(position??input.Document.ContentEnd).GetInsertionPosition(LogicalDirection.Forward);
            if(cursor is null)throw new LayoutEditException("插入位置已经变化，请重新拖入。");
            input.BeginChange();try{foreach(var node in entries){var attachment=Attachment(node,cursor);cursor=attachment.ElementEnd;input.CaretPosition=cursor;}}finally{input.EndChange();}
            dirty=true;return Save();
        };
        async void InsertPaths(IEnumerable<string> paths,TextPointer? position=null,int maximum=100){try{await AppendFiles(board,id,paths,position,maximum);}catch(Exception e)when(e is not OutOfMemoryException){if(window.Alive)Message(e.Message);}}
        async void InsertBitmap(BitmapSource source){try{await AppendBitmap(board,id,source,input.CaretPosition);}catch(Exception e)when(e is not OutOfMemoryException){if(window.Alive)Message(e.Message);}}
        void Insert(){var dialog=new Microsoft.Win32.OpenFileDialog{Title="插入交接文件",Multiselect=true,CheckFileExists=true};if(dialog.ShowDialog(window.Window)==true)InsertPaths(dialog.FileNames,input.CaretPosition,512);}
        const string inlineDragFormat="MagicCommunity.HandoffInlineDrag.v1";string inlineDragIdentity="";Node[] inlineDragNodes=[];TextRange? inlineDragRange=null;IDataObject? inlineDragData=null;long inlineDragEpoch=-1;
        void ClearInlineDrag(){inlineDragNodes=[];inlineDragRange=null;inlineDragData=null;inlineDragIdentity="";inlineDragEpoch=-1;}
        input.LostMouseCapture+=(_,_)=>ClearInlineDrag();
        DataObject.AddCopyingHandler(input,(_,e)=>{if(!e.IsDragDrop)return;try{ClearInlineDrag();if(!input.IsMouseCaptured||Mouse.LeftButton!=MouseButtonState.Pressed){e.CancelCommand();return;}inlineDragNodes=NativeHandoffSelectionNodes.Read(input.Selection);inlineDragRange=new(input.Selection.Start,input.Selection.End);inlineDragData=e.DataObject;inlineDragEpoch=textEpoch;inlineDragIdentity=Guid.NewGuid().ToString("N");e.DataObject.SetData(inlineDragFormat,inlineDragIdentity,false);}catch(Exception error)when(error is not OutOfMemoryException){ClearInlineDrag();e.CancelCommand();Message(error.Message);}});
        DataObject.AddPastingHandler(input,(_,e)=>{try{if(e.DataObject.GetDataPresent(DataFormats.FileDrop)){e.CancelCommand();InsertPaths((string[])e.DataObject.GetData(DataFormats.FileDrop),input.CaretPosition,512);return;}
            if(e.DataObject.GetDataPresent(DataFormats.Bitmap)){e.CancelCommand();if(e.DataObject.GetData(DataFormats.Bitmap) is not BitmapSource source)throw new LayoutEditException("无法读取此图片。");InsertBitmap(source);return;}
            if(e.DataObject.GetDataPresent(DataFormats.UnicodeText)){e.CancelCommand();string text=e.DataObject.GetData(DataFormats.UnicodeText) as string??"";string currentText=new TextRange(input.Document.ContentStart,input.Document.ContentEnd).Text;
                if(Encoding.UTF8.GetByteCount(text)>NativeHandoffStorage.CopyTextLimit||Encoding.UTF8.GetByteCount(currentText)-Encoding.UTF8.GetByteCount(input.Selection.Text)+Encoding.UTF8.GetByteCount(text)>NativeHandoffStorage.CopyTextLimit)throw new LayoutEditException("编辑文字最多 8 MiB，请改用文件附件。");input.Selection.Text=text;return;}
            e.CancelCommand();Message("请使用文字、图片或文件交接内容。");
        }catch(Exception error)when(error is not OutOfMemoryException){e.CancelCommand();Message(error.Message);}});
        window.Root.AllowDrop=true;
        bool MarkedInline(IDataObject data)=>data.GetDataPresent(inlineDragFormat,false);
        bool OwnInline(IDataObject data)=>ReferenceEquals(data,inlineDragData)&&input.IsMouseCaptured&&inlineDragEpoch==textEpoch&&inlineDragRange is not null&&inlineDragNodes.Length>0&&data.GetDataPresent(inlineDragFormat,false)&&data.GetData(inlineDragFormat,false) as string==inlineDragIdentity;
        void InlineEffect(DragEventArgs e){e.Handled=true;e.Effects=(e.KeyStates&DragDropKeyStates.ControlKey)!=0?(e.AllowedEffects&DragDropEffects.Copy):(e.AllowedEffects&DragDropEffects.Move)!=0?DragDropEffects.Move:e.AllowedEffects&DragDropEffects.Copy;}
        bool DropInline(DragEventArgs e){
            if(!ReferenceEquals(e.Data,inlineDragData)){if(!MarkedInline(e.Data))return false;e.Handled=true;e.Effects=DragDropEffects.None;return true;}if(!OwnInline(e.Data)){e.Handled=true;e.Effects=DragDropEffects.None;ClearInlineDrag();return true;}InlineEffect(e);if(e.Effects==DragDropEffects.None){ClearInlineDrag();return true;}
            var position=input.GetPositionFromPoint(e.GetPosition(input),true);if(position is null||inlineDragRange!.IsEmpty||(position.CompareTo(inlineDragRange.Start)>=0&&position.CompareTo(inlineDragRange.End)<=0)){e.Effects=DragDropEffects.None;ClearInlineDrag();return true;}
            try{NativeHandoffSelectionNodes.Validate(input.Document,inlineDragRange,inlineDragNodes,e.Effects==DragDropEffects.Move,position);}catch{ClearInlineDrag();throw;}
            var entries=inlineDragNodes;inlineDragNodes=[];input.BeginChange();try{
                if(e.Effects==DragDropEffects.Move)inlineDragRange.Text="";
                var cursor=position.GetInsertionPosition(LogicalDirection.Forward)!;foreach(var entry in entries){if(entry.Type=="file"){var inserted=Attachment(entry,cursor);cursor=inserted.ElementEnd;}else{var inserted=new Run(entry.Text,cursor){Tag=NativeHandoffDocumentTags.Text(entry.Original)};cursor=inserted.ElementEnd;}}input.CaretPosition=cursor;
            }finally{input.EndChange();ClearInlineDrag();}return true;
        }
        void DragFiles(object sender,DragEventArgs e){try{if(OwnInline(e.Data)){InlineEffect(e);return;}if(MarkedInline(e.Data)){e.Handled=true;e.Effects=DragDropEffects.None;return;}if(!e.Data.GetDataPresent(DataFormats.FileDrop,false))return;e.Handled=true;e.Effects=(e.AllowedEffects&DragDropEffects.Copy)!=0?DragDropEffects.Copy:DragDropEffects.None;}catch(Exception error)when(error is not OutOfMemoryException){e.Handled=true;e.Effects=DragDropEffects.None;}}
        window.Root.AddHandler(DragDrop.PreviewDragEnterEvent,new DragEventHandler(DragFiles),true);
        window.Root.AddHandler(DragDrop.PreviewDragOverEvent,new DragEventHandler(DragFiles),true);
        window.Root.AddHandler(DragDrop.PreviewDropEvent,new DragEventHandler((sender,e)=>{try{if(DropInline(e))return;if(!e.Data.GetDataPresent(DataFormats.FileDrop,false))return;DragFiles(sender,e);if(e.Effects!=DragDropEffects.Copy)return;var position=input.GetPositionFromPoint(e.GetPosition(input),true)??input.Document.ContentEnd;InsertPaths((string[])e.Data.GetData(DataFormats.FileDrop,false),position);}catch(Exception error)when(error is not OutOfMemoryException){e.Handled=true;e.Effects=DragDropEffects.None;Message(error.Message);}}),true);
        void Closed(){timer.Stop();ClearInlineDrag();attachmentSelection.Dispose();attachmentPreview?.Dispose();attachmentPreview=null;window.Dispose();if(ReferenceEquals(editor,window)){editor=null;editing="";trackEditorAsset=null;insertEditorFiles=null;saveEditor=null;closeEditor=null;CollectRetired();changed();}}
        window.Window.CloseGuard=Save;
        window.Window.Closed+=(_,_)=>Closed();
        bool Finish()=>window.TryClose();
        closeEditor=Finish;window.Window.Command=async command=>{if(command=="insert")Insert();else if(command=="done")Finish();else if(command=="copy"&&Save())try{Message(await Copy(board,id,false));}catch(Exception e)when(e is not OutOfMemoryException){Message(e.Message);}};
        window.Window.PreviewKeyDown+=(_,e)=>{if(e.Key==Key.Escape||e.Key==Key.Enter&&Keyboard.Modifiers==ModifierKeys.Control){e.Handled=true;Finish();}};
        changed();window.Show(origin);window.FocusInput(input);
        _=window.Window.Dispatcher.BeginInvoke(DispatcherPriority.Input,new Action(()=>{if(window.Visible)window.FocusInput(input);}));
        }catch{if(editor is {Visible:false} orphan&&editing==id){attachmentPreview?.Dispose();attachmentPreview=null;orphan.Dispose();editor=null;editing="";trackEditorAsset=null;insertEditorFiles=null;closeEditor=null;saveEditor=null;}throw;}
        finally{Volatile.Write(ref editorPreparing,0);}
    }
    public void Dispose(){if(disposed)return;saveEditor?.Invoke();foreach(string id in retiredOwners)PersistRetired(id);disposed=true;++editorEpoch;attachmentPreview?.Dispose();attachmentPreview=null;editor?.Dispose();attachmentCache.Dispose();if(listening&&clipboardWindow is not null)RemoveClipboardFormatListener(clipboardWindow.Handle);clipboardWindow?.Dispose();lock(gate){desired=[];present.Clear();}retired.Clear();}
    [DllImport("user32.dll")]private static extern bool AddClipboardFormatListener(IntPtr window);
    [DllImport("user32.dll")]private static extern bool RemoveClipboardFormatListener(IntPtr window);
}
