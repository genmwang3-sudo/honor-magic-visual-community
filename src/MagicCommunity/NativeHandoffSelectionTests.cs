using System.IO;
using System.Runtime.InteropServices;
using System.Reflection;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Documents;
using System.Windows.Interop;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
namespace MagicCommunity;
internal static class NativeHandoffSelectionTests
{
    private static byte[]? priorButtons;
    internal static void Run(string fixture,Action<string,bool> check)
    {
        NativeHandoffParagraphTests.RequireInactiveDesktop();string root=Path.Combine(fixture,"selection-owned");Directory.CreateDirectory(root);
        var controller=new AppController(Path.Combine(root,"state"));var board=controller.State.Boards.First();var card=new DesktopCard{Type="system.handoff",Columns=4,Rows=2};
        string file=Path.Combine(root,"说明.txt");File.WriteAllText(file,"owned attachment");
        var future=JsonSerializer.SerializeToElement(new{t="text",v="中文 English ",future=new{flag="preserve",level=7}});
        card.Settings=NativeHandoffStorage.Write(card.Settings,[new("text","中文 English ",Original:future),new("file",Path:file,Name:"说明.txt",Extension:"TXT",Bytes:16),new("text"," 后续文字")],controller.Root,card.Id);board.Cards=[card];board.Grid??=new();board.Grid.Placements[DesktopCards.Key(card)]=new(0,0,4,2);
        using var origin=new HwndSource(new HwndSourceParameters("Owned selection origin",800,600){WindowStyle=unchecked((int)0x80000000),PositionX=-30000,PositionY=-30000});NativeHandoffInputHost? host=null;
        using var service=new NativeHandoffCards(controller,()=>{},null,(source,path)=>host=new(source,path,isolated:true));var prior=SynchronizationContext.Current;SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext());
        try{
            LateTagIndex(new(origin.Handle),controller.Root,root,check);
            NativeHandoffHoverTests.Pump(service.Show(board.Id,card.Id,new(origin.Handle)));host!.Window.UpdateLayout();var input=(RichTextBox)host.Root.Children[0];
            // Stable graphic selection even though the user's input desktop is
            // never switched to this owned window.
            input.IsInactiveSelectionHighlightEnabled=true;
            var inline=input.Document.Blocks.OfType<Paragraph>().SelectMany(p=>p.Inlines.OfType<InlineUIContainer>()).Single();var chip=(Border)inline.Child;
            void Flush(){host.Window.UpdateLayout();NativeHandoffHoverTests.Pump(Task.Delay(70));host.Window.UpdateLayout();}
            host.Window.Activate();input.Focus();Flush();
            var mouse=new List<object>();input.AddHandler(Mouse.PreviewMouseMoveEvent,new MouseEventHandler((_,args)=>mouse.Add(new{source=args.OriginalSource.GetType().Name,point=args.GetPosition(input).ToString()})),true);
            var cursor=chip.PointToScreen(new(chip.ActualWidth/2,chip.ActualHeight/2));var nativePoint=new NativePoint{X=(int)cursor.X,Y=(int)cursor.Y};ScreenToClient(host.Handle,ref nativePoint);SetCapture(host.Handle);bool ownCapture=GetCapture()==host.Handle;
            SendMessage(host.Handle,0x200,IntPtr.Zero,(IntPtr)((nativePoint.Y&0xffff)<<16|(nativePoint.X&0xffff)));Flush();ReleaseCapture();service.AttachmentPreview!.Hide(false);
            Snapshot((FrameworkElement)host.Window.Content,Path.Combine(root,"unselected.png"));
            input.Selection.Select(inline.ElementStart,inline.ElementEnd);Flush();
            static IEnumerable<DependencyObject> Visuals(DependencyObject node){yield return node;for(int i=0;i<VisualTreeHelper.GetChildrenCount(node);i++)foreach(var child in Visuals(VisualTreeHelper.GetChild(node,i)))yield return child;}
            var layers=Visuals(host.Window).OfType<AdornerLayer>().ToArray();var adorners=layers.SelectMany(layer=>Enumerable.Range(0,VisualTreeHelper.GetChildrenCount(layer)).Select(i=>VisualTreeHelper.GetChild(layer,i))).OfType<Adorner>().ToArray();
            var caret=adorners.FirstOrDefault(a=>a.GetType().FullName=="System.Windows.Documents.CaretElement");
            var at=caret is null?new Point():chip.TranslatePoint(new(.25,.25),caret);var drawing=caret is null?null:VisualTreeHelper.GetDrawing(caret);
            static IEnumerable<Geometry> Geometries(Drawing? drawing){if(drawing is GeometryDrawing geometry&&geometry.Brush is not null)yield return geometry.Geometry;else if(drawing is DrawingGroup group)foreach(var child in group.Children)foreach(var shape in Geometries(child))yield return shape;}
            bool rawRectangle=Geometries(drawing).Any(g=>g.FillContains(at));bool clipped=caret?.Clip is {} clip&&!clip.FillContains(at);
            Snapshot((FrameworkElement)host.Window.Content,Path.Combine(root,"attachment-selected.png"));
            var drawn=Visuals(host.Window).OfType<Visual>().Select(visual=>{Point probe=new();try{probe=chip.TransformToVisual(visual).Transform(new(.25,.25));}catch(InvalidOperationException){}return new{type=visual.GetType().Name,cornerCovered=Geometries(VisualTreeHelper.GetDrawing(visual)).Any(shape=>shape.FillContains(probe)),clip=VisualTreeHelper.GetClip(visual)?.ToString()};}).ToArray();
            File.WriteAllText(Path.Combine(root,"selection-probe.json"),JsonSerializer.Serialize(new{adorners=adorners.Select(a=>a.GetType().FullName),layers=layers.Length,chip.IsEnabled,chip.Focusable,input.IsSelectionActive,input.IsKeyboardFocused,ownCapture,mouse,drawn,rawRectangle,clipped,selectionBounds=Geometries(drawing).Select(g=>g.Bounds.ToString()),elementStart=inline.ElementStart.GetCharacterRect(LogicalDirection.Forward).ToString(),contentStart=inline.ContentStart.GetCharacterRect(LogicalDirection.Forward).ToString(),contentEnd=inline.ContentEnd.GetCharacterRect(LogicalDirection.Backward).ToString(),elementEnd=inline.ElementEnd.GetCharacterRect(LogicalDirection.Backward).ToString(),point=at.ToString(),clip=caret?.Clip?.ToString(),chipClip=chip.Clip?.ToString()},new JsonSerializerOptions{WriteIndented=true}));
            check("attachment rectangle originates in WPF selection drawing not chip focus",caret is not null&&rawRectangle&&!chip.Focusable);
            check("only the attachment outside contour is excluded from selection",clipped);
            check("text selection brush caret and document remain enabled",input.SelectionBrush is not null&&input.CaretBrush is not null&&input.IsDocumentEnabled);
            var mask=caret!.Clip;caret.SetCurrentValue(UIElement.ClipProperty,null);Snapshot((FrameworkElement)host.Window.Content,Path.Combine(root,"selection-without-local-mask.png"));caret.SetCurrentValue(UIElement.ClipProperty,mask);
            var renderView=caret.AdornedElement;var cell=inline.ContentStart.GetCharacterRect(LogicalDirection.Forward);var end=inline.ContentEnd.GetCharacterRect(LogicalDirection.Backward);
            var center=input.TransformToVisual(caret).Transform(new Point((cell.Left+end.Left)/2,cell.Top+cell.Height/2));
            check("selected capsule has no WPF rectangular overlay even in its center",mask is not null&&!mask.FillContains(center));
            var first=input.Document.Blocks.OfType<Paragraph>().First().Inlines.OfType<Run>().First();
            input.Selection.Select(first.ContentStart,first.ContentEnd);Flush();
            check("plain text selection restores the untouched WPF selection renderer",caret.Clip is null&&Geometries(VisualTreeHelper.GetDrawing(caret)).Any());
            input.Selection.Select(first.ContentStart,input.Document.ContentEnd);Flush();
            var textCell=first.ContentStart.GetCharacterRect(LogicalDirection.Forward);var textPoint=input.TransformToVisual(caret).Transform(new Point(textCell.Left+4,textCell.Top+textCell.Height/2));
            check("mixed text and capsule selection clips only the attachment cell",caret.Clip is {} mixed&&mixed.FillContains(textPoint)&&!mixed.FillContains(center));
            input.Selection.Select(inline.ElementStart,inline.ElementEnd);Flush();
            foreach(int dpi in new[]{96,120,144,192,288})Snapshot((FrameworkElement)host.Window.Content,Path.Combine(root,$"attachment-selected-{dpi}.png"),dpi);

            var buttons=new List<object>();input.AddHandler(Mouse.PreviewMouseDownEvent,new MouseButtonEventHandler((_,args)=>buttons.Add(new{source=args.OriginalSource.GetType().Name,state=args.ButtonState.ToString()})),true);
            input.CaretPosition=input.Document.ContentEnd;NativeHandoffHoverTests.Move(host,chip,new(chip.ActualWidth/2,chip.ActualHeight/2));Button(host,true);Button(host,false);Flush();
            File.WriteAllText(Path.Combine(root,"mouse-click-probe.json"),JsonSerializer.Serialize(new{buttons,input.IsKeyboardFocused,input.Selection.IsEmpty,text=input.Selection.Text,start=input.Document.ContentStart.GetOffsetToPosition(input.Selection.Start),end=input.Document.ContentStart.GetOffsetToPosition(input.Selection.End),inlineStart=input.Document.ContentStart.GetOffsetToPosition(inline.ContentStart),inlineEnd=input.Document.ContentStart.GetOffsetToPosition(inline.ContentEnd)},new JsonSerializerOptions{WriteIndented=true}));
            check("actual self HWND capsule click retains WPF whole-inline selection and focus",buttons.Count>0&&input.Selection.Start.CompareTo(inline.ContentStart)<=0&&input.Selection.End.CompareTo(inline.ContentEnd)>=0&&input.IsKeyboardFocused);
            // Begin outside a selection so WPF builds a real text range across
            // the inline rather than starting its OLE move operation.
            input.CaretPosition=input.Document.ContentEnd;NativeHandoffHoverTests.Move(host,input,new(8,14));Button(host,true);
            NativeHandoffHoverTests.Move(host,input,new(235,14));Button(host,false);Flush();
            check("actual mouse selection crosses text and attachment without disabling inline",input.Selection.Start.CompareTo(inline.ContentStart)<0&&input.Selection.End.CompareTo(inline.ContentEnd)>0&&input.IsDocumentEnabled);
            check("crossing selection still excludes only capsule overlay",caret.Clip is {} dragged&&!dragged.FillContains(center)&&dragged.FillContains(textPoint));

            // Real source serialization, canceled by the public copying hook
            // before entering OLE's physical input loop. Then use the normal
            // WPF target route with that same owned payload and move effect.
            input.Selection.Select(first.ContentStart,inline.ElementEnd);Flush();int copies=0;IDataObject? dragData=null;DragEventArgs? drop=null;
            var last=((Paragraph)input.Document.Blocks.LastBlock!).Inlines.OfType<Run>().Last();var target=last.ContentEnd.GetCharacterRect(LogicalDirection.Backward);var dropAt=new Point(target.Right+2,target.Top+target.Height/2);
            DragEventArgs Drop(IDataObject data,DragDropKeyStates keys=DragDropKeyStates.None){var constructor=typeof(DragEventArgs).GetConstructors(BindingFlags.Instance|BindingFlags.NonPublic).Single(c=>c.GetParameters().Length==5);var args=(DragEventArgs)constructor.Invoke([data,keys,DragDropEffects.Copy|DragDropEffects.Move,input,dropAt]);args.RoutedEvent=DragDrop.PreviewDropEvent;return args;}
            DataObjectCopyingEventHandler captureDrag=(_,args)=>{if(args.IsDragDrop){copies++;dragData=args.DataObject;var cloned=new DataObject();foreach(string format in dragData.GetFormats(false))cloned.SetData(format,dragData.GetData(format,false),false);var forged=Drop(cloned);input.RaiseEvent(forged);check("copied current GUID on a different DataObject is rejected during active gesture",forged.Handled&&forged.Effects==DragDropEffects.None);var wrapper=Drop(new DataObject(dragData));input.RaiseEvent(wrapper);check("unconfirmed managed wrapper cannot impersonate the exact drag source",wrapper.Handled&&wrapper.Effects==DragDropEffects.None);drop=Drop(dragData);input.RaiseEvent(drop);args.CancelCommand();}};DataObject.AddCopyingHandler(input,captureDrag);
            NativeHandoffHoverTests.Move(host,chip,new(chip.ActualWidth/2,chip.ActualHeight/2));Button(host,true);
            NativeHandoffHoverTests.Move(host,input,new(270,14));Button(host,false);DataObject.RemoveCopyingHandler(input,captureDrag);Flush();
            File.WriteAllText(Path.Combine(root,"drag-source-probe.json"),JsonSerializer.Serialize(new{copies,formats=dragData?.GetFormats(false),xaml=dragData?.GetDataPresent(DataFormats.Xaml),package=dragData?.GetDataPresent(DataFormats.XamlPackage),xamlText=dragData?.GetData(DataFormats.Xaml,false) as string},new JsonSerializerOptions{WriteIndented=true}));
            check("actual mouse drag source serializes rich attachment before OLE",copies==1&&(dragData?.GetDataPresent(DataFormats.XamlPackage)==true||dragData?.GetDataPresent(DataFormats.Xaml)==true));
            if(drop is null)throw new InvalidOperationException("Owned drag did not reach target route.");
            var reordered=NativeHandoffCards.ReadDocument(input.Document);File.WriteAllText(Path.Combine(root,"mouse-editing.json"),JsonSerializer.Serialize(new{buttons,dragCopyEvents=copies,drop.Handled,drop.Effects,nodes=reordered,scope="Self HWND mouse source and actual WPF Drop route with owned source data; OLE loop canceled before publication. No SendInput or physical cursor move."},new JsonSerializerOptions{WriteIndented=true}));
            check("WPF same-editor move retains one named attachment at new text position",drop.Handled&&reordered.Count(n=>n.Type=="file")==1&&reordered.Last().Type=="file"&&reordered.Last().Name=="说明.txt");
            int Futures(IEnumerable<NativeHandoffStorage.Node> nodes)=>nodes.Count(n=>n.Type=="text"&&n.Text.Contains("中文")&&n.Original is {} original&&original.TryGetProperty("future",out var value)&&value.GetProperty("flag").GetString()=="preserve"&&value.GetProperty("level").GetInt32()==7);
            NativeHandoffHoverTests.Pump(Task.Delay(450));check("mixed move save preserves unknown text run fields",Futures(NativeHandoffStorage.Read(DesktopCards.Require(controller.State.Boards.Single(b=>b.Id==board.Id),card.Id).Settings,controller.Root,card.Id).Nodes)==1);
            ApplicationCommands.Undo.Execute(null,input);Flush();inline=input.Document.Blocks.OfType<Paragraph>().SelectMany(p=>p.Inlines.OfType<InlineUIContainer>()).Single();chip=(Border)inline.Child;
            check("reordering undo restores attachment before trailing text",NativeHandoffCards.ReadDocument(input.Document).Last().Type=="text");
            first=input.Document.Blocks.OfType<Paragraph>().First().Inlines.OfType<Run>().First();input.Selection.Select(first.ContentStart,inline.ElementEnd);Flush();
            DataObjectCopyingEventHandler copyDrag=(_,args)=>{if(args.IsDragDrop){var copy=Drop(args.DataObject,DragDropKeyStates.ControlKey);input.RaiseEvent(copy);check("Ctrl copy retains original attachment and adds one at target",copy.Handled&&copy.Effects==DragDropEffects.Copy&&NativeHandoffCards.ReadDocument(input.Document).Count(n=>n.Type=="file")==2);args.CancelCommand();}};DataObject.AddCopyingHandler(input,copyDrag);NativeHandoffHoverTests.Move(host,chip,new(chip.ActualWidth/2,chip.ActualHeight/2));Button(host,true);NativeHandoffHoverTests.Move(host,input,new(275,14));Button(host,false);DataObject.RemoveCopyingHandler(input,copyDrag);Flush();
            NativeHandoffHoverTests.Pump(Task.Delay(450));check("mixed copy save preserves both unknown text run fields",Futures(NativeHandoffStorage.Read(DesktopCards.Require(controller.State.Boards.Single(b=>b.Id==board.Id),card.Id).Settings,controller.Root,card.Id).Nodes)==2&&NativeHandoffStorage.Read(DesktopCards.Require(controller.State.Boards.Single(b=>b.Id==board.Id),card.Id).Settings,controller.Root,card.Id).Nodes.Count(n=>n.Type=="file")==2);ApplicationCommands.Undo.Execute(null,input);Flush();inline=input.Document.Blocks.OfType<Paragraph>().SelectMany(p=>p.Inlines.OfType<InlineUIContainer>()).Single();chip=(Border)inline.Child;
            var stale=Drop(dragData!);input.RaiseEvent(stale);check("ended gesture payload and copied old marker cannot use inline move route",stale.Handled&&stale.Effects==DragDropEffects.None&&NativeHandoffCards.ReadDocument(input.Document).Count(n=>n.Type=="file")==1);
            var external=new DataObject();external.SetData("MagicCommunity.HandoffInlineDrag.v1","forged");external.SetData(DataFormats.Xaml,"<Button xmlns='http://schemas.microsoft.com/winfx/2006/xaml/presentation'>foreign</Button>");external.SetData(DataFormats.UnicodeText,"外部净化文本");
            var fake=Drop(external);input.RaiseEvent(fake);check("external same-format object cannot invoke editor attachment route",fake.Handled&&fake.Effects==DragDropEffects.None);
            input.Selection.Select(inline.ElementStart,inline.ElementEnd);IDataObject? cancelledData=null;string beforeCancel=JsonSerializer.Serialize(NativeHandoffCards.ReadDocument(input.Document));
            DataObjectCopyingEventHandler cancelOnly=(_,args)=>{if(args.IsDragDrop){cancelledData=args.DataObject;args.CancelCommand();}};DataObject.AddCopyingHandler(input,cancelOnly);NativeHandoffHoverTests.Move(host,chip,new(chip.ActualWidth/2,chip.ActualHeight/2));Button(host,true);NativeHandoffHoverTests.Move(host,input,new(270,14));Button(host,false);DataObject.RemoveCopyingHandler(input,cancelOnly);Flush();
            check("cancelled gesture preserves document and creates owned payload",cancelledData is not null&&beforeCancel==JsonSerializer.Serialize(NativeHandoffCards.ReadDocument(input.Document)));var afterCancel=Drop(cancelledData!);input.RaiseEvent(afterCancel);check("cancelled payload cannot reopen ended source identity",afterCancel.Handled&&afterCancel.Effects==DragDropEffects.None);
            var onlyXaml=new DataObject(DataFormats.Xaml,"<Button xmlns='http://schemas.microsoft.com/winfx/2006/xaml/presentation'>foreign</Button>");var beforeXaml=JsonSerializer.Serialize(NativeHandoffCards.ReadDocument(input.Document));var blocked=new DataObjectPastingEventArgs(onlyXaml,true,DataFormats.Xaml){RoutedEvent=DataObject.PastingEvent};input.RaiseEvent(blocked);check("external XAML-only payload is rejected without loading controls",blocked.CommandCancelled&&beforeXaml==JsonSerializer.Serialize(NativeHandoffCards.ReadDocument(input.Document)));
            input.CaretPosition=input.Document.ContentEnd;var paste=new DataObjectPastingEventArgs(external,true,DataFormats.Xaml){RoutedEvent=DataObject.PastingEvent};input.RaiseEvent(paste);Flush();
            check("external rich drag keeps existing plain text sanitization",paste.CommandCancelled&&NativeHandoffCards.ReadDocument(input.Document).Count(n=>n.Type=="file")==1&&new TextRange(input.Document.ContentStart,input.Document.ContentEnd).Text.Contains("外部净化文本"));ApplicationCommands.Undo.Execute(null,input);Flush();
            inline=input.Document.Blocks.OfType<Paragraph>().SelectMany(p=>p.Inlines.OfType<InlineUIContainer>()).Single();chip=(Border)inline.Child;NativeHandoffHoverTests.Move(host,chip,new(chip.ActualWidth/2,chip.ActualHeight/2));NativeHandoffHoverTests.Pump(Task.Delay(600));check("actual editor hover is visible before deleting its attachment",service.AttachmentPreview!.Open);

            input.Selection.Select(inline.ElementStart,inline.ElementEnd);EditingCommands.Delete.Execute(null,input);Flush();
            check("real WPF delete removes only the selected capsule",!input.Document.Blocks.OfType<Paragraph>().SelectMany(p=>p.Inlines.OfType<InlineUIContainer>()).Any()&&new TextRange(input.Document.ContentStart,input.Document.ContentEnd).Text.Contains("中文 English"));
            check("deleted hovered attachment closes the editor preview without mouse motion",!service.AttachmentPreview!.Open);
            ApplicationCommands.Undo.Execute(null,input);Flush();
            inline=input.Document.Blocks.OfType<Paragraph>().SelectMany(p=>p.Inlines.OfType<InlineUIContainer>()).Single();chip=(Border)inline.Child;
            check("undo restores standard attachment Border name suffix and contour",chip.GetType()==typeof(Border)&&NativeHandoffDocumentTags.ReadAttachment(chip.Tag).Name=="说明.txt"&&chip.Clip is not null);
            input.Selection.Select(inline.ElementStart,inline.ElementEnd);Flush();
            var liveView=(UIElement)((ScrollViewer)input.Template.FindName("PART_ContentHost",input)).Content;var liveCaret=AdornerLayer.GetAdornerLayer(liveView)!.GetAdorners(liveView)!.Single(a=>a.GetType().FullName=="System.Windows.Documents.CaretElement");
            var cellStart=inline.ContentStart.GetCharacterRect(LogicalDirection.Forward);var cellEnd=inline.ContentEnd.GetCharacterRect(LogicalDirection.Backward);var restored=input.TransformToVisual(liveCaret).Transform(new Point((cellStart.Left+cellEnd.Left)/2,(cellStart.Top+cellEnd.Bottom)/2));Snapshot((FrameworkElement)host.Window.Content,Path.Combine(root,"attachment-undo-selected.png"));bool rawUndo=Geometries(VisualTreeHelper.GetDrawing(liveCaret)).Any(shape=>shape.FillContains(restored));
            File.WriteAllText(Path.Combine(root,"undo-mask-probe.json"),JsonSerializer.Serialize(new{sameRenderer=ReferenceEquals(liveCaret,caret),baseline=inline.BaselineAlignment.ToString(),cellStart=cellStart.ToString(),cellEnd=cellEnd.ToString(),point=restored.ToString(),chipCorner=chip.TranslatePoint(new(.25,.25),liveCaret).ToString(),rawSelectionCoversProbe=rawUndo,clip=liveCaret.Clip?.ToString(),covered=liveCaret.Clip?.FillContains(restored)},new JsonSerializerOptions{WriteIndented=true}));check("undo-restored attachment selection cell uses the current local mask",rawUndo&&liveCaret.Clip is {} undo&&!undo.FillContains(restored));caret=liveCaret;
            input.CaretPosition=inline.ElementEnd.GetInsertionPosition(LogicalDirection.Forward);int committed=0;
            input.AddHandler(TextCompositionManager.TextInputEvent,new TextCompositionEventHandler((_,args)=>{if(args.Text=="输入法确认")committed++;}),true);
            var composition=new TextComposition(InputManager.Current,input,"输入法确认",TextCompositionAutoComplete.Off);TextCompositionManager.StartComposition(composition);TextCompositionManager.CompleteComposition(composition);Flush();
            check("IME composition commits once beside capsule without losing focus",committed==1&&input.IsKeyboardFocused&&new TextRange(input.Document.ContentStart,input.Document.ContentEnd).Text.Contains("输入法确认"));
            check("collapsed caret restores original renderer clip",caret.Clip is null);
            var chrome=(Border)host.Window.Content;check("normal DWM caption owns outside contour with no second client radius",host.Window.WindowStyle==WindowStyle.SingleBorderWindow&&host.Window.ResizeMode==ResizeMode.CanResize&&!host.Window.AllowsTransparency&&chrome is NativeSmoothBorder&&chrome.CornerRadius==new CornerRadius(0)&&VisualTreeHelper.GetClip(chrome)?.FillContains(new Point(chrome.ActualWidth-.25,chrome.ActualHeight-.25))==true);
            File.WriteAllText(Path.Combine(root,"selection-boundaries.json"),JsonSerializer.Serialize(new{selectionRenderer=caret.GetType().FullName,selectionOverlayExcluded="only selected attachment text cells",maximumAttachmentCells=512,renderDpi=new[]{96,120,144,192,288},actualWindowDpi=VisualTreeHelper.GetDpi(host.Window).DpiScaleX*96,clientRadius=chrome.CornerRadius.ToString(),physicalReorderTested=false,nonClientDwmPixelsTested=false},new JsonSerializerOptions{WriteIndented=true}));
            host.Window.ForceClose();
            ClipOwnership(new(origin.Handle),controller.Root,check);
            Budgets(new(origin.Handle),root,file,dragData!,check);
        }finally{if(priorButtons is not null){SetKeyboardState(priorButtons);priorButtons=null;}NativeHandoffHoverTests.ReleaseMouse();SynchronizationContext.SetSynchronizationContext(prior);}
    }
    internal static void Snapshot(FrameworkElement element,string path,int dpi=96){int width=Math.Max(1,(int)Math.Ceiling(element.ActualWidth*dpi/96)),height=Math.Max(1,(int)Math.Ceiling(element.ActualHeight*dpi/96));var render=new RenderTargetBitmap(width,height,dpi,dpi,PixelFormats.Pbgra32);render.Render(element);var png=new PngBitmapEncoder();png.Frames.Add(BitmapFrame.Create(render));using var stream=File.Create(path);png.Save(stream);}
    private static void ClipOwnership(NativeHandoffInputHost.Origin origin,string root,Action<string,bool> check){
        using var host=new NativeHandoffInputHost(origin,root,isolated:true);var capsule=new Border{Width=80,Height=24,Tag=NativeHandoffDocumentTags.Attachment(new("file",Name:"边界.txt",Path:"C:\\Owned\\边界.txt")),Child=new TextBlock{Text="边界.txt"}};
        var inline=new InlineUIContainer(capsule);var input=new RichTextBox(new(new Paragraph(inline))){IsDocumentEnabled=true};host.Root.Children.Add(input);host.Show(origin);host.Window.Activate();input.Focus();input.Selection.Select(inline.ElementStart,inline.ElementEnd);
        void Flush(){host.Window.UpdateLayout();NativeHandoffHoverTests.Pump(Task.Delay(60));host.Window.UpdateLayout();}Flush();
        static IEnumerable<DependencyObject> All(DependencyObject node){yield return node;for(int i=0;i<VisualTreeHelper.GetChildrenCount(node);i++)foreach(var child in All(VisualTreeHelper.GetChild(node,i)))yield return child;}
        var caret=All(host.Window).OfType<Adorner>().Single(a=>a.GetType().FullName=="System.Windows.Documents.CaretElement");var initial=new RectangleGeometry(new Rect(-10,-10,2000,2000));caret.Clip=initial;
        using var lease=new NativeHandoffAttachmentSelection(input);Flush();
        check("local mask never freezes an externally owned mutable initial clip",!initial.IsFrozen&&!ReferenceEquals(caret.Clip,initial)&&caret.Clip?.IsFrozen==true);
        var replacement=new RectangleGeometry(new Rect(-8,-8,1800,1800));caret.Clip=replacement;Flush();
        check("replacement external clip becomes the new mutable mask base",!replacement.IsFrozen&&!ReferenceEquals(caret.Clip,replacement));
        var before=caret.Clip;replacement.Rect=new(-5,-5,1700,1700);Flush();
        check("external mutable clip changes rebuild a private snapshot",!replacement.IsFrozen&&!ReferenceEquals(caret.Clip,before));
        lease.Dispose();check("selection mask disposal restores latest external clip by identity",ReferenceEquals(caret.Clip,replacement)&&!replacement.IsFrozen);host.Window.ForceClose();
    }
    private static void LateTagIndex(NativeHandoffInputHost.Origin origin,string stateRoot,string evidence,Action<string,bool> check){
        using var host=new NativeHandoffInputHost(origin,stateRoot,isolated:true);var paragraph=new Paragraph();var input=new RichTextBox(new(paragraph)){IsDocumentEnabled=true,IsInactiveSelectionHighlightEnabled=true,Padding=new Thickness(16,8,16,8),Height=100};host.Root.Children.Add(input);host.Show(origin);host.Window.Activate();input.Focus();host.Window.UpdateLayout();using var selection=new NativeHandoffAttachmentSelection(input);
        var capsule=new Border{Width=90,Height=24,Child=new TextBlock{Text="迟到信息.txt"}};var inline=new InlineUIContainer(capsule);var sequence=new List<string>();input.TextChanged+=(_,_)=>sequence.Add(capsule.Tag is null?"TextChanged before Tag":"TextChanged with Tag");paragraph.Inlines.Add(inline);capsule.Tag=NativeHandoffDocumentTags.Attachment(new("file",Name:"迟到信息.txt",Path:"C:\\Owned\\late.txt"));sequence.Add("Tag restored");input.Selection.Select(inline.ElementStart,inline.ElementEnd);host.Window.UpdateLayout();NativeHandoffHoverTests.Pump(Task.Delay(70));host.Window.UpdateLayout();
        var view=(UIElement)((ScrollViewer)input.Template.FindName("PART_ContentHost",input)).Content;var caret=AdornerLayer.GetAdornerLayer(view)!.GetAdorners(view)!.Single(a=>a.GetType().FullName=="System.Windows.Documents.CaretElement");var start=inline.ContentStart.GetCharacterRect(LogicalDirection.Forward);var end=inline.ContentEnd.GetCharacterRect(LogicalDirection.Backward);var point=input.TransformToVisual(caret).Transform(new Point((start.Left+end.Left)/2,(start.Top+end.Bottom)/2));bool clipped=caret.Clip is {} clip&&!clip.FillContains(point);
        static bool Covers(Drawing? drawing,Point probe)=>drawing is GeometryDrawing geometry?geometry.Brush is not null&&geometry.Geometry.FillContains(probe):drawing is DrawingGroup group&&group.Children.Any(child=>Covers(child,probe));bool raw=Covers(VisualTreeHelper.GetDrawing(caret),point);
        File.WriteAllText(Path.Combine(evidence,"late-tag-index.json"),JsonSerializer.Serialize(new{sequence,clipped,rawSelectionCoversProbe=raw,renderer=caret.GetType().FullName,point=point.ToString(),chipCorner=capsule.TranslatePoint(new(.25,.25),caret).ToString(),cellStart=start.ToString(),cellEnd=end.ToString(),clip=caret.Clip?.ToString()},new JsonSerializerOptions{WriteIndented=true}));check("attachment Tag restored after TextChanged is indexed before selection drawing",raw&&clipped);
        void Flush(){host.Window.UpdateLayout();NativeHandoffHoverTests.Pump(Task.Delay(70));host.Window.UpdateLayout();}
        object Probe(bool scrolled){
            var current=AdornerLayer.GetAdornerLayer(view)!.GetAdorners(view)!.Single(a=>a.GetType().FullName=="System.Windows.Documents.CaretElement");
            var a=inline.ContentStart.GetCharacterRect(LogicalDirection.Forward);var b=inline.ContentEnd.GetCharacterRect(LogicalDirection.Backward);var bounds=input.TransformToVisual(current).TransformBounds(new Rect(new Point(a.Left,a.Top),new Point(b.Right,b.Bottom)));
            var probes=new[]{new Point(bounds.Left+.25,bounds.Top+.25),new Point(bounds.Right-.25,bounds.Top+.25),new Point(bounds.Left+.25,bounds.Bottom-.25),new Point(bounds.Right-.25,bounds.Bottom-.25),new Point(bounds.Left+bounds.Width/2,bounds.Top+bounds.Height/2)};
            bool rawAll=probes.All(p=>Covers(VisualTreeHelper.GetDrawing(current),p));bool excluded=probes.All(p=>current.Clip is {} shape&&!shape.FillContains(p));
            check(scrolled?"scrolled padded input excludes all attachment cell edges in adorner coordinates":"padded input excludes all attachment cell edges in adorner coordinates",rawAll&&excluded&&(!scrolled||input.VerticalOffset>0));
            return new{scrolled,input.VerticalOffset,cell=bounds.ToString(),rawAll,excluded,probes=probes.Select(p=>p.ToString())};
        }
        var padded=Probe(false);var before=new Run("文字 ");paragraph.Inlines.InsertBefore(inline,before);paragraph.Inlines.Add(new Run(" 后续"));
        for(int i=0;i<12;i++)input.Document.Blocks.InsertBefore(paragraph,new Paragraph(new Run("前行 "+i)));
        for(int i=0;i<12;i++)input.Document.Blocks.Add(new Paragraph(new Run("后行 "+i)));
        Flush();var top=inline.ContentStart.GetCharacterRect(LogicalDirection.Forward).Top+input.VerticalOffset;input.ScrollToVerticalOffset(top-input.Padding.Top-4);input.Selection.Select(before.ContentStart,paragraph.ContentEnd);Flush();var scrolling=Probe(true);
        caret=AdornerLayer.GetAdornerLayer(view)!.GetAdorners(view)!.Single(a=>a.GetType().FullName=="System.Windows.Documents.CaretElement");var text=before.ContentStart.GetCharacterRect(LogicalDirection.Forward);var outside=input.TransformToVisual(caret).Transform(new Point(text.Left+2,text.Top+text.Height/2));bool textRaw=Covers(VisualTreeHelper.GetDrawing(caret),outside);bool textKept=caret.Clip?.FillContains(outside)==true;
        check("scrolled padded mixed selection preserves adjoining ordinary text",textRaw&&textKept);File.WriteAllText(Path.Combine(evidence,"padding-scroll-probes.json"),JsonSerializer.Serialize(new{padded,scrolling,textRaw,textKept,outside=outside.ToString()},new JsonSerializerOptions{WriteIndented=true}));host.Window.ForceClose();
    }
    private static void Budgets(NativeHandoffInputHost.Origin origin,string root,string file,IDataObject foreign,Action<string,bool> check){
        var controller=new AppController(Path.Combine(root,"budget-state"));var board=controller.State.Boards.First();var card=new DesktopCard{Type="system.handoff",Columns=4,Rows=2};
        var entries=Enumerable.Range(0,512).Select(i=>new NativeHandoffStorage.Node("file",Path:file,Name:$"项目{i}.txt",Extension:"TXT",Bytes:16)).ToArray();card.Settings=NativeHandoffStorage.Write(card.Settings,entries[..1],controller.Root,card.Id);board.Cards=[card];board.Grid??=new();board.Grid.Placements[DesktopCards.Key(card)]=new(0,0,4,2);
        NativeHandoffInputHost? host=null;using var service=new NativeHandoffCards(controller,()=>{},null,(source,path)=>host=new(source,path,isolated:true));NativeHandoffHoverTests.Pump(service.Show(board.Id,card.Id,origin));host!.Window.Activate();var input=(RichTextBox)host.Root.Children[0];input.Focus();host.Window.UpdateLayout();
        // 512 long file references exceed the separate persisted 16KiB settings
        // limit. Exercise this as an existing unsaved editor draft, preserving
        // the original one-item settings; do not widen the storage format.
        var paragraph=new Paragraph{LineHeight=28,Margin=new(0)};foreach(var entry in entries)paragraph.Inlines.Add(new InlineUIContainer(new Border{Height=24,Width=80,Tag=NativeHandoffDocumentTags.Attachment(entry),Child=new TextBlock{Text=entry.Name}}));input.Document=new FlowDocument(paragraph){PagePadding=new(6),LineHeight=28};host.Window.UpdateLayout();
        var inline=input.Document.Blocks.OfType<Paragraph>().SelectMany(p=>p.Inlines.OfType<InlineUIContainer>()).First();var chip=(Border)inline.Child;input.Selection.Select(inline.ElementStart,inline.ElementEnd);host.Window.UpdateLayout();
        input.IsUndoEnabled=false;input.IsUndoEnabled=true;bool undo=input.CanUndo;long revision=controller.State.Revision;string saved=card.Settings.GetRawText();var before=NativeHandoffCards.ReadDocument(input.Document);DragEventArgs? result=null;
        DataObjectCopyingEventHandler attempt=(_,args)=>{if(!args.IsDragDrop)return;var ctor=typeof(DragEventArgs).GetConstructors(BindingFlags.Instance|BindingFlags.NonPublic).Single(c=>c.GetParameters().Length==5);var other=(DragEventArgs)ctor.Invoke([foreign,DragDropKeyStates.None,DragDropEffects.Copy|DragDropEffects.Move,input,new Point(input.ActualWidth-8,14)]);other.RoutedEvent=DragDrop.PreviewDropEvent;input.RaiseEvent(other);check("different editor source is rejected during a live local gesture",other.Handled&&other.Effects==DragDropEffects.None);result=(DragEventArgs)ctor.Invoke([args.DataObject,DragDropKeyStates.ControlKey,DragDropEffects.Copy|DragDropEffects.Move,input,new Point(input.ActualWidth-8,14)]);result.RoutedEvent=DragDrop.PreviewDropEvent;input.RaiseEvent(result);args.CancelCommand();};DataObject.AddCopyingHandler(input,attempt);
        NativeHandoffHoverTests.Move(host,chip,new(chip.ActualWidth/2,chip.ActualHeight/2));Button(host,true);NativeHandoffHoverTests.Move(host,input,new(input.ActualWidth-8,14));Button(host,false);DataObject.RemoveCopyingHandler(input,attempt);host.Window.UpdateLayout();
        check("actual Ctrl drag at 512 attachments refuses before mutation",result is{Handled:true,Effects:DragDropEffects.None}&&NativeHandoffCards.ReadDocument(input.Document).Select(n=>n.Name).SequenceEqual(before.Select(n=>n.Name)));
        check("rejected whole-document budget preserves undo and persisted source",input.CanUndo==undo&&controller.State.Revision==revision&&DesktopCards.Require(controller.State.Boards.Single(b=>b.Id==board.Id),card.Id).Settings.GetRawText()==saved);
        bool Refused(Action action){try{action();return false;}catch(LayoutEditException){return true;}}
        check("511-node copy reaches exact 512 boundary",!Refused(()=>NativeHandoffSelectionNodes.CheckBudget(entries[..511],entries[..1],false,0,0)));
        check("512-node move keeps exact boundary while copy rejects",!Refused(()=>NativeHandoffSelectionNodes.CheckBudget(entries,entries[..1],true,1,0))&&Refused(()=>NativeHandoffSelectionNodes.CheckBudget(entries,entries[..1],false,0,0)));
        var megabyte=new string('x',NativeHandoffStorage.TextLimit);var full=Enumerable.Repeat(new NativeHandoffStorage.Node("text",megabyte),8).ToArray();var extra=new[]{new NativeHandoffStorage.Node("text","a")};
        check("whole-document 8MiB copy rejects before changing any text nodes",Refused(()=>NativeHandoffSelectionNodes.CheckBudget(full,extra,false,0,0))&&full.Length==8&&full.All(n=>ReferenceEquals(n.Text,megabyte)));
        check("8MiB move remains valid without increasing bytes",!Refused(()=>NativeHandoffSelectionNodes.CheckBudget(full,extra,true,1,0)));
        host.Window.ForceClose();
    }
    [StructLayout(LayoutKind.Sequential)]private struct NativePoint{public int X,Y;}
    [DllImport("user32.dll")]private static extern bool ScreenToClient(IntPtr hwnd,ref NativePoint point);
    [DllImport("user32.dll")]private static extern IntPtr SetCapture(IntPtr hwnd);
    [DllImport("user32.dll")]private static extern IntPtr GetCapture();
    [DllImport("user32.dll")]private static extern bool ReleaseCapture();
    [DllImport("user32.dll",EntryPoint="SendMessageW")]private static extern IntPtr SendMessage(IntPtr hwnd,uint message,IntPtr w,IntPtr l);
    [DllImport("user32.dll")]private static extern bool GetKeyboardState(byte[] state);
    [DllImport("user32.dll")]private static extern bool SetKeyboardState(byte[] state);
    private static void Button(NativeHandoffInputHost host,bool down){
        var old=new byte[256];if(!GetKeyboardState(old))throw new InvalidOperationException("Owned thread key state unavailable.");if(down)priorButtons??=old;var next=(byte[])old.Clone();next[1]=down?(byte)0x80:(byte)0;if(!SetKeyboardState(next))throw new InvalidOperationException("Owned thread button state unavailable.");
        var input=(RichTextBox)host.Root.Children[0];var point=input.PointToScreen(Mouse.GetPosition(input));var at=new NativePoint{X=(int)point.X,Y=(int)point.Y};ScreenToClient(host.Handle,ref at);
        try{SendMessage(host.Handle,down?0x201u:0x202u,down?(IntPtr)1:IntPtr.Zero,(IntPtr)((at.Y&0xffff)<<16|(at.X&0xffff)));}finally{if(!down&&priorButtons is not null){SetKeyboardState(priorButtons);priorButtons=null;}}
    }
}
