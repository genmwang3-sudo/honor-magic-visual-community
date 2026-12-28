using System.Text;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Documents;
using Node=MagicCommunity.NativeHandoffStorage.Node;

namespace MagicCommunity;

// Snapshot just the selected text runs and attachment references. WPF's Xaml
// drag serializer represents arbitrary inline UI as spaces. No Xaml is loaded,
// no file is read/copied here, and no decoded image enters a drag payload.
internal static class NativeHandoffSelectionNodes
{
    internal static Node[] Read(TextRange selection){
        var result=new List<Node>();int bytes=0;var cursor=selection.Start;
        void Add(Node node){if(result.Count>=512)throw new LayoutEditException("交接条目最多 512 项。");if(node.Type=="text"){bytes+=Encoding.UTF8.GetByteCount(node.Text);if(bytes>NativeHandoffStorage.CopyTextLimit)throw new LayoutEditException("编辑文字最多 8 MiB。");}result.Add(node);}
        while(cursor.CompareTo(selection.End)<0){
            switch(cursor.GetPointerContext(LogicalDirection.Forward)){
                case TextPointerContext.Text:
                    int count=Math.Min(cursor.GetTextRunLength(LogicalDirection.Forward),cursor.GetOffsetToPosition(selection.End));var end=cursor.GetPositionAtOffset(count)!;string text=new TextRange(cursor,end).Text;if(text.Length>0)Add(new("text",text,Chars:text.Length,Original:cursor.Parent is Run run?NativeHandoffDocumentTags.ReadText(run.Tag):null));cursor=end;continue;
                case TextPointerContext.EmbeddedElement:
                    if(cursor.GetAdjacentElement(LogicalDirection.Forward) is FrameworkElement{Tag:string tag})Add(NativeHandoffDocumentTags.ReadAttachment(tag));break;
                case TextPointerContext.ElementStart:
                    if(cursor.GetAdjacentElement(LogicalDirection.Forward) is LineBreak)Add(new("text","\n"));break;
                case TextPointerContext.ElementEnd:
                    if(cursor.Parent is Paragraph)Add(new("text","\n"));break;
            }
            var next=cursor.GetNextContextPosition(LogicalDirection.Forward);if(next is null)break;cursor=next;
        }
        return result.ToArray();
    }
    internal static void CheckBudget(IReadOnlyList<Node> document,IReadOnlyList<Node> entries,bool move,int removed,int split){
        if(document.Count-(move?removed:0)+entries.Count+split>512)throw new LayoutEditException("交接条目最多 512 项，原内容保留。");
        long total=0;foreach(var node in document)if(node.Type=="text"){int size=Encoding.UTF8.GetByteCount(node.Text);if(size>NativeHandoffStorage.TextLimit)throw new LayoutEditException("这段超过 1 MiB，原内容保留。");total+=size;}
        if(!move)foreach(var node in entries)if(node.Type=="text")total+=Encoding.UTF8.GetByteCount(node.Text);
        if(total>NativeHandoffStorage.CopyTextLimit)throw new LayoutEditException("编辑文字最多 8 MiB，原内容保留。");
    }
    internal static void Validate(FlowDocument document,TextRange source,IReadOnlyList<Node> entries,bool move,TextPointer target){
        int removed=0;
        bool Covered(TextElement element)=>source.Start.CompareTo(element.ContentStart)<=0&&source.End.CompareTo(element.ContentEnd)>=0;
        void Count(InlineCollection inlines){foreach(Inline inline in inlines){if(inline is Span span)Count(span.Inlines);else if(inline is Run run){if(run.Text.Length>0&&Covered(run))removed++;}else if(source.Start.CompareTo(inline.ElementStart)<=0&&source.End.CompareTo(inline.ElementEnd)>=0)removed++;}}
        bool first=true;foreach(var block in document.Blocks){if(block is Paragraph paragraph){Count(paragraph.Inlines);if(!first&&source.Start.CompareTo(paragraph.ElementStart)<=0&&source.End.CompareTo(paragraph.ContentStart)>=0)removed++;}first=false;}
        int split=target.Parent is Run runAt&&target.CompareTo(runAt.ContentStart)>0&&target.CompareTo(runAt.ContentEnd)<0?1:0;
        CheckBudget(NativeHandoffCards.ReadDocument(document),entries,move,removed,split);
    }
}
