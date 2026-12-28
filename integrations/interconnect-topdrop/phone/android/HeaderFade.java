package lab.magiccalendar;

import android.graphics.*;
import android.graphics.drawable.Drawable;

/** Non-interactive header scrim, fading smoothly past the title with no bottom seam. */
final class HeaderFade extends Drawable {
    private final int color;private final Paint paint=new Paint(3);
    HeaderFade(int color){this.color=color;}
    @Override protected void onBoundsChange(Rect b){
        int[] colors=new int[17];float[] stops=new float[17];
        for(int i=0;i<17;i++){float t=i/16f;stops[i]=t;float smooth=t*t*(3-2*t);colors[i]=(color&0x00ffffff)|(Math.round(255*.9f*(1-smooth))<<24);}
        paint.setShader(new LinearGradient(0,0,0,Math.max(1,b.height()),colors,stops,Shader.TileMode.CLAMP));
    }
    @Override public void draw(Canvas c){c.drawRect(getBounds(),paint);}
    @Override public void setAlpha(int value){paint.setAlpha(value);invalidateSelf();}
    @Override public void setColorFilter(ColorFilter filter){paint.setColorFilter(filter);invalidateSelf();}
    @Override public int getOpacity(){return PixelFormat.TRANSLUCENT;}
}
