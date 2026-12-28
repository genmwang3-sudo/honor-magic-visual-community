using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Threading;
using Node=MagicCommunity.NativeHandoffStorage.Node;

namespace MagicCommunity;

// A single shared hover surface outside the FlowDocument. Runtime popup/image
// objects must never be serialized into the RichTextBox undo/clipboard XAML.
internal sealed class NativeHandoffAttachmentPreview : IDisposable
{
    private readonly NativeHandoffEditorWindow owner;private readonly RichTextBox input;private readonly NativeHandoffAttachmentCache cache;
    private readonly Popup popup=new(){AllowsTransparency=true,StaysOpen=true,Focusable=false,Placement=PlacementMode.Bottom,VerticalOffset=6,PopupAnimation=PopupAnimation.Fade};
    private readonly NativeContourBorder frame=new(){CornerRadius=new(NativeWpfTheme.PanelRadius),BorderThickness=new(1),Padding=new(12),IsHitTestVisible=false};
    private readonly TextBlock name=new(){MaxWidth=320,TextWrapping=TextWrapping.Wrap,FontWeight=FontWeights.SemiBold};
    private readonly TextBlock size=new(){Margin=new(0,4,0,0),MaxWidth=320,TextWrapping=TextWrapping.Wrap};private readonly Image image=new(){MaxWidth=320,MaxHeight=220,Stretch=Stretch.Uniform,Margin=new(0,10,0,0)};
    private readonly DispatcherTimer delay=new(){Interval=TimeSpan.FromMilliseconds(400)};private CancellationTokenSource? request;private Border? target;private Node? node;private bool disposed;
    internal NativeHandoffAttachmentPreview(NativeHandoffEditorWindow owner,RichTextBox input,NativeHandoffAttachmentCache cache){
        this.owner=owner;this.input=input;this.cache=cache;NativeContinuousCorners.Inherit(frame,owner);var content=new StackPanel();content.Children.Add(name);content.Children.Add(size);content.Children.Add(image);frame.Child=content;popup.Child=frame;
        input.AddHandler(Mouse.PreviewMouseMoveEvent,new MouseEventHandler(Move),true);input.MouseLeave+=Leave;input.TextChanged+=Changed;owner.Deactivated+=Inactive;owner.StateChanged+=State;owner.IsVisibleChanged+=Visible;owner.PaletteChanged+=Theme;delay.Tick+=Tick;Theme(new NativeWpfTheme());
    }
    private void Theme(NativeWpfTheme theme){frame.Background=theme.Surface;frame.BorderBrush=theme.Divider;name.Foreground=theme.Ink;size.Foreground=theme.Muted;name.FontFamily=size.FontFamily=CommunityFont.Family;name.FontSize=12;size.FontSize=11;}
    private void Move(object sender,MouseEventArgs args){
        Border? Find(DependencyObject? at){for(;at is not null&&at!=input;at=at is Visual?VisualTreeHelper.GetParent(at):(at as FrameworkContentElement)?.Parent??LogicalTreeHelper.GetParent(at))if(at is Border border&&border.IsEnabled&&border.Tag is string){try{if(NativeHandoffDocumentTags.ReadAttachment(border.Tag).Type=="file")return border;}catch(System.Text.Json.JsonException){}catch(LayoutEditException){}}return null;}
        var found=Find(args.OriginalSource as DependencyObject)??Find(input.InputHitTest(args.GetPosition(input)) as DependencyObject);
        if(ReferenceEquals(found,target))return;Hide(false);target=found;if(found is null)return;node=NativeHandoffDocumentTags.ReadAttachment(found.Tag);delay.Start();
    }
    private async void Tick(object? sender,EventArgs args){delay.Stop();if(disposed||target is null||node is null||!owner.IsVisible)return;await Show(target,node);}
    internal async Task Show(Border anchor,Node attachment){
        request?.Cancel();request?.Dispose();request=new();request.CancelAfter(NativeHandoffPreviewRead.BudgetMilliseconds);var offered=request;var token=offered.Token;target=anchor;name.Text=NativeHandoffAttachmentCache.Name(attachment);size.Text=NativeHandoffAttachmentCache.Size(attachment.Bytes);image.Source=null;image.Visibility=Visibility.Collapsed;popup.PlacementTarget=anchor;popup.IsOpen=true;
        try{var preview=await cache.ReadWhenReady(attachment,token);if(disposed||token.IsCancellationRequested||!ReferenceEquals(target,anchor)||preview is null)return;name.Text=preview.Name;size.Text=NativeHandoffAttachmentCache.Size(preview.Bytes)+(preview.Detail.Length>0?" · "+preview.Detail:"");image.Source=preview.Image;image.Visibility=preview.Image is null?Visibility.Collapsed:Visibility.Visible;}
        catch(OperationCanceledException){}
        catch(Exception error)when(error is not OutOfMemoryException){if(!disposed&&!token.IsCancellationRequested&&ReferenceEquals(target,anchor)){image.Source=null;image.Visibility=Visibility.Collapsed;size.Text=NativeHandoffAttachmentCache.Size(attachment.Bytes)+" · 无法读取预览";}}
        finally{if(ReferenceEquals(request,offered))offered.CancelAfter(Timeout.Infinite);}
    }
    internal bool Open=>popup.IsOpen;
    internal string Caption=>name.Text;
    internal string SizeCaption=>size.Text;
    internal FrameworkElement Surface=>frame;
    internal bool HasImage=>image.Source is not null;
    internal void Hide(bool release){delay.Stop();request?.Cancel();request?.Dispose();request=null;popup.IsOpen=false;image.Source=null;target=null;node=null;if(release)cache.Clear();}
    private void Leave(object sender,MouseEventArgs args)=>Hide(false);
    private void Changed(object sender,TextChangedEventArgs args){if(target is not null&&(!input.IsAncestorOf(target)||target.Tag is not string tag||node is null||tag!=NativeHandoffDocumentTags.Attachment(node)))Hide(false);}
    private void Inactive(object? sender,EventArgs args)=>Hide(true);
    private void State(object? sender,EventArgs args){if(owner.WindowState==WindowState.Minimized)Hide(true);}
    private void Visible(object sender,DependencyPropertyChangedEventArgs args){if(!owner.IsVisible)Hide(true);}
    public void Dispose(){if(disposed)return;disposed=true;Hide(true);System.Windows.Data.BindingOperations.ClearBinding(frame,NativeContinuousCorners.SmoothingProperty);input.RemoveHandler(Mouse.PreviewMouseMoveEvent,new MouseEventHandler(Move));input.MouseLeave-=Leave;input.TextChanged-=Changed;owner.Deactivated-=Inactive;owner.StateChanged-=State;owner.IsVisibleChanged-=Visible;owner.PaletteChanged-=Theme;delay.Tick-=Tick;popup.Child=null;}
}
