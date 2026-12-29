using System.Globalization;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Documents;
using System.Windows.Automation.Peers;
using System.Windows.Automation.Provider;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

namespace MagicCommunity;

// Only invoked by the private-desktop developer runner, never by a product view.
internal static class ContinuousCornerWpfTests
{
    internal static void Run(string fixture, Action<string,bool> check)
    {
        Directory.CreateDirectory(fixture);
        PaddingChecks(check);
        var beforeProfiles=NativeContinuousCorners.ActiveProfiles;
        double maxDifference=0;
        var math=Path.Combine(fixture,"native-metrics.csv");
        check("independent native math receipt exists",File.Exists(math));
        foreach(string line in File.ReadLines(math).Skip(1))
        {
            var values=line.Split(',').Select(value=>double.Parse(value,CultureInfo.InvariantCulture)).ToArray();
            var radii=NativeContinuousCorners.NormalizeRadii(new(values[0],values[1]),new(values[2]));
            double radius=radii.TopLeft,room=radius>0?Math.Max(0,Math.Min(values[0],values[1])/(2*radius)-1):0;
            var m=NativeContinuousCorners.Corner(radius,Math.Min(values[3],room));
            double[] actual=[m.Radius,m.Smoothing,m.Reach,m.Theta,m.Intercept,m.Control,m.X,m.Y];
            for(int i=0;i<actual.Length;i++)maxDifference=Math.Max(maxDifference,Math.Abs(actual[i]-values[i+4]));
            check("WPF matches independently generated native corner metrics",actual.Select((value,i)=>Math.Abs(value-values[i+4])<=1e-8*Math.Max(1,Math.Abs(value))).All(value=>value));
        }
        check("cross-backend maximum unrounded discrepancy is bounded",maxDifference<1e-7);
        NativeContinuousCorners.Clear();
        foreach(var size in new[]{new Size(1,1),new Size(40,40),new Size(320,40),new Size(7680,4320)})
        foreach(double radius in new[]{0d,6,14,300})foreach(double smoothing in new[]{0d,.6,1})
        {
            var shape=NativeContinuousCorners.Path(size,new(radius),smoothing);
            check("WPF frozen geometry preserves centre and excludes outside",shape.IsFrozen&&shape.FillContains(new Point(size.Width/2,size.Height/2))&&!shape.FillContains(new Point(-1,-1)));
        }
        var first=NativeContinuousCorners.Path(new Size(240,120),new(14),.6);
        check("same WPF path is reused",ReferenceEquals(first,NativeContinuousCorners.Path(new Size(240,120),new(14),.6)));
        check("profile belongs to WPF cache key",!ReferenceEquals(first,NativeContinuousCorners.Path(new Size(240,120),new(14),0)));
        bool capability=NativeContinuousCorners.PathsSupported;
        try{
            NativeContinuousCorners.PathsSupported=false;
            check("forced legacy backend retains same effective circular fill and clip",ReferenceEquals(NativeContinuousCorners.Path(new Size(240,120),new(14),.6),NativeContinuousCorners.Path(new Size(240,120),new(14),0)));
        }finally{NativeContinuousCorners.PathsSupported=capability;}
        for(int i=0;i<300;i++)NativeContinuousCorners.Path(new Size(i+50,80),new(14),.6);
        check("WPF geometry retention is bounded",NativeContinuousCorners.RetainedCount==NativeContinuousCorners.CacheEntries);
        using(var host=new HitHost())
        {
        foreach(bool dark in new[]{false,true})foreach(int dpi in new[]{72,96,120,192,384})foreach(double smoothing in new[]{0d,.6,1})
        {
            var border=new NativeSmoothBorder{Width=180,Height=128,Background=dark?Brushes.DimGray:Brushes.White,BorderBrush=Brushes.Red,BorderThickness=new(1),CornerRadius=new(28),
                Child=new Grid{Background=Brushes.Magenta}};
            NativeContinuousCorners.SetSmoothing(border,smoothing);host.Place(border);
            var pixels=Raster(border,dpi);double scale=dpi/96d;
            check("full-bleed child cannot escape any WPF corner",Alpha(pixels,0,0)==0&&Alpha(pixels,pixels.PixelWidth-1,0)==0&&Alpha(pixels,0,pixels.PixelHeight-1)==0&&Alpha(pixels,pixels.PixelWidth-1,pixels.PixelHeight-1)==0&&Alpha(pixels,(int)(90*scale),(int)(64*scale))==255);
            check("WPF hit mask matches outer clip",border.InputHitTest(new(1,1)) is null&&border.InputHitTest(new(90,64)) is not null);
            Save(pixels,Path.Combine(fixture,$"wpf-{(dark?"dark":"light")}-{dpi}-{smoothing:0.0}.png"));
        }
        // A plain legacy Border is a deliberate negative: it does not crop its
        // full-bleed child, whereas the new parent must reject the same pixel.
        var legacy=new Border{Width=160,Height=120,CornerRadius=new(40),Background=Brushes.White,Child=new Grid{Background=Brushes.Magenta}};
        host.Place(legacy);var legacyPixels=Raster(legacy,192);
        var corrected=new NativeSmoothBorder{Width=160,Height=120,CornerRadius=new(40),Background=Brushes.White,Child=new Grid{Background=Brushes.Magenta}};
        NativeContinuousCorners.SetSmoothing(corrected,1);host.Place(corrected);
        check("uncropped legacy child fails same actual pixel probe",Alpha(legacyPixels,1,1)>0&&Alpha(Raster(corrected,192),1,1)==0);
        var layered=new NativeSmoothBorder{Width=180,Height=128,CornerRadius=new(28),Background=Brushes.White,Child=new Grid{Background=Brushes.Magenta}};
        host.Place(layered);var doubleFill=Raster(layered,192);layered.Background=null;layered.UpdateLayout();var singleFill=Raster(layered,192);
        var a=new byte[doubleFill.PixelWidth*doubleFill.PixelHeight*4];var b=new byte[a.Length];doubleFill.CopyPixels(a,doubleFill.PixelWidth*4,0);singleFill.CopyPixels(b,singleFill.PixelWidth*4,0);
        int alphaDelta=0;for(int i=3;i<a.Length;i+=4)alphaDelta=Math.Max(alphaDelta,Math.Abs(a[i]-b[i]));
        check("overlapping content does not multiply outer AA",alphaDelta<=1);
        var panel=new NativeSmoothBorder{Width=180,Height=120,CornerRadius=new(20),Background=Brushes.White,Child=new NativeSmoothBorder{Margin=new(4),CornerRadius=new(16),Background=Brushes.Cyan}};
        host.Place(panel);check("concentric nested contents retain parent mask",Alpha(Raster(panel,192),1,1)==0);
        byte[] imageBytes=Enumerable.Repeat(new byte[]{40,180,240,255},16*16).SelectMany(value=>value).ToArray();
        var image=BitmapSource.Create(16,16,96,96,PixelFormats.Pbgra32,null,imageBytes,16*4);image.Freeze();
        var picture=new NativeSmoothBorder{Width=180,Height=128,CornerRadius=new(28),Background=Brushes.White,Child=new Image{Source=image,Stretch=Stretch.Fill}};
        host.Place(picture);check("real WPF image uses same outer crop as ordinary fill",Alpha(Raster(picture,192),1,1)==0&&Alpha(Raster(picture,192),180,128)==255);
        var action=new Button{Content="Owned click target",Padding=new(0)};
        var interactive=new NativeSmoothBorder{Width=180,Height=128,CornerRadius=new(28),Background=Brushes.White,Child=action};
        host.Place(interactive);
        check("rounded parent rejects child button outside corner",interactive.InputHitTest(new(1,1)) is null&&interactive.InputHitTest(new(90,64)) is not null);
        var peer=UIElementAutomationPeer.CreatePeerForElement(action);var bounds=peer?.GetBoundingRectangle()??Rect.Empty;
        check("UIA retains finite layout bounding rectangle",!bounds.IsEmpty&&double.IsFinite(bounds.X)&&bounds.Width>0&&bounds.Height>0);
        var clickable=peer!.GetClickablePoint();var local=interactive.PointFromScreen(clickable);
        check("UIA click point remains within actual curve",double.IsFinite(clickable.X)&&NativeContinuousCorners.Path(interactive.RenderSize,interactive.CornerRadius,NativeContinuousCorners.GetSmoothing(interactive)).FillContains(local));
        foreach(bool rich in new[]{false,true})
        {
            TextBoxBase input=rich?new RichTextBox{Document=new FlowDocument(new Paragraph(new Run("输入宿主 Padding=0")){Margin=new(0)}){PagePadding=new(0)}}:new TextBox{Text="Padding=0"};
            input.Width=180;input.Height=90;input.Padding=new(0);input.Style=new NativeWpfTheme().TextEntryStyle(input.GetType());
            NativeContinuousCorners.SetSmoothing(input,1);host.Place(input);
            check("actual zero-padding input wraps every sibling with common contour",input.Template.FindName("InputContour",input) is NativeSmoothBorder);
            check("zero-padding text and rich input reject outer corner",input.InputHitTest(new(.05,.05)) is null&&input.InputHitTest(new(90,45)) is not null);
            // Same content-host footprint, deliberately missing the new parent
            // mask: rounded decorative siblings alone cannot constrain input.
            var grid=new FrameworkElementFactory(typeof(Grid));var decoration=new FrameworkElementFactory(typeof(NativeSmoothBorder));decoration.SetValue(Border.CornerRadiusProperty,new CornerRadius(6));decoration.SetValue(Border.BackgroundProperty,Brushes.White);grid.AppendChild(decoration);
            var scroll=new FrameworkElementFactory(typeof(ScrollViewer),"PART_ContentHost");scroll.SetValue(Control.BackgroundProperty,Brushes.Transparent);grid.AppendChild(scroll);
            input.Template=new ControlTemplate(input.GetType()){VisualTree=grid};input.ApplyTemplate();host.Place(input);
            check("legacy sibling-only input fixture fails same corner probe",input.InputHitTest(new(.05,.05)) is not null);
        }
        host.Theme();
        var anchor=new Button{Width=180,Height=90,Content="Owned popup anchor"};host.Place(anchor);NativeContinuousCorners.SetSmoothing(anchor,.25);
        var menu=new ContextMenu{PlacementTarget=anchor,Background=Brushes.White,MinWidth=180};bool invoked=false;
        var choice=new MenuItem{Header="Owned checked action",IsCheckable=true};choice.Click+=(_,_)=>invoked=true;menu.Items.Add(choice);anchor.ContextMenu=menu;
        try{
            menu.IsOpen=true;Pump();menu.UpdateLayout();
            check("actual separate context menu keeps its ItemsPresenter and common contour",menu.Template?.FindName("PopupContour",menu) is NativeSmoothBorder&&menu.ItemContainerGenerator.ContainerFromIndex(0)==choice);
            check("actual context menu inherits placement profile and rejects its outer corner",NativeContinuousCorners.GetSmoothing(menu)==.25&&menu.InputHitTest(new(.05,.05)) is null);
            NativeContinuousCorners.SetSmoothing(anchor,1);Pump();check("open context menu tracks placement profile changes",NativeContinuousCorners.GetSmoothing(menu)==1);
            var actionPeer=UIElementAutomationPeer.CreatePeerForElement(choice)!;var invoke=actionPeer.GetPattern(PatternInterface.Invoke) as IInvokeProvider;
            check("native menu item retains accessible invocation",invoke is not null);invoke!.Invoke();Pump();check("common popup mask preserves actual checkable action",invoked&&choice.IsChecked);
        }finally{menu.IsOpen=false;anchor.ContextMenu=null;Pump();}
        var hint=new ToolTip{PlacementTarget=anchor,Content="Owned tooltip content",Background=Brushes.White,Padding=new(6)};
        try{
            anchor.ToolTip=hint;hint.IsOpen=true;Pump();hint.UpdateLayout();
            check("actual tooltip uses shared fill child clip and placement profile",hint.Template?.FindName("PopupContour",hint) is NativeSmoothBorder&&NativeContinuousCorners.GetSmoothing(hint)==1&&hint.InputHitTest(new(.05,.05)) is null);
        }finally{hint.IsOpen=false;anchor.ToolTip=null;Pump();}
        }

        string root=Path.Combine(fixture,"owned-preferences");var controller=new AppController(root);var preferences=CommunityPreferences.Load(root);
        var content=new NativeSmoothBorder{CornerRadius=new(14),Background=Brushes.White,Child=new TextBox{Text="圆角运行时验证 IME",Margin=new(12)}};
        var window=new CommunityWindow{AppearanceRoot=root,Width=300,Height=180,ShowActivated=false,Content=content,WindowStartupLocation=WindowStartupLocation.Manual,Left=-30000,Top=-30000};
        try
        {
            new NativeWpfTheme().Apply(window);window.Show();Pump();
            foreach(double value in new[]{0d,.25,.6,1})
            {
                preferences.CornerSmoothing=value;preferences.SaveAppearance(controller);Pump();
                check("saved preference updates loaded WPF root without reopening",NativeContinuousCorners.GetSmoothing(content)==value);
                var popupContent=new NativeSmoothBorder{Width=40,Height=40,CornerRadius=new(8)};NativeContinuousCorners.Inherit(popupContent,window);
                check("separate popup content inherits actual owning root",NativeContinuousCorners.GetSmoothing(popupContent)==value);
            }
            check("loaded input template uses continuous groove and focus paths",content.Child is TextBox box&&box.Template.FindName("InputGroove",box) is NativeSmoothBorder&&box.Template.FindName("InputFocus",box) is NativeSmoothBorder);
            window.Hide();preferences.CornerSmoothing=.4;preferences.SaveAppearance(controller);Pump();
            check("hidden WPF surface does not refresh its displayed geometry",NativeContinuousCorners.GetSmoothing(content)==1);
            window.Show();Pump();check("reshown WPF surface catches up without duplicate subscriptions",NativeContinuousCorners.GetSmoothing(content)==.4&&NativeContinuousCorners.ActiveProfiles==beforeProfiles+1);
        }
        finally{window.Close();Pump();}
        check("closed WPF window removes profile subscription",NativeContinuousCorners.ActiveProfiles==beforeProfiles);
        check("closed WPF scene releases retained command cache",NativeContinuousCorners.RetainedCount==0);
        string? originalRoot=NativeContinuousCorners.DefaultRoot;
        string install=Path.Combine(fixture,"installed-shape","program"),dataRoot=Path.Combine(fixture,"installed-shape","user-data");
        Directory.CreateDirectory(Path.Combine(install,"data"));File.WriteAllText(Path.Combine(install,CommunityPreferences.RelativePath),"{\"CornerSmoothing\":0.1}");
        string untouched=File.ReadAllText(Path.Combine(install,CommunityPreferences.RelativePath));var dataController=new AppController(dataRoot);var dataPreferences=CommunityPreferences.Load(dataRoot);dataPreferences.CornerSmoothing=.8;dataPreferences.SaveAppearance(dataController);
        NativeContinuousCorners.DefaultRoot=dataRoot;
        var generic=new CommunityWindow{Width=240,Height=120,ShowActivated=false,Content=new NativeSmoothBorder{CornerRadius=new(14),Background=Brushes.White},WindowStartupLocation=WindowStartupLocation.Manual,Left=40,Top=40};
        try{
            generic.Show();Pump();check("generic dialog reads resolved data root rather than installation directory",NativeContinuousCorners.GetSmoothing(generic)==.8);
            dataPreferences.CornerSmoothing=.35;dataPreferences.SaveAppearance(dataController);Pump();check("resolved data root receives same runtime preference event",NativeContinuousCorners.GetSmoothing(generic)==.35);
            check("mock installation preference was never rewritten",File.ReadAllText(Path.Combine(install,CommunityPreferences.RelativePath))==untouched);
        }finally{generic.Close();Pump();NativeContinuousCorners.DefaultRoot=originalRoot;}
        check("separated-root dialog releases its profile",NativeContinuousCorners.ActiveProfiles==beforeProfiles);
    }
    private static void PaddingChecks(Action<string,bool> check)
    {
        foreach(bool dark in new[]{false,true})foreach(bool combo in new[]{false,true})
        {
            var text=new TextBlock{Text="中文 English item",TextTrimming=TextTrimming.CharacterEllipsis};
            ListBoxItem item=combo?new ComboBoxItem():new ListBoxItem();item.Content=text;item.Width=180;item.Height=36;
            var window=new CommunityWindow{Width=220,Height=100,ShowActivated=false,WindowStyle=WindowStyle.None,ResizeMode=ResizeMode.NoResize,WindowStartupLocation=WindowStartupLocation.Manual,Left=40,Top=40,Content=item};
            try{
                new NativeWpfTheme(dark).Apply(window);NativeContinuousCorners.SetSmoothing(window,.6);window.Show();window.UpdateLayout();Pump();
                check("default themed item has compact 8/4 content padding",item.Padding==new Thickness(8,4,8,4));
                Point origin=text.TranslatePoint(new Point(),item);
                check("actual themed item text is inset from its feedback frame",origin.X>=8&&origin.Y>=4);
                item.IsSelected=true;window.UpdateLayout();Pump();
                check("selected item retains its content padding",item.Padding==new Thickness(8,4,8,4));
                item.Padding=new Thickness(14,0,10,0);window.UpdateLayout();Pump();
                check("explicit page padding overrides the common default",item.Padding==new Thickness(14,0,10,0));
            }finally{window.Close();Pump();}
        }
    }
    private static void Pump(){var frame=new DispatcherFrame();Dispatcher.CurrentDispatcher.BeginInvoke(DispatcherPriority.Background,()=>frame.Continue=false);Dispatcher.PushFrame(frame);}
    private static RenderTargetBitmap Raster(FrameworkElement element,int dpi){var image=new RenderTargetBitmap((int)Math.Ceiling(element.ActualWidth*dpi/96),(int)Math.Ceiling(element.ActualHeight*dpi/96),dpi,dpi,PixelFormats.Pbgra32);image.Render(element);return image;}
    private static byte Alpha(BitmapSource image,int x,int y){byte[] pixel=new byte[4];image.CopyPixels(new Int32Rect(x,y,1,1),pixel,4,0);return pixel[3];}
    private static void Save(BitmapSource image,string path){var encoder=new PngBitmapEncoder();encoder.Frames.Add(BitmapFrame.Create(image));using var stream=File.Create(path);encoder.Save(stream);}
    private sealed class HitHost : IDisposable
    {
        private readonly CommunityWindow window=new(){ShowActivated=false,WindowStyle=WindowStyle.None,ResizeMode=ResizeMode.NoResize,WindowStartupLocation=WindowStartupLocation.Manual,Left=40,Top=40,Width=300,Height=200};
        internal HitHost(){window.Show();Pump();}
        internal void Theme()=>new NativeWpfTheme().Apply(window);
        internal void Place(FrameworkElement element){window.Content=element;window.Width=element.Width;window.Height=element.Height;window.UpdateLayout();Pump();}
        public void Dispose(){window.Close();Pump();}
    }
}
