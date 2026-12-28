using System.Windows;
using System.Windows.Media;

namespace MagicCommunity;

// Each tile retains only a few solid rectangles. No screen-sized cache or bitmap copies.
// Coordinates are physical pixels, so adjacent tiles meet at exactly the same boundary.
internal sealed class NativeSnipShade : FrameworkElement
{
    private sealed class Tile(Rect bounds):DrawingVisual
    {
        internal readonly Rect Bounds=bounds;
        internal Rect? Hole;
    }
    private readonly VisualCollection tiles;
    private readonly Brush shade=NativeSnipRenderer.Brush(0x90000000);
    private SnipRect? last;
    internal NativeSnipShade()
    {
        tiles=new(this);
        IsHitTestVisible=false;
    }
    protected override int VisualChildrenCount=>tiles.Count;
    protected override Visual GetVisualChild(int index)=>tiles[index];

    internal void Update(SnipRect screen,SnipRect? selection,MatrixTransform physical)
    {
        if(RenderTransform!=physical)RenderTransform=physical;
        if(tiles.Count==0)
        {
            const int step=512;
            for(int y=0;y<screen.Height;y+=step)
                for(int x=0;x<screen.Width;x+=step)
                    tiles.Add(new Tile(new(screen.X+x,screen.Y+y,Math.Min(step,screen.Width-x),Math.Min(step,screen.Height-y))));
        }
        else if(last==selection)return;
        last=selection;
        Rect cut=selection is {} rect?NativeSnipRenderer.Rect(rect):Rect.Empty;
        for(int i=0;i<tiles.Count;i++)
        {
            var tile=(Tile)tiles[i];
            var r=tile.Bounds;
            var hole=Rect.Intersect(r,cut);
            if(hole.Width<=0||hole.Height<=0)hole=Rect.Empty;
            if(tile.Hole==hole)continue;
            tile.Hole=hole;
            using var dc=tile.RenderOpen();
            if(hole.IsEmpty){dc.DrawRectangle(shade,null,r);continue;}
            if(hole.Top>r.Top)dc.DrawRectangle(shade,null,new(r.X,r.Y,r.Width,hole.Top-r.Top));
            if(hole.Bottom<r.Bottom)dc.DrawRectangle(shade,null,new(r.X,hole.Bottom,r.Width,r.Bottom-hole.Bottom));
            if(hole.Left>r.Left)dc.DrawRectangle(shade,null,new(r.X,hole.Y,hole.Left-r.Left,hole.Height));
            if(hole.Right<r.Right)dc.DrawRectangle(shade,null,new(hole.Right,hole.Y,r.Right-hole.Right,hole.Height));
        }
    }
}
