using Microsoft.Win32;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Automation;
using System.Windows.Input;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

namespace MagicCommunity;

internal sealed class NativeSnipSession : INativeSnipSession
{
    internal NativeSnipFrame Frame {get;}
    internal NativeSnipDocument Document {get;}
    internal NativeSnipRenderCache Cache {get;}=new();
    internal SnipPoint Pointer {get;private set;}
    internal bool Busy {get;private set;}
    internal bool Editing {get;private set;}=true;
    internal bool Closed=>disposed;
    internal string Status {get;private set;}="拖动选择区域；C 复制色号；Esc 取消";
    private readonly Action editingDone,empty;
    private readonly Func<DataObject,Func<bool>,CancellationToken,Task> publish;
    private readonly CancellationToken cancellation;
    private readonly Func<Window,string?> chooseSave;
    private readonly Action<string,string>? notice;
    private readonly Action<NativeCaptureNotices.Capture>? saved;
    private ComboBox? stroke;
    private uint? sampleColor;
    private CancellationTokenSource? outputStop;
    private readonly NativeWpfTheme theme;
    private readonly List<NativeSnipOverlay> overlays=[];
    private readonly List<NativeSnipSticker> stickers=[];
    private Window? tools;
    private TextBlock? statusLabel;
    private TextBox? text;
    private CheckBox? roundInput,shadowInput;
    private TextBox? watermarkInput;
    private bool syncingOptions;
    private NativeSnipCanvas? textCanvas;
    private SnipPoint textAt;
    private BitmapSource? export;
    private long exportRevision=-1;
    private bool disposed,ending,emptySent,focusCheckQueued,dialogOpen;
    private readonly Dictionary<SnipTool,Button> toolButtons=[];
    private readonly Dictionary<uint,(Button Button,Border Ring)> colorButtons=[];
    internal NativeSnipSession(NativeSnipFrame frame,Action editingDone,Action empty,CancellationToken cancellation,Func<DataObject,Func<bool>,CancellationToken,Task>? publish=null,Func<Window,string?>? chooseSave=null,Action<string,string>? notice=null,Action<NativeCaptureNotices.Capture>? saved=null)
    {
        this.chooseSave=chooseSave??NativeSnipDialogs.ChooseSave;this.notice=notice;this.saved=saved;
        this.publish=publish??((data,current,token)=>NativeCaptureClipboard.Publish(Dispatcher.CurrentDispatcher,data,current,token));
        Frame=frame;Document=new(frame.Bounds);this.editingDone=editingDone;this.empty=empty;this.cancellation=cancellation;
        theme=new();Pointer=new(frame.Monitors[0].Bounds.X+frame.Monitors[0].Bounds.Width/2,frame.Monitors[0].Bounds.Y+frame.Monitors[0].Bounds.Height/2);
    }
    public void Show()
    {
        if(disposed)throw new ObjectDisposedException(nameof(NativeSnipSession));
        try
        {
            Pointer=Frame.Bounds.Clamp(NativeSnipWindows.Pointer());
            foreach(var monitor in Frame.Monitors){var window=new NativeSnipOverlay(this,monitor);overlays.Add(window);window.Show();}
            var active=overlays.FirstOrDefault(w=>w.Monitor.Bounds.Contains(Pointer))??overlays[0];
            if(!active.Activate())throw new InvalidOperationException("截图界面未取得焦点，已取消，请重新点击截图。");active.Canvas.Focus();
        }
        catch {Dispose();throw;}
    }
    internal void Hover(SnipPoint point)
    {
        if(!Editing||disposed)return;
        var next=Frame.Bounds.Clamp(point);if(next==Pointer&&!Document.Dragging&&Words?.Dragging!=true)return;Pointer=next;
        if(Reading){if(Words?.Move(point)==true)SelectionChanged();return;}
        if(Document.Dragging)
        {
            var before=Document.Selection;
            Document.Move(point);
            foreach(var overlay in overlays)overlay.Canvas.RefreshMotion(before,Document.Selection);
        }
        else foreach(var overlay in overlays)overlay.Canvas.SyncMagnifier();
    }
    internal void Begin(NativeSnipCanvas canvas,SnipPoint point,double scale)
    {
        if(Busy||disposed||!Editing)return;
        if(Reading)
        {
            if(Words is { } words){
                words.Begin(point);if(words.Dragging)canvas.CaptureMouse();SelectionChanged();
                // Activating an equally topmost overlay can cover the OCR controls.
                PositionTools();
            }
            return;
        }
        CommitText();tools?.Hide();Pointer=Frame.Bounds.Clamp(point);
        if(Document.Tool==SnipTool.Text&&Document.Selection?.Contains(point)==true){BeginText(canvas,point);return;}
        Document.Begin(point,6*scale);canvas.CaptureMouse();Invalidate();
    }
    internal void End(NativeSnipCanvas canvas,SnipPoint point)
    {
        if(Busy||disposed||!Editing)return;
        if(Reading)
        {
            if(Words?.Move(point)==true)SelectionChanged();
            Words?.End();if(canvas.IsMouseCaptured)canvas.ReleaseMouseCapture();PositionTools();return;
        }
        Pointer=Frame.Bounds.Clamp(point);
        try{Document.End(point);Status="调整选区改变裁剪范围；Enter 确认复制；Esc 返回上一级";}
        catch(Exception error)when(error is InvalidOperationException){Status=error.Message;}
        finally{if(canvas.IsMouseCaptured)canvas.ReleaseMouseCapture();}
        Invalidate();ShowTools();
    }
    internal void LostCapture()
    {
        if(Reading){if(Words?.Dragging==true){Words.End();PositionTools();}return;}
        if(Document.Dragging){Document.CancelGesture();Invalidate();ShowTools();}
    }
    private static TextBox? TextInput(DependencyObject? source)
    {
        for(var item=source;item is not null;item=item is Visual?VisualTreeHelper.GetParent(item):LogicalTreeHelper.GetParent(item))
            if(item is TextBox box)return box;
        return null;
    }
    private void FocusSurface()
    {
        // Transfer focus before hiding an active toolbar. Otherwise LostFocus
        // can interpret the transition as leaving the capture session.
        var overlay=overlays.FirstOrDefault(w=>w.IsActive)??overlays.FirstOrDefault(w=>w.Monitor.Bounds.Contains(Pointer))??overlays.FirstOrDefault();
        if(overlay is null)return;
        if(tools?.IsActive==true)overlay.Activate();
        overlay.Canvas.Focus();
    }
    private void RefreshEdit()
    {
        if(Document.Selection is null)
        {
            FocusSurface();tools?.Hide();export=null;Cache.Clear();
            Status="拖动重新选择区域，Esc 退出截图";
        }
        Invalidate();ShowTools();
    }
    private void Back()
    {
        if(!Editing||disposed||dialogOpen)return;
        if(Busy){outputStop?.Cancel();return;}
        if(Reading)
        {
            if(Words is { Dragging:true } words)
            {
                words.CancelDrag();
                ReleaseCanvasCapture();SelectionChanged();PositionTools();
            }
            else ReturnToEdit();
            return;
        }
        if(text is not null)
        {
            textCanvas?.Children.Remove(text);text=null;textCanvas=null;
            FocusSurface();Status="已取消输入，仍可在选区内添加文字。";
        }
        else if(watermarkInput?.IsKeyboardFocusWithin==true)
        {
            watermarkInput.Text=Document.Effects.Watermark;FocusSurface();
            Status="已取消水印编辑。";
        }
        else if(Document.Dragging)
        {
            Document.CancelGesture();ReleaseCanvasCapture();Status="已取消拖动。";
        }
        else if(Document.Tool!=SnipTool.Select)
        {
            Document.Tool=SnipTool.Select;Status="已返回选区，标注已保留。";
        }
        else if(Document.Selection is not null)Document.ClearSelection();
        else {Dispose();return;}
        RefreshEdit();
    }
    internal void Key(KeyEventArgs e)
    {
        if(disposed||!Editing||dialogOpen||stroke?.IsDropDownOpen==true)return;
        var key=e.Key==System.Windows.Input.Key.ImeProcessed?e.ImeProcessedKey:e.Key==System.Windows.Input.Key.System?e.SystemKey:e.Key;
        if(key==System.Windows.Input.Key.Escape)
        {
            if(e.Key==System.Windows.Input.Key.ImeProcessed&&
               (text?.IsKeyboardFocusWithin==true||watermarkInput?.IsKeyboardFocusWithin==true))return;
            e.Handled=true;
            if(!e.IsRepeat)Back();
            return;
        }
        if(Reading){ReadKey(e);return;}
        if(Busy)return;
        var focused=TextInput(e.OriginalSource as DependencyObject)??TextInput(Keyboard.FocusedElement as DependencyObject);
        if(focused is not null&&(ReferenceEquals(focused,text)||ReferenceEquals(focused,watermarkInput)))
        {
            // IME confirmation belongs to the editor. Do not steal candidate
            // Enter or printable C while the user is actually entering text.
            if(e.Key==System.Windows.Input.Key.Enter&&(Keyboard.Modifiers&ModifierKeys.Shift)==0)
            {
                if(ReferenceEquals(focused,text))CommitText();
                else overlays.FirstOrDefault(w=>w.IsActive)?.Canvas.Focus();
                ShowTools();e.Handled=true;
            }
            return;
        }
        if(key==System.Windows.Input.Key.Enter){e.Handled=true;_ = Copy();}
        else if(key==System.Windows.Input.Key.C)
        {
            e.Handled=true;
            if((Keyboard.Modifiers&ModifierKeys.Control)!=0)_ = Copy();else _ = CopyColor();
        }
        else if(key==System.Windows.Input.Key.Z&&(Keyboard.Modifiers&ModifierKeys.Control)!=0){e.Handled=true;Undo();}
    }
    private void BeginText(NativeSnipCanvas canvas,SnipPoint at)
    {
        textCanvas=canvas;textAt=at;
        var local=canvas.Map.Local(at);
        text=new TextBox{AcceptsReturn=true,TextWrapping=TextWrapping.Wrap,MaxLength=2048,MinWidth=140,MaxWidth=Math.Max(140,canvas.ActualWidth-local.X-8),
            FontFamily=CommunityFont.Family,FontSize=22/canvas.ScaleX,Foreground=NativeSnipRenderer.Brush(Document.Color),Background=theme.Surface,Padding=new(4),BorderThickness=new(1)};
        InputMethod.SetIsInputMethodEnabled(text,true);
        Canvas.SetLeft(text,local.X);Canvas.SetTop(text,local.Y);canvas.Children.Add(text);text.Focus();
        Status="输入文字，Enter 落字，Shift+Enter 换行；Esc 取消输入";Invalidate();
    }
    private void CommitText()
    {
        if(text is null)return;var editor=text;var canvas=textCanvas;text=null;textCanvas=null;
        try{Document.AddText(textAt,editor.Text);}
        catch(InvalidOperationException error){Status=error.Message;}
        canvas?.Children.Remove(editor);canvas?.Focus();Invalidate();
    }
    private Button Button(string label,Action action,string? tooltip=null)
    {
        var button=new Button{Content=label,Padding=new(9,5,9,5),Margin=new(2),MinHeight=30,ToolTip=tooltip??label};
        button.Click+=(_,_)=>{if(!Busy&&!disposed)action();};return button;
    }
    [System.Diagnostics.CodeAnalysis.MemberNotNull(nameof(tools))]
    private void EnsureTools()
    {
        if(tools is null)
        {
            tools=new Window{WindowStyle=WindowStyle.None,ResizeMode=ResizeMode.NoResize,ShowInTaskbar=false,Topmost=true,ShowActivated=false,
                AllowsTransparency=true,SizeToContent=SizeToContent.WidthAndHeight,Title="Magic 视界 · 截图标注",MaxWidth=1040};
            theme.Apply(tools);tools.Background=Brushes.Transparent;tools.PreviewKeyDown+=(_,e)=>Key(e);
            tools.Deactivated+=(_,_)=>LostFocus();
            tools.Closed+=(_,_)=>{if(Editing&&!ending){tools=null;Dispose();}};
            var box=new StackPanel();var row=new WrapPanel();box.Children.Add(row);
            foreach(var item in new[]{(SnipTool.Select,"选区"),(SnipTool.Rectangle,"矩形"),(SnipTool.Ellipse,"椭圆"),(SnipTool.Arrow,"箭头"),
                (SnipTool.Pen,"画笔"),(SnipTool.Text,"文字"),(SnipTool.Mosaic,"马赛克"),(SnipTool.Highlight,"高亮")})
            {
                var tool=item.Item1;var button=Button(item.Item2,()=>{CommitText();Document.Tool=tool;Status=tool==SnipTool.Select?"拖动选区内部移动，拖动八个调整柄缩放；标注保留原像素位置":"在选区内拖动标注；Ctrl+Z 撤销";UpdateTools();Invalidate();});
                toolButtons.Add(tool,button);row.Children.Add(button);
            }
            row.Children.Add(Button("撤销",Undo,"撤销标注、选区或效果（Ctrl+Z）"));
            row.Children.Add(Button("识别文字",()=>_ = Recognize(),"使用 Windows 在本机识别当前选区的文字"));
            row.Children.Add(Button("保存",()=>_ = Save(),"保存新 PNG 文件，保留同名原文件"));
            row.Children.Add(Button("贴图",Pin,"在桌面贴出选区，可移动、置顶、复制、保存或关闭"));
            row.Children.Add(Button("取消",Back,"返回上一级（Esc）"));
            row.Children.Add(Button("✓ 复制",()=>_ = Copy(),"确认并复制选区（Enter / Ctrl+C）"));
            var options=new WrapPanel{Margin=new(2,3,2,0)};box.Children.Add(options);
            foreach(uint color in new uint[]{0xffff4545,0xffffc845,0xff42d68c,0xff4c9aff,0xffffffff,0xff17181c})
            {
                uint selected=color;var swatch=Button("●",()=>{Document.Color=selected;UpdateTools();Invalidate();},"标注颜色");
                var ring=new NativeSmoothBorder{Width=26,Height=26,CornerRadius=new(13),BorderThickness=new(2),BorderBrush=Brushes.Transparent,IsHitTestVisible=false,
                    Child=new TextBlock{Text="●",FontSize=20,Foreground=NativeSnipRenderer.Brush(color),HorizontalAlignment=HorizontalAlignment.Center,VerticalAlignment=VerticalAlignment.Center}};
                swatch.Content=ring;swatch.Padding=new(2,0,2,0);swatch.MinWidth=32;swatch.MinHeight=32;
                colorButtons.Add(color,(swatch,ring));options.Children.Add(swatch);
            }
            sampleColor=null;stroke=CreateStrokePicker();options.Children.Add(stroke);
            CheckBox round=new(){Content="圆角",Margin=new(6,8,8,2)},shadow=new CheckBox{Content="阴影",Margin=new(6,8,8,2)};
            roundInput=round;shadowInput=shadow;
            void Effects(){if(!Busy&&!syncingOptions){Document.SetEffects(Document.Effects with{Radius=round.IsChecked==true?16:0,Shadow=shadow.IsChecked==true});Invalidate();}}
            round.Checked+=(_,_)=>Effects();round.Unchecked+=(_,_)=>Effects();shadow.Checked+=(_,_)=>Effects();shadow.Unchecked+=(_,_)=>Effects();
            options.Children.Add(round);options.Children.Add(shadow);
            options.Children.Add(new TextBlock{Text="水印",Margin=new(6,8,6,2)});
            var watermark=new TextBox{Width=155,MaxLength=80,Margin=new(2),ToolTip="可选水印，留空关闭；失焦后应用"};watermarkInput=watermark;options.Children.Add(watermark);
            watermark.LostKeyboardFocus+=(_,_)=>{if(!Busy){try{Document.SetEffects(Document.Effects with{Watermark=watermark.Text.Trim()});Invalidate();}catch(InvalidOperationException error){Status=error.Message;Invalidate();}}};
            statusLabel=new TextBlock{Margin=new(8,5,8,3),Foreground=theme.Muted,TextWrapping=TextWrapping.Wrap,MaxHeight=72,TextTrimming=TextTrimming.CharacterEllipsis};box.Children.Add(statusLabel);
            tools.Content=new Border{Background=theme.Surface,CornerRadius=new(NativeWpfTheme.FloatingRadius),Padding=new(7),BorderBrush=theme.Divider,BorderThickness=new(1),Child=box};
            tools.SourceInitialized+=(_,_)=>ToolWindow(tools);
            tools.SizeChanged+=(_,_)=>{if(Reading)PositionTools();};
        }
    }
    private void ShowTools()
    {
        if(disposed||!Editing||Document.Selection is not {} selection)return;
        EnsureTools();
        var monitor=NativeSnipToolPlacement.Target(Frame.Monitors,selection);
        var work=NativeSnipToolPlacement.Work(monitor);
        var toolHandle=new WindowInteropHelper(tools).EnsureHandle();
        // The overlay already knows the destination display's PMv2 transform.
        // Measure the content, not the hidden Window (which can report zero).
        var overlay=overlays.FirstOrDefault(w=>w.Monitor==monitor);
        var scale=overlay is null?CurrentScale(tools):CurrentScale(overlay);
        tools.MaxWidth=Math.Max(1,Math.Min(1040,Math.Floor(work.Width/scale.X)-20));
        tools.MaxHeight=Math.Max(1,Math.Floor(work.Height/scale.Y)-2);
        UpdateTools();
        if(tools.IsVisible)
        {
            tools.UpdateLayout();PositionTools();return;
        }
        var content=(FrameworkElement)tools.Content;
        content.Measure(new Size(tools.MaxWidth,tools.MaxHeight));
        int width=(int)Math.Ceiling(content.DesiredSize.Width*scale.X);
        int height=(int)Math.Ceiling(content.DesiredSize.Height*scale.Y);
        var target=NativeSnipToolPlacement.Place(monitor,selection,width,height,scale.Y);
        if(width<=0||height<=0||!NativeSnipWindows.SetWindowPos(toolHandle,new nint(-1),target.X,target.Y,target.Width,target.Height,0x10))
        {
            PositionFailed();return;
        }
        // A PMv2 transition can remeasure wrapped content during Show. Reveal
        // only after the synchronously resolved size has its final position.
        var bar=tools;
        double opacity=bar.Opacity;
        bar.Opacity=0;
        try
        {
            bar.Show();bar.UpdateLayout();
            if(!PositionTools()&&Editing&&!disposed){bar.Hide();PositionFailed();}
        }
        finally{bar.Opacity=opacity;}
        void PositionFailed()
        {
            Status="标注栏定位失败，请重新调整选区。";
            Feedback("截图标注",Status);
        }
    }

