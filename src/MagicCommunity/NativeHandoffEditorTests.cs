using System.IO;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Documents;
using System.Windows.Input;
using System.Windows.Markup;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using Node=MagicCommunity.NativeHandoffStorage.Node;

namespace MagicCommunity;

internal static class NativeHandoffEditorTests
{
    internal static void Run(string root,string id,Action<string,bool> check)
    {
        var original=JsonSerializer.SerializeToElement(new{t="file",future="retained"});
        var file=new Node("file",Path:Path.Combine(root,"fixture.png"),Name:"图片.png",Kind:"image",Original:original);
        bool rejected=false;
        try{XamlWriter.Save(new Border{Tag=file});}catch(InvalidOperationException){rejected=true;}
        check("old internal attachment tag reproduces the logged XAML failure",rejected);

        var encoder=new PngBitmapEncoder();encoder.Frames.Add(BitmapFrame.Create(BitmapSource.Create(2,2,96,96,PixelFormats.Bgra32,null,new byte[16],8)));
        using var png=new MemoryStream();encoder.Save(png);
        var pixels=new BitmapImage();pixels.BeginInit();pixels.StreamSource=new MemoryStream(png.ToArray(),false);pixels.CacheOption=BitmapCacheOption.OnLoad;pixels.DecodePixelWidth=128;pixels.EndInit();pixels.Freeze();
        var input=new RichTextBox{UndoLimit=20,AcceptsReturn=true};input.Resources["handoff-image"]=pixels;
        Inline Attachment(){var image=new Image{Width=64,Height=46};image.SetResourceReference(Image.SourceProperty,"handoff-image");return new InlineUIContainer(new Border{
            Tag=NativeHandoffDocumentTags.Attachment(file),ToolTip=file.Path,
            Child=new StackPanel{Children={image}},BorderThickness=new(1),CornerRadius=new(6)});}
        string attachmentXml=XamlWriter.Save(((InlineUIContainer)Attachment()).Child);
        check("attachment XAML retains its resource key and metadata",XamlReader.Parse(attachmentXml) is Border {Tag:string}&&attachmentXml.Contains("DynamicResource",StringComparison.Ordinal));
        var textOriginal=JsonSerializer.SerializeToElement(new{t="text",v="前文",future=42});
        var paragraph=new Paragraph();
        paragraph.Inlines.Add(new Run("前文"){Tag=NativeHandoffDocumentTags.Text(textOriginal)});
        paragraph.Inlines.Add(Attachment());paragraph.Inlines.Add(new Run("中间\n"));
        paragraph.Inlines.Add(Attachment());paragraph.Inlines.Add(new Run("末尾"));
        input.Document=new FlowDocument(paragraph);
        var imageKeys=new Dictionary<string,string>{{file.Path,"handoff-image"}};
        input.TextChanged+=(_,e)=>{if(e.UndoAction is UndoAction.Undo or UndoAction.Redo)NativeHandoffDocumentTags.RestoreImageBindings(input.Document,imageKeys);};
        input.ApplyTemplate();input.Measure(new Size(480,320));input.Arrange(new Rect(0,0,480,320));input.UpdateLayout();
        string Snapshot()=>JsonSerializer.Serialize(NativeHandoffCards.ReadDocument(input.Document));
        string before=Snapshot();input.SelectAll();

        // Exercise the real Cut/Copy serialization but cancel before publishing
        // to the system clipboard. The deletion/undo half is checked below.
        int prepared=0;bool copyFormats=false;
        DataObject.AddCopyingHandler(input,(_,e)=>{e.CancelCommand();prepared++;copyFormats=e.DataObject.GetDataPresent(DataFormats.UnicodeText);});
        input.Copy();input.Cut();
        check("copy and cut prepare mixed content without writing clipboard",prepared==2&&copyFormats&&before==Snapshot());

        using(var serialized=new MemoryStream()){
            new TextRange(input.Document.ContentStart,input.Document.ContentEnd).Save(serialized,DataFormats.XamlPackage,true);
            check("mixed content can be serialized for WPF clipboard formats",serialized.Length>0);
        }
        for(int attempt=0;attempt<3;attempt++){
            input.SelectAll();input.Selection.Text="";
            check("cut deletion removes the whole mixed selection "+attempt,NativeHandoffCards.ReadDocument(input.Document).Length==0);
            input.Undo();if(before!=Snapshot())File.WriteAllText(Path.Combine(root,"undo-mismatch.json"),JsonSerializer.Serialize(new{before,after=Snapshot()}));
            check("undo restores text attachment order and metadata "+attempt,before==Snapshot());
            input.Redo();check("redo removes the mixed selection "+attempt,NativeHandoffCards.ReadDocument(input.Document).Length==0);
            input.Undo();check("second undo restores full mixed selection "+attempt,before==Snapshot());
        }
        var restored=(Paragraph)input.Document.Blocks.FirstBlock!;
        var one=restored.Inlines.OfType<InlineUIContainer>().First();input.Selection.Select(one.ElementStart,one.ElementEnd);
        EditingCommands.Backspace.Execute(null,input);
        check("backspace deletes one attachment with undo enabled",NativeHandoffCards.ReadDocument(input.Document).Count(n=>n.Type=="file")==1);
        input.Undo();check("backspace undo retains both attachment references",before==Snapshot());
        input.SelectAll();input.Selection.Text="替换后的文字";
        check("replace mixed selection remains editable",NativeHandoffCards.ReadDocument(input.Document).All(n=>n.Type=="text"));
        input.Undo();check("replace undo retains attachment and text extension fields",before==Snapshot());
        Image[] RestoredImages()=>input.Document.Blocks.OfType<Paragraph>().SelectMany(p=>p.Inlines.OfType<InlineUIContainer>()).SelectMany(i=>((Panel)((Border)i.Child).Child).Children.OfType<Image>()).ToArray();
        input.UpdateLayout();System.Windows.Threading.Dispatcher.CurrentDispatcher.Invoke(()=>{},System.Windows.Threading.DispatcherPriority.ContextIdle);
        check("undo restores both thumbnail resource bindings",RestoredImages().Length==2&&RestoredImages().All(i=>ReferenceEquals(i.Source,pixels)));
        input.Resources["handoff-image"]=null;
        check("restored thumbnail bindings follow resource refresh",RestoredImages().All(i=>i.Source is null));
        input.Resources["handoff-image"]=pixels;
        check("restored thumbnails can resolve after a cache miss",RestoredImages().All(i=>ReferenceEquals(i.Source,pixels)));

        var empty=JsonSerializer.SerializeToElement(new{});
        var saved=NativeHandoffStorage.Write(empty,NativeHandoffCards.ReadDocument(input.Document),root,id);
        var nodes=NativeHandoffStorage.Read(saved,root,id).Nodes;
        check("save after undo retains attachment metadata",nodes.Count(n=>n.Type=="file")==2&&nodes.First(n=>n.Type=="file").Original?.GetProperty("future").GetString()=="retained");
        check("save after undo retains text metadata",nodes[0].Original?.GetProperty("future").GetInt32()==42);
        input.Measure(new Size(480,320));input.Arrange(new Rect(0,0,480,320));input.UpdateLayout();
        check("layout remains usable after repeated edit undo cycles",input.DesiredSize.Height>0);
    }
}
