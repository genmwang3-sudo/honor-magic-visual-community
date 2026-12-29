using System.IO;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace MagicCommunity;

internal sealed partial class CommunityContactWindow
{
    internal static void CheckContact(string output, Action<bool,string> expect)
    {
        foreach (bool dark in new[]{false,true}) {
            bool busy = false;
            string? written = null;
            int calls = 0;
            var dialog = new CommunityContactWindow(null,dark,value => {
                ++calls;
                if (busy) throw new COMException("Fixture clipboard busy");
                written = value;
            });
            var surface = (Border)dialog.Content;
            var body = (StackPanel)((Viewbox)surface.Child).Child;
            var qr = (Image)((Border)body.Children[4]).Child;
            expect(qr.Source is BitmapSource { PixelWidth:954, PixelHeight:954 } && dialog.number.Text=="1108281645","embedded group image and number");
            void Render(int width,int height,int dpi,string state) {
                var size = new Size(width,height);
                surface.Measure(size);
                surface.Arrange(new Rect(size));
                surface.UpdateLayout();
                foreach (var element in new FrameworkElement[]{qr,dialog.number,dialog.copy,dialog.feedback}) {
                    var bounds = element.TransformToAncestor(surface).TransformBounds(new Rect(element.RenderSize));
                    expect(bounds.Width>0 && bounds.Height>0 && new Rect(size).Contains(bounds),"visible "+element.GetType().Name+" "+state+" "+dpi);
                }
                var target = new RenderTargetBitmap(width*dpi/96,height*dpi/96,dpi,dpi,PixelFormats.Pbgra32);
                target.Render(surface);
                var png = new PngBitmapEncoder();
                png.Frames.Add(BitmapFrame.Create(target));
                using var file = File.Create(Path.Combine(output,$"qq-{(dark?"dark":"light")}-{state}-{dpi}.png"));
                png.Save(file);
            }
            Render(453,476,96,"initial");
            Render(453,476,192,"initial");
            expect(dialog.copy.IsDefault && calls==0 && !dialog.reset.IsEnabled,"keyboard default, no write or timer before action");
            dialog.copy.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            expect(calls==1 && written=="1108281645" && dialog.feedback.Text=="已复制群号" && dialog.reset.Interval.TotalMilliseconds==2200,"copy exact number and acknowledge");
            Render(452,476,144,"success");
            busy=true;
            dialog.copy.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            expect(calls==2 && dialog.number.SelectedText=="1108281645" && dialog.feedback.Text.StartsWith("复制失败") && dialog.reset.Interval.TotalMilliseconds==2600,"busy clipboard selects number for manual copy");
            Render(264,312,192,"failure");
            dialog.SetFeedback(null);
            expect(!dialog.reset.IsEnabled && dialog.feedback.Text.Length==0,"reset has no idle tick");
            dialog.Close();
        }
    }
}