    private bool PositionTools()
    {
        if(disposed||!Editing||tools is not {IsVisible:true}||Document.Selection is not {} selection)return false;
        var monitor=NativeSnipToolPlacement.Target(Frame.Monitors,selection);
        var scale=CurrentScale(tools);
        int width=(int)Math.Ceiling(tools.ActualWidth*scale.X),height=(int)Math.Ceiling(tools.ActualHeight*scale.Y);
        if(width<=0||height<=0)return false;
        var target=NativeSnipToolPlacement.Place(monitor,selection,width,height,scale.Y);
        return NativeSnipWindows.SetWindowPos(new WindowInteropHelper(tools).Handle,new nint(-1),target.X,target.Y,0,0,0x11);
    }

    internal static (double X,double Y) CurrentScale(Visual visual){var m=PresentationSource.FromVisual(visual)?.CompositionTarget?.TransformToDevice??Matrix.Identity;return (m.M11>0?m.M11:1,m.M22>0?m.M22:1);}
    [System.Runtime.InteropServices.DllImport("user32.dll",EntryPoint="GetWindowLongPtrW")] private static extern nint GetStyle(nint h,int index);
    [System.Runtime.InteropServices.DllImport("user32.dll",EntryPoint="SetWindowLongPtrW")] private static extern nint SetStyle(nint h,int index,nint value);
    internal static void ToolWindow(Window window)
    {
        nint hwnd=new WindowInteropHelper(window).Handle;SetStyle(hwnd,-20,new nint((long)GetStyle(hwnd,-20)|0x80));
    }
    private ComboBox CreateStrokePicker()
    {
        var picker=new ComboBox{Width=86,Margin=new(5,2,8,2),VerticalContentAlignment=VerticalAlignment.Center,
            HorizontalContentAlignment=HorizontalAlignment.Center,IsTextSearchEnabled=false};
        foreach(int size in new[]{2,3,6,10})
        {
            var sample=new Border{Width=40,Height=size,CornerRadius=new(size/2d),Background=NativeSnipRenderer.Brush(Document.Color)};
            var item=new ComboBoxItem{Tag=size,Content=new Border{Width=48,Height=20,CornerRadius=new(4),Child=sample},
                HorizontalContentAlignment=HorizontalAlignment.Center,MinHeight=28};
            AutomationProperties.SetName(item,$"线宽 {size} 像素");
            picker.Items.Add(item);
            if(size==Document.Stroke)picker.SelectedItem=item;
        }
        void SelectWidth()
        {
            if(picker.SelectedItem is not ComboBoxItem {Tag:int size})return;
            Document.Stroke=size;
            AutomationProperties.SetName(picker,$"标注线宽 {size} 像素");
        }
        picker.SelectionChanged+=(_,_)=>SelectWidth();SelectWidth();
        return picker;
    }
    private void UpdateTools()
    {
        if(Reading)return;
        foreach(var item in toolButtons)item.Value.FontWeight=item.Key==Document.Tool?FontWeights.Bold:FontWeights.Normal;
        foreach(var item in colorButtons)
        {
            bool selected=item.Key==Document.Color;item.Value.Ring.BorderBrush=selected?theme.Ink:Brushes.Transparent;
            string label="标注颜色 #"+(item.Key&0xffffff).ToString("X6")+(selected?"（已选）":"");
            item.Value.Button.ToolTip=label;AutomationProperties.SetName(item.Value.Button,label);
        }
        if(stroke is not null&&sampleColor!=Document.Color)
        {
            sampleColor=Document.Color;
            var ink=NativeSnipRenderer.Brush(Document.Color);
            foreach(ComboBoxItem item in stroke.Items)
            {
                var box=(Border)item.Content;
                box.Background=Document.Color is 0xffffffff or 0xffffc845?Brushes.DimGray:Brushes.WhiteSmoke;
                ((Border)box.Child).Background=ink;
            }
        }
        syncingOptions=true;
        try{
            if(roundInput is not null)roundInput.IsChecked=Document.Effects.Radius>0;
            if(shadowInput is not null)shadowInput.IsChecked=Document.Effects.Shadow;
            if(watermarkInput is not null&&!watermarkInput.IsKeyboardFocusWithin&&watermarkInput.Text!=Document.Effects.Watermark)watermarkInput.Text=Document.Effects.Watermark;
        }finally{syncingOptions=false;}
        if(statusLabel is not null){statusLabel.Text=Busy?"处理中…":Status;statusLabel.ToolTip=Status;}
        if(tools?.Content is FrameworkElement content)content.IsEnabled=!Busy;
    }
    private void Invalidate()
    {
        // A stale export can be a full 4K bitmap. OCR paints from it until returning to edit.
        if(!Reading && exportRevision!=Document.Revision){export=null;ocrPatch=null;}
        foreach(var overlay in overlays){overlay.Canvas.RefreshSelection();}UpdateTools();
    }
    private void Undo(){CommitText();Document.Undo();RefreshEdit();}
    private SnipOcrPatch? ocrPatch;
    private BitmapSource Result(bool forOcr=false,bool allowPatch=false)
    {
        CommitText();
        if(allowPatch&&ocrPatch is {} patch&&exportRevision==Document.Revision)return patch.Source;
        if(export is null||exportRevision!=Document.Revision)
        {
            export=null;ocrPatch=null;
            var shot=Document.Snapshot();
            if(forOcr&&NativeSnipRenderer.PlainOcrView(Frame,shot) is {} view)return view;
            if(allowPatch&&NativeSnipRenderer.LocalOcrPatch(Frame,shot) is {} local)
            {
                ocrPatch=local;exportRevision=Document.Revision;return local.Source;
            }
            export=NativeSnipRenderer.Export(Frame,shot);
            exportRevision=Document.Revision;
        }
        return export;
    }
    private async ValueTask<BitmapSource> OutputImage(CancellationToken token)
    {
        if(ocrPatch is null)return Result();
        CommitText();
        if(ocrPatch is not {} patch||exportRevision!=Document.Revision)return Result();
        // Full-size output after OCR is explicit. Assemble frozen inputs off
        // the editor thread, then recheck ownership before publishing.
        var full=await patch.Flatten(token);
        token.ThrowIfCancellationRequested();
        if(disposed||!Editing||!ReferenceEquals(ocrPatch,patch)||exportRevision!=Document.Revision)
            throw new OperationCanceledException(token);
        export=full;ocrPatch=null;
        return full;
    }
    private CancellationTokenSource? recognition;
    private BitmapSource? ocrInput;
    private UIElement? editBar;
    private TextBlock? ocrStatus;
    private Button? copyAll,copySelection;
    internal NativeSnipOcrSelection? Words {get;private set;}
    internal bool Reading=>recognition is not null;
    internal void PaintWords(DrawingContext dc,SnipRect selection)
    {
        if(Words is null||ocrInput is null)return;
        int margin=Document.Effects.Shadow?24:0;
        dc.DrawImage(ocrInput,new Rect(selection.X-margin,selection.Y-margin,ocrInput.PixelWidth,ocrInput.PixelHeight));
        if(ocrPatch is {} patch)dc.DrawImage(patch.Tile,new Rect(selection.X+patch.Area.X,selection.Y+patch.Area.Y,patch.Area.Width,patch.Area.Height));
        Words.Paint(dc);
    }

