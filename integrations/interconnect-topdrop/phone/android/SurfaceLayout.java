package lab.magiccalendar;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.drawable.Drawable;
import android.view.View;
import android.widget.LinearLayout;

/** Paint child shadows before each child so translucent/scaled faces cannot crop them. */
final class SurfaceLayout extends LinearLayout {
    private SpringMotion press;
    SurfaceLayout(Context context) {
        super(context);
        setClipChildren(false);
        setClipToPadding(false);
    }

    @Override protected boolean drawChild(Canvas canvas, View child, long drawingTime) {
        Drawable background = child.getBackground();
        if (background instanceof SoftSurface) {
            ((SoftSurface) background).drawShadowInParent(canvas, child);
        }
        if (background instanceof GlassSurface) {
            ((GlassSurface) background).drawShadowInParent(canvas, child);
        }
        return super.drawChild(canvas, child, drawingTime);
    }

    @Override public void setPressed(boolean pressed) {
        boolean changed = pressed != isPressed();
        super.setPressed(pressed);
        if (!changed || !isClickable() || !(getBackground() instanceof GlassSurface)) return;
        if (press == null) press = new SpringMotion(0, 1000, 1, value -> {
            float density = getResources().getDisplayMetrics().density;
            float growth = MotionMath.pressGrowth(Math.max(getWidth(), getHeight()) / density);
            setScaleX(1 + growth * value);
            setScaleY(1 + growth * value);
            if (getBackground() instanceof GlassSurface) ((GlassSurface) getBackground()).interaction(value);
            invalidate();
        });
        if (isAttachedToWindow()) press.animateTo(pressed && isEnabled() ? 1 : 0);
        else press.snapTo(pressed && isEnabled() ? 1 : 0);
    }

    @Override protected void onDetachedFromWindow() {
        if (press != null) press.snapTo(0);
        if (getBackground() instanceof GlassSurface) ((GlassSurface) getBackground()).release();
        super.onDetachedFromWindow();
    }
}
