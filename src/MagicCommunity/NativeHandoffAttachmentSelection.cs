using System.Windows;
using System.Windows.Controls;
using System.Windows.Documents;
using System.Windows.Media;
using System.Windows.Threading;

namespace MagicCommunity;

// WPF paints an InlineUIContainer's selection as a rectangular text cell in
// CaretElement, outside the child's own clip. Exclude only selected attachment
// cells from that drawing. Text, caret, commands and document nodes stay owned
// by RichTextBox; no runtime decoration is serialized into its undo document.
internal sealed class NativeHandoffAttachmentSelection : IDisposable
{
    private readonly RichTextBox input;
    private readonly List<InlineUIContainer> attachments=[];
    private Adorner? renderer;private Geometry? original,applied;
    private Rect[] cells=[];private Rect viewport;private bool queued,disposed,tracking,baseDirty,indexDirty=true;
    internal NativeHandoffAttachmentSelection(RichTextBox input){
        this.input=input;input.TextChanged+=Changed;input.SelectionChanged+=Selected;
        input.Loaded+=Loaded;input.SizeChanged+=Resized;input.IsKeyboardFocusWithinChanged+=Focused;
        input.AddHandler(ScrollViewer.ScrollChangedEvent,new ScrollChangedEventHandler(Scrolled),true);
        Reindex();Queue();
    }
    private void Reindex(){
        attachments.Clear();
        IEnumerable<InlineUIContainer> Inlines(InlineCollection values){foreach(var inline in values)if(inline is InlineUIContainer attachment)yield return attachment;else if(inline is Span span)foreach(var nested in Inlines(span.Inlines))yield return nested;}
        foreach(var paragraph in input.Document.Blocks.OfType<Paragraph>())foreach(var inline in Inlines(paragraph.Inlines))
            if(attachments.Count<512&&inline.Child is Border{Tag:string})attachments.Add(inline);
    }
    private void Changed(object sender,TextChangedEventArgs e){indexDirty=true;Queue();}
    private void Selected(object sender,RoutedEventArgs e){indexDirty=true;Queue();}
    private void Loaded(object sender,RoutedEventArgs e){indexDirty=true;Queue();}
    private void Resized(object sender,SizeChangedEventArgs e)=>Queue();
    private void Focused(object sender,DependencyPropertyChangedEventArgs e)=>Queue();
    private void Scrolled(object sender,ScrollChangedEventArgs e)=>Queue();
    private void Layout(object? sender,EventArgs e)=>Queue();
    private void Track(bool value){if(tracking==value)return;tracking=value;if(value)input.LayoutUpdated+=Layout;else input.LayoutUpdated-=Layout;}
    private void Queue(){if(disposed||queued)return;queued=true;input.Dispatcher.BeginInvoke(DispatcherPriority.Loaded,new Action(()=>{queued=false;if(!disposed)Update();}));}
    private void BaseChanged(object? sender,EventArgs e){baseDirty=true;Queue();}
    private void Restore(){if(original is not null&&!original.IsFrozen)original.Changed-=BaseChanged;if(renderer is not null&&ReferenceEquals(renderer.Clip,applied))renderer.SetCurrentValue(UIElement.ClipProperty,original);renderer=null;original=applied=null;cells=[];viewport=Rect.Empty;baseDirty=false;}
    private void Update(){
        // Undo/rehydration can restore a standard Border's serialized Tag after
        // TextChanged. Read the settled document in the queued layout phase.
        if(indexDirty){Reindex();indexDirty=false;}
        if(input.Selection.IsEmpty||!input.IsVisible){Track(false);Restore();return;}
        var scroll=input.Template.FindName("PART_ContentHost",input) as ScrollViewer;
        if(scroll?.Content is not UIElement view){Track(false);Restore();return;}
        var selected=attachments.Where(inline=>input.Selection.Start.CompareTo(inline.ContentEnd)<0&&input.Selection.End.CompareTo(inline.ContentStart)>0).ToArray();
        Track(selected.Length>0);if(selected.Length==0){Restore();return;}
        // The pinned WPF renderer exposes this as an Adorner. Do not clip other
        // adorners (spelling, validation, drag feedback) or a different editor.
        var next=AdornerLayer.GetAdornerLayer(view)?.GetAdorners(view)?.FirstOrDefault(a=>a.GetType().FullName=="System.Windows.Documents.CaretElement");
        if(next is null){Restore();return;}
        var toSelection=input.TransformToVisual(next);var visible=toSelection.TransformBounds(new Rect(input.RenderSize));var rectangles=new List<Rect>();
        foreach(var inline in selected){
            // GetCharacterRect returns RichTextBox coordinates, while the
            // selection adorner uses its scrolled render scope. Transform the
            // entire line cell, including input padding and line leading.
            var start=inline.ContentStart.GetCharacterRect(LogicalDirection.Forward);var end=inline.ContentEnd.GetCharacterRect(LogicalDirection.Backward);
            if(start.IsEmpty||end.IsEmpty)continue;
            var cell=toSelection.TransformBounds(new Rect(new Point(Math.Min(start.Left,end.Left),Math.Min(start.Top,end.Top)),new Point(Math.Max(start.Right,end.Right),Math.Max(start.Bottom,end.Bottom))));
            if(cell.Width>0&&cell.Height>0&&cell.IntersectsWith(visible))rectangles.Add(cell);
        }
        if(rectangles.Count==0){Restore();return;}
        if(!baseDirty&&ReferenceEquals(renderer,next)&&viewport==visible&&cells.SequenceEqual(rectangles)&&ReferenceEquals(next.Clip,applied))return;
        if(!ReferenceEquals(renderer,next)||!ReferenceEquals(next.Clip,applied)){Restore();renderer=next;original=next.Clip;if(original is not null&&!original.IsFrozen)original.Changed+=BaseChanged;}
        var excluded=new GeometryGroup{FillRule=FillRule.Nonzero};foreach(var cell in rectangles)excluded.Children.Add(new RectangleGeometry(cell));excluded.Freeze();
        Geometry basis=original?.CloneCurrentValue()??new RectangleGeometry(visible);var clip=new CombinedGeometry(GeometryCombineMode.Exclude,basis,excluded);clip.Freeze();
        cells=rectangles.ToArray();viewport=visible;baseDirty=false;applied=clip;next.SetCurrentValue(UIElement.ClipProperty,clip);
    }
    public void Dispose(){if(disposed)return;disposed=true;Track(false);Restore();attachments.Clear();input.TextChanged-=Changed;input.SelectionChanged-=Selected;input.Loaded-=Loaded;input.SizeChanged-=Resized;input.IsKeyboardFocusWithinChanged-=Focused;input.RemoveHandler(ScrollViewer.ScrollChangedEvent,new ScrollChangedEventHandler(Scrolled));}
}