    private void OcrBar()
    {
        var border=(Border)tools!.Content;
        editBar=border.Child;
        var box=new StackPanel();
        var row=new WrapPanel();box.Children.Add(row);
        row.Children.Add(Button("← 返回",ReturnToEdit,"返回截图标注（Esc）"));
        copyAll=Button("复制全部",()=>_=CopyWords(true));
        copySelection=Button("复制所选",()=>_=CopyWords(false),"复制所选文字（Ctrl+C）");
        row.Children.Add(copyAll);row.Children.Add(copySelection);
        row.Children.Add(Button("关闭",Dispose,"退出截图"));
        ocrStatus=new TextBlock{Margin=new(8,4,8,2),TextWrapping=TextWrapping.Wrap,Foreground=theme.Muted};
        AutomationProperties.SetLiveSetting(ocrStatus,AutomationLiveSetting.Polite);
        box.Children.Add(ocrStatus);border.Child=box;
        OcrFeedback("正在本机识别选区…");
    }
    private void OcrFeedback(string message)
    {
        if(ocrStatus is null)return;
        ocrStatus.Text=message;
        copyAll!.IsEnabled=!string.IsNullOrWhiteSpace(Words?.Text)&&!copyingWords;
        copySelection!.IsEnabled=Words?.HasSelection==true&&!copyingWords;
    }
    internal async Task Recognize(Func<BitmapSource,CancellationToken,Task<SnipPage>>? recognize=null)
    {
        if(Reading||Busy||!Editing||disposed||tools is null||Document.Dragging||Document.Selection is not {} selection)return;
        CommitText();
        var revision=Document.Revision;
        var request=CancellationTokenSource.CreateLinkedTokenSource(cancellation);
        recognition=request;
        try
        {
            OcrBar();Invalidate();ShowTools();
            int margin=Document.Effects.Shadow?24:0;
            NativeSnipOcr.Validate(selection.Width+2*margin,selection.Height+2*margin,uint.MaxValue);
            ocrInput=Result(forOcr:true,allowPatch:recognize is null);
            var page=await (recognize is null?NativeSnipOcr.Recognize(ocrInput,request.Token,ocrPatch):recognize(ocrInput,request.Token));
            if(!ReferenceEquals(recognition,request)||request.IsCancellationRequested||!Editing)return;
            if(revision!=Document.Revision){ReturnToEdit();return;}
            Words=new(page,selection,margin);
            OcrFeedback(string.IsNullOrWhiteSpace(page.Text)?"未识别到文字，请返回并调整选区。":
                page.Runs.Count==0?"无法定位文字，可复制全部。":"拖动选取文字，Ctrl+C 复制，Esc 返回。");
            Invalidate();ShowTools();
        }
        catch(Exception error)when(error is not OutOfMemoryException)
        {
            if(ReferenceEquals(recognition,request)&&Editing&&!request.IsCancellationRequested)
            {
                OcrFeedback(error is NativeSnipOcr.Problem problem?problem.Message:NativeSnipOcr.Unavailable);
                ShowTools();
            }
        }
    }
    private void LeaveOcr()
    {
        var request=recognition;recognition=null;
        request?.Cancel();request?.Dispose();
        ocrInput=null;Words=null;ocrStatus=null;copyAll=copySelection=null;copyingWords=false;
        ReleaseCanvasCapture();
    }
    private void ReleaseCanvasCapture()
    {
        foreach(var overlay in overlays)if(overlay.Canvas.IsMouseCaptured)overlay.Canvas.ReleaseMouseCapture();
    }
    internal void ReturnToEdit()
    {
        if(!Reading)return;
        LeaveOcr();
        if(tools?.Content is Border border)border.Child=editBar;
        editBar=null;
        Status="已返回编辑，选区和标注已保留。";Invalidate();ShowTools();
    }
    private bool copyingWords;
    internal async Task CopyWords(bool all)
    {
        if(copyingWords||recognition is not {} request||Words is not {} words)return;
        string value=all?words.Text:words.Selected;
        if(string.IsNullOrWhiteSpace(value))return;
        var token=request.Token;
        copyingWords=true;OcrFeedback("正在复制文字…");
        bool copied=false;
        try
        {
            var data=new DataObject();data.SetText(value,TextDataFormat.UnicodeText);
            await publish(data,()=>ReferenceEquals(recognition,request)&&Editing&&!token.IsCancellationRequested,token);
            copied=true;
        }
        catch(Exception error)when(error is not OutOfMemoryException){copied=false;}
        finally
        {
            if(ReferenceEquals(recognition,request)&&Editing&&!token.IsCancellationRequested){
                copyingWords=false;
                string message=copied?(all?"全部文字已复制到剪贴板。":"所选文字已复制到剪贴板。"):"复制未完成，请重试。";
                OcrFeedback(message);
                PositionTools();
                Feedback(copied?"文字已复制":"文字复制失败",message);
            }
        }
    }
    private void SelectionChanged()
    {
        OcrFeedback(Words?.HasSelection==true?"已选中文字，Ctrl+C 复制。":"拖动选取文字，Esc 返回。");
        foreach(var overlay in overlays)overlay.Canvas.RefreshSelection();
    }
    internal bool ReadCopyKey(System.Windows.Input.Key key,ModifierKeys modifiers)
    {
        if(modifiers!=ModifierKeys.Control||key is not (System.Windows.Input.Key.C or System.Windows.Input.Key.Insert)||Words is not {} words)return false;
        _=CopyWords(!words.HasSelection);
        return true;
    }
    private void ReadKey(KeyEventArgs e)
    {
        if(Words is not {} words)return;
        if(Keyboard.Modifiers==ModifierKeys.Control&&e.Key==System.Windows.Input.Key.A)words.All();
        else if(ReadCopyKey(e.Key,Keyboard.Modifiers))
        {e.Handled=true;return;}
        else if(e.Key==System.Windows.Input.Key.Left||e.Key==System.Windows.Input.Key.Right)words.Extend(e.Key==System.Windows.Input.Key.Right?1:-1,Keyboard.Modifiers.HasFlag(ModifierKeys.Shift));
        else return;
        e.Handled=true;SelectionChanged();
    }
    private async Task Work(Func<CancellationToken,Task> action)
    {
        if(Busy||disposed||!Editing)return;
        using var request=CancellationTokenSource.CreateLinkedTokenSource(cancellation);
        outputStop=request;Busy=true;UpdateTools();
        try{await action(request.Token);}
        catch(Exception error)when(error is not OutOfMemoryException)
        {if(!disposed){Status=error is OperationCanceledException?"操作已取消。":"操作未完成，选区已保留："+error.Message;}}
        finally{outputStop=null;Busy=false;if(!disposed){Invalidate();if(Editing&&!dialogOpen&&overlays.Count>0)LostFocus();}NotifyEmpty();}
    }
    internal Task Copy()=>Work(async token=>
    {
        var image=await OutputImage(token);long version=Document.Revision;var data=new DataObject();data.SetImage(image);
        await publish(data,()=>!token.IsCancellationRequested&&!disposed&&Editing&&Document.Revision==version,token);
        token.ThrowIfCancellationRequested();
        Status="已复制到剪贴板，本次复制未保存文件。";EndEditing();Feedback("截图已复制",Status);
    });
    internal Task CopyColor()=>Work(async token=>
    {
        string value=Frame.Hex(Pointer);var data=new DataObject();data.SetText(value,TextDataFormat.UnicodeText);
        await publish(data,()=>!token.IsCancellationRequested&&!disposed&&Editing,token);
        token.ThrowIfCancellationRequested();
        Status="已复制色号 "+value;
    });
    private void Feedback(string title,string detail)
    {
        try{notice?.Invoke(title,detail);}catch(Exception error)when(error is not OutOfMemoryException){/* Feedback cannot turn a completed output into a failed transaction. */}
    }
    private Task Save()=>Work(async token=>
    {
        if(Document.Selection is null){Status="请先选择截图区域。";return;}
        string? path;dialogOpen=true;
        try
        {
            var owner=tools??overlays.First();
            using var modal=new NativeSnipDialogs.Modal(owner,overlays.Cast<Window>());
            path=chooseSave(owner);
        }
        finally{dialogOpen=false;}
        token.ThrowIfCancellationRequested();
        if(path is null){Status="已取消另存为，选区和标注已保留，可继续编辑或重新选区。";return;}
        await NativeSnipOutput.SaveNew(path,await OutputImage(token),token,saved);
        Status="截图已保存："+Path.GetFullPath(path);if(saved is null)Feedback("截图已保存",Status);
    });
    private void Pin()
    {
        if(ocrPatch is not null){_=Work(async token=>OpenSticker(await OutputImage(token)));return;}
        OpenSticker(null);
    }
    private void OpenSticker(BitmapSource? prepared)
    {
        try
        {
            var image=prepared??Result();var selection=Document.Selection!.Value;var window=new NativeSnipSticker(image,selection,theme,cancellation,saved);
            stickers.Add(window);window.Released+=()=>{stickers.Remove(window);NotifyEmpty();};
            window.Show();EndEditing();
        }
        catch(Exception error)when(error is not OutOfMemoryException){Status="贴图未完成，选区已保留："+error.Message;Invalidate();}
    }
    private void EndEditing()
    {
        if(!Editing||ending)return;ending=true;Editing=false;outputStop?.Cancel();
        if(text is not null){textCanvas?.Children.Remove(text);text=null;textCanvas=null;}
        if(Reading){LeaveOcr();editBar=null;}
        Document.CancelGesture();tools?.Close();tools=null;
        foreach(var overlay in overlays.ToArray())overlay.Close();overlays.Clear();Cache.Clear();Frame.Dispose();export=null;ocrPatch=null;
        editingDone();ending=false;NotifyEmpty();
    }
    internal void LostFocus()
    {
        if(!Editing||disposed||focusCheckQueued)return;focusCheckQueued=true;
        Dispatcher.CurrentDispatcher.BeginInvoke(new Action(()=>
        {
            focusCheckQueued=false;
            if(!Editing||disposed||dialogOpen||tools?.IsActive==true||overlays.Any(w=>w.IsActive))return;
            Dispose();
        }),DispatcherPriority.ContextIdle);
    }
    internal void WindowClosed(NativeSnipOverlay window){overlays.Remove(window);if(!ending&&Editing)Dispose();}
    private void NotifyEmpty(){if(!Editing&&stickers.Count==0&&!emptySent&&!Busy){emptySent=true;disposed=true;empty();}}
    public void Dispose()
    {
        if(disposed)return;
        foreach(var sticker in stickers.ToArray())sticker.Close();stickers.Clear();
        EndEditing();NotifyEmpty();
    }
}

