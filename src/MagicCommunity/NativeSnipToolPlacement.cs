namespace MagicCommunity;

// All rectangles are global physical pixels. Convert only the spacing from DIPs.
internal static class NativeSnipToolPlacement
{
    private static SnipRect Clip(SnipRect a,SnipRect b)
    {
        int x=Math.Max(a.X,b.X),y=Math.Max(a.Y,b.Y);
        return new(x,y,Math.Max(0,Math.Min(a.Right,b.Right)-x),Math.Max(0,Math.Min(a.Bottom,b.Bottom)-y));
    }

    internal static SnipMonitor Target(IReadOnlyList<SnipMonitor> monitors,SnipRect selection)
    {
        var best=monitors[0];long area=-1;
        foreach(var screen in monitors){
            var part=Clip(screen.Bounds,selection);
            long pixels=(long)part.Width*part.Height;
            if(pixels>area){best=screen;area=pixels;}
        }
        return best;
    }

    internal static SnipRect Work(SnipMonitor screen)
    {
        var work=Clip(screen.Work,screen.Bounds);
        return work.Width>0&&work.Height>0?work:screen.Bounds;
    }

    internal static SnipRect Place(SnipMonitor screen,SnipRect selection,int width,int height,double scale)
    {
        var work=Work(screen);
        int gap=(int)Math.Ceiling(10*scale);
        width=Math.Clamp(width,1,work.Width);height=Math.Clamp(height,1,work.Height);
        // An overlay bar may not be represented by rcWork. Reserve only the missing part.
        int top=Math.Min(work.Bottom-height,Math.Max(work.Y,screen.Bounds.Y+(int)Math.Ceiling(48*scale)));
        int left=work.X,right=work.Right,bottom=work.Bottom;
        int sx=Math.Clamp(selection.X,left,right),ex=Math.Clamp(selection.Right,left,right);
        int sy=Math.Clamp(selection.Y,top,bottom),ey=Math.Clamp(selection.Bottom,top,bottom);
        int x=Math.Clamp((sx+(ex-sx)/2)-width/2,left,right-width);
        int y=Math.Clamp((sy+(ey-sy)/2)-height/2,top,bottom-height);
        int below=Math.Max(top,selection.Bottom+gap);
        if(below+height<=bottom)return new(x,below,width,height);
        if(sy-gap-height>=top)return new(x,sy-gap-height,width,height);
        if(ex+gap+width<=right)return new(ex+gap,y,width,height);
        if(sx-gap-width>=left)return new(sx-gap-width,y,width,height);
        // With no free side, use the lower inside edge, away from the top bar.
        return new(x,Math.Clamp(ey-gap-height,top,bottom-height),width,height);
    }
}
