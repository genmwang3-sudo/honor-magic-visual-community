using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Documents;
using Node=MagicCommunity.NativeHandoffStorage.Node;

namespace MagicCommunity;

// WPF serializes inline UI elements for Copy/Cut and the delete undo unit.
// Only strings belong in Tag: internal records and JsonElement cannot survive
// that XAML round trip. The persisted handoff format is unchanged.
internal static class NativeHandoffDocumentTags
{
    internal static string Attachment(Node node)=>JsonSerializer.Serialize(node);
    internal static Node ReadAttachment(object? tag)
    {
        if(tag is string json&&JsonSerializer.Deserialize<Node>(json) is {Type:"file"} node)return node;
        throw new LayoutEditException("附件信息无法识别，原内容尚未保存。");
    }
    internal static string? Text(JsonElement? original)=>original?.GetRawText();
    internal static JsonElement? ReadText(object? tag)=>tag is string json?JsonSerializer.Deserialize<JsonElement>(json):null;
    internal static void RestoreImageBindings(FlowDocument document,IReadOnlyDictionary<string,string> keys)
    {
        void Inlines(InlineCollection inlines){foreach(var inline in inlines){
            if(inline is Span span)Inlines(span.Inlines);
            else if(inline is InlineUIContainer {Child:Border border}){
                var node=ReadAttachment(border.Tag);if(node.Kind!="image"||!keys.TryGetValue(node.Path,out string? key))continue;
                // WPF's restrictive undo reader drops resource expressions.
                // Rebind only our known image child; this does not edit the text
                // tree or add an undo unit, and never parses outside XAML.
                if(border.Child is Panel panel)foreach(var image in panel.Children.OfType<Image>())image.SetResourceReference(Image.SourceProperty,key);
            }
        }}
        foreach(var paragraph in document.Blocks.OfType<Paragraph>())Inlines(paragraph.Inlines);
    }
}