internal sealed class NativeSnipOverlay : Window
{
    private readonly NativeSnipSession session;
    private HwndSource? source;
    private bool placementReady;
    internal SnipMonitor Monitor {get;}
    internal NativeSnipCanvas Canvas {get;}
    internal NativeSnipOverlay(NativeSnipSession session,SnipMonitor monitor)
    {
        this.session=session;Monitor=monitor;
        WindowStyle=WindowStyle.None;ResizeMode=ResizeMode.NoResize;ShowInTaskbar=false;Topmost=true;ShowActivated=false;
        Background=Brushes.Black;Title="Magic 视界 · 截图选区";
        Canvas=new(session,monitor);Content=Canvas;
        SourceInitialized+=(_,_)=>{
            NativeSnipSession.ToolWindow(this);source=HwndSource.FromHwnd(new WindowInteropHelper(this).Handle)??throw new InvalidOperationException("截图窗口尚未就绪。");source.AddHook(Messages);
            NativeSnipWindows.SetWindowPos(source.Handle,new nint(-1),monitor.Bounds.X,monitor.Bounds.Y,monitor.Bounds.Width,monitor.Bounds.Height,0x10);
            NativeSnipWindows.WTSRegisterSessionNotification(source.Handle,0);
        };
        Loaded+=(_,_)=>placementReady=true;
        PreviewKeyDown+=(_,e)=>session.Key(e);
        Deactivated+=(_,_)=>session.LostFocus();
        Closed+=(_,_)=>{if(source is not null){NativeSnipWindows.WTSUnRegisterSessionNotification(source.Handle);source.RemoveHook(Messages);}session.WindowClosed(this);};
    }
    protected override void OnDpiChanged(DpiScale oldDpi,DpiScale newDpi)
    {
        base.OnDpiChanged(oldDpi,newDpi);
        if(placementReady){session.Dispose();return;}
        Dispatcher.BeginInvoke(new Action(()=>{if(!session.Closed){var r=Monitor.Bounds;NativeSnipWindows.SetWindowPos(new WindowInteropHelper(this).Handle,new nint(-1),r.X,r.Y,r.Width,r.Height,0x10);Canvas.InvalidateVisual();}}));
    }
    private nint Messages(nint hwnd,int message,nint w,nint l,ref bool handled)
    {
        if(message==0x7e||message==0x2b1&&w==7||message==0x218&&w==4)session.Dispose();
        return 0;
    }
}

