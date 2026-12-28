using System.IO;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Documents;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using Node=MagicCommunity.NativeHandoffStorage.Node;

namespace MagicCommunity;
internal static class NativeHandoffAttachmentTests
{
    internal static void Run(string fixture,Action<string,bool> check){
        NativeHandoffParagraphTests.RequireInactiveDesktop();string root=Path.Combine(fixture,"attachment-owned");Directory.CreateDirectory(root);
        string picture=Path.Combine(root,"图片预览.png"),file=Path.Combine(root,"文件名称.txt");File.WriteAllText(file,"original bytes");
        var pixels=new byte[512*512*4];for(int i=0;i<pixels.Length;i+=4){pixels[i]=80;pixels[i+1]=140;pixels[i+2]=210;pixels[i+3]=255;}
        var bitmap=BitmapSource.Create(512,512,96,96,PixelFormats.Bgra32,null,pixels,512*4);bitmap.Freeze();var encoder=new PngBitmapEncoder();encoder.Frames.Add(BitmapFrame.Create(bitmap));using(var output=File.Create(picture))encoder.Save(output);
        byte[] originalImage=File.ReadAllBytes(picture),originalFile=File.ReadAllBytes(file);
        var controller=new AppController(Path.Combine(root,"state"));var board=controller.State.Boards.First();var card=new DesktopCard{Type="system.handoff",Columns=4,Rows=2};
        Node[] nodes=[new("file",Path:picture,Name:"图片预览.png",Extension:"PNG",Kind:"image",Bytes:originalImage.Length),new("text"," 与 "),new("file",Path:file,Name:"文件名称.txt",Extension:"TXT",Bytes:originalFile.Length)];
        card.Settings=NativeHandoffStorage.Write(card.Settings,nodes,controller.Store.DirectoryPath,card.Id);board.Cards=[card];board.Grid??=new();board.Grid.Placements[DesktopCards.Key(card)]=new(0,0,4,2);
        using var origin=new HwndSource(new HwndSourceParameters("Owned attachment origin",800,600){WindowStyle=unchecked((int)0x80000000),PositionX=-30000,PositionY=-30000});NativeHandoffInputHost? host=null;int legacyIcons=0;
        using var service=new NativeHandoffCards(controller,()=>{},_=>{legacyIcons++;return null;},(source,path)=>host=new(source,path,isolated:true));
        var prior=SynchronizationContext.Current;SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext());
        void Pump(Task task){while(!task.IsCompleted){var next=new DispatcherFrame();Dispatcher.CurrentDispatcher.BeginInvoke(DispatcherPriority.Background,()=>next.Continue=false);Dispatcher.PushFrame(next);}task.GetAwaiter().GetResult();}
        T Read<T>(Task<T> task){Pump(task);return task.Result;}
        try{
            Pump(service.Show(board.Id,card.Id,new(origin.Handle)));host!.Window.UpdateLayout();var input=(RichTextBox)host.Root.Children[0];
            Border[] Chips()=>input.Document.Blocks.OfType<Paragraph>().SelectMany(p=>p.Inlines.OfType<InlineUIContainer>()).Select(p=>(Border)p.Child).ToArray();
            string Label(Border chip)=>string.Concat(((Panel)chip.Child).Children.OfType<TextBlock>().Select(t=>t.Text));
            check("both image and file chips contain their full name and suffix",Chips().Select(Label).SequenceEqual(["图片预览.png","文件名称.txt"]));
            check("runtime hover objects and images stay outside document undo XAML",Chips().All(b=>b.ToolTip is null&&b.Child is Panel panel&&!panel.Children.OfType<Image>().Any()));
            _=service.Projection([card]);service.RefreshImages();check("opening and icon refresh do not decode inline attachment images",legacyIcons==0&&service.AttachmentCache.Metrics.Entries==0);
            var native=Read(service.AttachmentCache.ReadWhenReady(nodes[0],CancellationToken.None,nativeOnly:true));
            check("native-only hover keeps the encoded thumbnail without an editor surface",
                native is {Image:null,NativeImage.Length:>0}&&service.AttachmentCache.Metrics.Bytes==native.NativeImage.Length*2);
            check("repeated native hover reuses the thumbnail",
                ReferenceEquals(native,Read(service.AttachmentCache.ReadWhenReady(nodes[0],CancellationToken.None,nativeOnly:true))));
            var hover=service.AttachmentPreview!;Pump(hover.Show(Chips()[0],nodes[0]));hover.Surface.UpdateLayout();
            File.WriteAllText(Path.Combine(fixture,"hover-initial.json"),JsonSerializer.Serialize(new{hover.Open,hover.Caption,hover.SizeCaption,hover.HasImage,metrics=service.AttachmentCache.Metrics.ToString(),service.AttachmentCache.LastFailure}));
            check("image hover includes name size and image",hover.Open&&hover.Caption=="图片预览.png"&&hover.SizeCaption.Contains("KB")&&hover.HasImage);
            foreach(int dpi in new[]{96,192}){int width=Math.Max(1,(int)Math.Ceiling(hover.Surface.ActualWidth*dpi/96)),height=Math.Max(1,(int)Math.Ceiling(hover.Surface.ActualHeight*dpi/96));var render=new RenderTargetBitmap(width,height,dpi,dpi,PixelFormats.Pbgra32);render.Render(hover.Surface);var png=new PngBitmapEncoder();png.Frames.Add(BitmapFrame.Create(render));using var stream=File.Create(Path.Combine(fixture,$"attachment-hover-{dpi}.png"));png.Save(stream);}
            var cached=Read(service.AttachmentCache.Read(nodes[0],CancellationToken.None));check("hover image is frozen and native thumbnail is bounded",cached?.Image?.IsFrozen==true&&cached.Image.PixelWidth<=512&&cached.Image.PixelHeight<=512&&cached.NativeImage.Length is >0 and <=22000);
            check("editor upgrades the entry without changing the native thumbnail",
                cached?.Image?.PixelWidth==512&&native?.NativeImage==cached.NativeImage&&
                ReferenceEquals(cached,Read(service.AttachmentCache.ReadWhenReady(nodes[0],CancellationToken.None,nativeOnly:true))));
            Pump(hover.Show(Chips()[1],nodes[2]));check("file hover includes name and byte size without image",hover.Caption=="文件名称.txt"&&hover.SizeCaption.Contains("B")&&!hover.HasImage);
            hover.Hide(false);host.Window.Activate();input.Focus();input.SelectAll();EditingCommands.Delete.Execute(null,input);input.Undo();host.Window.UpdateLayout();
            check("real rich text undo restores named vector attachment chips",Chips().Length==2&&Chips().Select(Label).SequenceEqual(["图片预览.png","文件名称.txt"]));
            check("restored document chips retain the common curve and input mask",Chips().All(chip=>chip.Clip is not null&&!chip.Clip.FillContains(new Point(.05,.05))&&chip.Clip.FillContains(new Point(chip.ActualWidth/2,chip.ActualHeight/2))&&chip.InputHitTest(new Point(.05,.05)) is null));
            NativeContinuousCorners.SetSmoothing(input,1);host.Window.UpdateLayout();
            check("undo-restored standard document borders follow runtime smoothing",Chips().All(chip=>ReferenceEquals(chip.Clip,NativeContinuousCorners.Path(chip.RenderSize,new(6),1))));
            long peak=0;
            for(int i=0;i<12;i++){string next=Path.Combine(root,$"cache-{i}.png");File.WriteAllBytes(next,originalImage);_=Read(service.AttachmentCache.Read(nodes[0] with{Path=next,Name=Path.GetFileName(next)},CancellationToken.None));var metrics=service.AttachmentCache.Metrics;peak=Math.Max(peak,metrics.Bytes);check("preview LRU stays within entry and byte bounds "+i,metrics.Entries<=8&&metrics.Bytes<=4*1024*1024&&metrics.Active<=1&&metrics.Waiters<=2);}
            // Hold only this cache's publication lock so its real decoder cannot
            // finish. Cancellation must not free the worker slot prematurely.
            var cacheGate=typeof(NativeHandoffAttachmentCache).GetField("gate",System.Reflection.BindingFlags.Instance|System.Reflection.BindingFlags.NonPublic)!.GetValue(service.AttachmentCache)!;
            using(var cancel=new CancellationTokenSource()){
                Task<NativeHandoffAttachmentCache.Preview?>[] queued;
                lock(cacheGate){
                    queued=Enumerable.Range(0,4).Select(_=>service.AttachmentCache.Read(nodes[0],cancel.Token)).ToArray();
                    check("decoder accepts one active request and at most two waiting requests",service.AttachmentCache.Metrics is{Active:1,Waiters:2}&&queued[3].IsCompletedSuccessfully&&queued[3].Result is null);
                    cancel.Cancel();service.AttachmentCache.Clear();
                    check("cancelling callers cannot release a still running decoder",service.AttachmentCache.Metrics.Active==1&&service.AttachmentCache.Metrics.Entries==0);
                }
                try{Pump(Task.WhenAll(queued));}catch(OperationCanceledException){}
                var until=DateTime.UtcNow.AddSeconds(3);while(service.AttachmentCache.Metrics is{Active:>0}or{Waiters:>0}&&DateTime.UtcNow<until)Pump(Task.Delay(5));
                check("late cancelled workers drain without repopulating the cleared cache",service.AttachmentCache.Metrics is{Entries:0,Bytes:0,Active:0,Waiters:0});
                check("decoder remains available after cancellation and clear",Read(service.AttachmentCache.Read(nodes[0],CancellationToken.None))?.Image is not null);
            }
            string badZip=Path.Combine(root,"损坏目录.zip"),badImage=Path.Combine(root,"损坏图片.png");
            var damaged=new byte[22];BitConverter.GetBytes(0x06054b50u).CopyTo(damaged,0);BitConverter.GetBytes((ushort)1).CopyTo(damaged,8);BitConverter.GetBytes((ushort)1).CopyTo(damaged,10);BitConverter.GetBytes(10u).CopyTo(damaged,12);File.WriteAllBytes(badZip,damaged);File.WriteAllText(badImage,"not a picture");
            foreach(var broken in new[]{nodes[2] with{Path=badZip,Name=Path.GetFileName(badZip),Extension="ZIP"},nodes[0] with{Path=badImage,Name=Path.GetFileName(badImage)}}){
                Pump(hover.Show(Chips()[0],broken));check("corrupt attachment falls back to visible name and size "+broken.Extension,hover.Open&&hover.Caption==broken.Name&&hover.SizeCaption.Contains("B")&&!hover.HasImage&&hover.SizeCaption.Contains("无法读取预览"));
                var fallback=Read(service.AttachmentCache.Read(broken,CancellationToken.None));check("corrupt attachment remains present without a decoded image "+broken.Extension,fallback is{Present:true,Image:null}&&fallback.Name==broken.Name);
            }
            host.Window.Hide();check("hiding clears preview image and all decoded cache entries",!hover.Open&&!hover.HasImage&&service.AttachmentCache.Metrics.Entries==0&&service.AttachmentCache.Metrics.Bytes==0);
            check("preview never moves edits or deletes source attachments",File.ReadAllBytes(picture).SequenceEqual(originalImage)&&File.ReadAllBytes(file).SequenceEqual(originalFile));
            File.WriteAllText(Path.Combine(fixture,"attachment-cache-metrics.json"),JsonSerializer.Serialize(new{maximumEntries=8,maximumBytes=4*1024*1024,decodeSide=512,concurrentWorkers=1,maximumWaitingRequests=2,measuredPeakBytes=peak,legacyInlineIconRequests=legacyIcons},new JsonSerializerOptions{WriteIndented=true}));
            check("attachment test closes its independent editor",host.TryClose());
        }finally{SynchronizationContext.SetSynchronizationContext(prior);}
    }
}