internal sealed class NativeSnipCanvas : Canvas
{
    private readonly NativeSnipSession session;
    private readonly SnipMonitor monitor;
    internal double ScaleX=>NativeSnipSession.CurrentScale(this).X;
    internal SnipViewMap Map=>new(monitor.Bounds,ScaleX,NativeSnipSession.CurrentScale(this).Y);
    private readonly NativeSnipMagnifier magnifier;
    private readonly NativeSnipSelectionLayer layer;
    internal int SelectionRenderCount=>layer.RenderCount;
    internal void RefreshMotion(SnipRect? before,SnipRect? current)
    {
        // The document (especially freehand ink) consumes every point. Only visual updates
        // are merged. Include the old location to erase a selection that left this monitor.
        if((before!=current||session.Document.Tool!=SnipTool.Select)&&
           (layer.Near(before)||layer.Near(current)))layer.InvalidateVisual();
        SyncMagnifier();
    }
    internal void RefreshSelection(){
        Cursor=session.Reading?Cursors.IBeam:Cursors.Cross;
        layer.InvalidateVisual();SyncMagnifier();
    }
    internal int BodyRenderCount {get;private set;}
    internal int MagnifierRenderCount=>magnifier.RenderCount;
    internal void SyncMagnifier()=>magnifier.UpdatePointer();
    internal NativeSnipCanvas(NativeSnipSession session,SnipMonitor monitor)
    {
        this.session=session;this.monitor=monitor;
        var shade=new NativeSnipShade();Children.Add(shade);
        layer=new(session,monitor,shade){IsHitTestVisible=false};Children.Add(layer);
        magnifier=new(session,monitor,this);Children.Add(magnifier);InputMethod.SetIsInputMethodEnabled(this,false);
        SizeChanged+=(_,_)=>{layer.Width=ActualWidth;layer.Height=ActualHeight;RefreshSelection();};
        Focusable=true;Cursor=Cursors.Cross;Background=Brushes.Transparent;ClipToBounds=true;RenderOptions.SetBitmapScalingMode(this,BitmapScalingMode.NearestNeighbor);
        MouseMove+=(_,_)=>{if(!session.Closed)session.Hover(NativeSnipWindows.Pointer());};
        MouseLeftButtonDown+=(_,e)=>{if(!session.Closed){Focus();session.Begin(this,NativeSnipWindows.Pointer(),ScaleX);e.Handled=true;}};
        MouseLeftButtonUp+=(_,e)=>{if(!session.Closed){session.End(this,NativeSnipWindows.Pointer());e.Handled=true;}};
        LostMouseCapture+=(_,_)=>session.LostCapture();
    }
    protected override void OnRender(DrawingContext dc)
    {
        if(session.Closed||!session.Editing)return;
        ++BodyRenderCount;base.OnRender(dc);var frame=session.Frame;
        var scale=NativeSnipSession.CurrentScale(this);dc.PushTransform(new ScaleTransform(1/scale.X,1/scale.Y));
        dc.PushTransform(new TranslateTransform(-monitor.Bounds.X,-monitor.Bounds.Y));
        dc.DrawImage(frame.Image,NativeSnipRenderer.Rect(frame.Bounds));
        dc.Pop();dc.Pop();
    }
}

// Keep the frozen desktop separate from the moving selection, like MarqueePreview.
// WPF coalesces invalidations before painting. Keep committed marks until the model changes.
internal sealed class NativeSnipSelectionLayer(NativeSnipSession session,SnipMonitor monitor,NativeSnipShade shade):FrameworkElement
{
    internal int RenderCount {get;private set;}
    private readonly DrawingGroup marks=new();
    private long drawnRevision=-1;
    private readonly Typeface face=new(CommunityFont.Family,FontStyles.Normal,FontWeights.Normal,FontStretches.Normal);
    private readonly Brush badge=NativeSnipRenderer.Brush(0xd8202228);
    private Pen outline=null!;
    private MatrixTransform physical=null!;
    private double dpi;
    internal bool Near(SnipRect? rect)
    {
        if(dpi==0||rect is not {} r)return true;
        var screen=monitor.Bounds;
        // Allow for the handles and dimension badge crossing a display boundary.
        return r.Right+4*dpi>=screen.X&&r.X-4*dpi<=screen.Right&&
               r.Bottom+4*dpi>=screen.Y&&r.Y-32*dpi<=screen.Bottom
            || r.X+160*dpi>=screen.X&&r.X<=screen.Right&&r.Y-32*dpi<=screen.Bottom;
    }
    protected override void OnRender(DrawingContext dc)
    {
        if(session.Closed||!session.Editing)return;
        ++RenderCount;
        var frame=session.Frame;var model=session.Document;
        var scale=NativeSnipSession.CurrentScale(this);
        if(physical is null||dpi!=scale.X||physical.Matrix.M22!=1/scale.Y)
        {
            dpi=scale.X;
            outline=new Pen(NativeSnipRenderer.Brush(0xff4c9aff),dpi);outline.Freeze();
            physical=new MatrixTransform(1/dpi,0,0,1/scale.Y,-monitor.Bounds.X/dpi,-monitor.Bounds.Y/scale.Y);
            physical.Freeze();
        }
        shade.Update(monitor.Bounds,model.Selection,physical);
        if(!Near(model.Selection))return;
        if(model.Selection is {} selection)
        {
            dc.PushTransform(physical);
            var preview=model.Pending;
            bool hasContent=model.Marks.Count>0||preview!=null||session.Reading;
            if(hasContent)dc.PushClip(new RectangleGeometry(NativeSnipRenderer.Rect(selection)));
            if(model.Marks.Count>0)
            {
                if(model.Revision!=drawnRevision)
                {
                    using(var buffer=marks.Open())NativeSnipRenderer.Marks(buffer,frame,model.Marks,session.Cache);
                    drawnRevision=model.Revision;
                }
                dc.DrawDrawing(marks);
            }
            if(preview is {} pending)
            {
                if(pending.Tool==SnipTool.Mosaic&&pending.Points.Length>1)dc.DrawRectangle(NativeSnipRenderer.Brush(0x88606060),null,new Rect(NativeSnipRenderer.Point(pending.Points[0]),NativeSnipRenderer.Point(pending.Points[^1])));
                else NativeSnipRenderer.Mark(dc,frame,pending);
            }
            if(session.Reading)
            {
                session.PaintWords(dc,selection);
                dc.Pop();dc.DrawRectangle(null,new Pen(Brushes.White,scale.X){DashStyle=DashStyles.Dash},NativeSnipRenderer.Rect(selection));
                dc.Pop();return;
            }
            if(hasContent)dc.Pop();
            dc.DrawRectangle(null,outline,NativeSnipRenderer.Rect(selection));
            double side=6*scale.X;
            foreach(var handle in model.Handles())dc.DrawRectangle(Brushes.White,outline,new(handle.X-side/2,handle.Y-side/2,side,side));
            var label=new FormattedText(selection.Width+" × "+selection.Height,System.Globalization.CultureInfo.CurrentUICulture,FlowDirection.LeftToRight,face,12*scale.X,Brushes.White,1);
            double y=Math.Max(monitor.Bounds.Y,selection.Y-label.Height-6*scale.X);
            dc.DrawRoundedRectangle(badge,null,new(selection.X,y,label.Width+12*scale.X,label.Height+4*scale.X),3*scale.X,3*scale.X);dc.DrawText(label,new(selection.X+6*scale.X,y+2*scale.X));
            dc.Pop();
        }
    }
}
