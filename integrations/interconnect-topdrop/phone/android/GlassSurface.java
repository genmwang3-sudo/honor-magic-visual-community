package lab.magiccalendar;

import android.graphics.*;
import android.graphics.drawable.Drawable;
import android.view.View;

/** Refractive material used by cards, controls, fields, chips and switch parts. */
final class GlassSurface extends Drawable {
    private final MagicUi ui;
    private final float radius;
    private final float strength;
    private final int tint;
    private final SoftSurface shadow;
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF face = new RectF();
    private final RectF rim = new RectF();
    private GlassRenderer renderer;
    private int opacity = 255;
    private int intrinsicWidth = -1, intrinsicHeight = -1;
    private boolean transientOnly, enabled = true, dirty = true;
    private float progress;
    private Shader highlight;

    GlassSurface(MagicUi ui, int tint, float radius, float strength, int shadowLevel) {
        this.ui = ui;
        this.tint = tint;
        this.radius = radius;
        this.strength = strength;
        shadow = shadowLevel > 0 ? new SoftSurface(ui, Color.TRANSPARENT, radius, shadowLevel) : null;
    }

    GlassSurface transientOnly() { transientOnly = true; return this; }

    GlassSurface intrinsic(int widthDp, int heightDp) {
        intrinsicWidth = ui.dp(widthDp);
        intrinsicHeight = ui.dp(heightDp);
        return this;
    }

    void interaction(float value) {
        if (Math.abs(progress - value) < .0001f) return;
        progress = value;
        dirty = true;
        invalidateSelf();
    }

    @Override protected void onBoundsChange(Rect bounds) {
        face.set(bounds);
        rim.set(face);
        float stroke = ui.a.getResources().getDisplayMetrics().density * .5f;
        rim.inset(stroke / 2, stroke / 2);
        highlight = new LinearGradient(face.left, face.top, face.right, face.bottom,
            new int[]{0xa0ffffff, 0x10ffffff, 0x55ffffff}, new float[]{0, .55f, 1}, Shader.TileMode.CLAMP);
        if (shadow != null) shadow.setBounds(bounds);
        dirty = true;
    }

    private View owner() {
        Drawable.Callback callback = getCallback();
        while (callback instanceof Drawable) callback = ((Drawable) callback).getCallback();
        return callback instanceof View ? (View) callback : null;
    }

    private int materialColor() {
        int color = enabled ? tint : ui.well;
        float amount = enabled ? strength : Math.max(.7f, strength);
        return Color.argb(Math.round(255 * amount), Color.red(color), Color.green(color), Color.blue(color));
    }

    @Override public void draw(Canvas canvas) {
        float alpha = opacity / 255f * (transientOnly ? progress : 1);
        if (face.isEmpty() || alpha <= .001f) return;
        View owner = owner();
        float rounded = Math.min(ui.dp(radius), Math.min(face.width(), face.height()) / 2);
        if (owner != null && canvas.isHardwareAccelerated()) {
            if (renderer == null) renderer = new GlassRenderer(ui, true);
            if (renderer.drawMaterial(canvas, GlassBackdrop.materialSource(owner), owner, face, rounded,
                materialColor(), alpha, progress, false)) {
                dirty = false;
                return;
            }
        }
        // Older Android versions use the same rounded material and directional light.
        paint.setShader(null);
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(enabled ? tint : ui.well);
        paint.setAlpha(Math.round(255 * alpha * Math.max(.65f, strength)));
        canvas.drawRoundRect(face, rounded, rounded, paint);
        paint.setAlpha(Math.round(opacity * (transientOnly ? progress : 1)));
        paint.setShader(highlight);
        paint.setStyle(Paint.Style.STROKE);
        paint.setStrokeWidth(.5f * ui.a.getResources().getDisplayMetrics().density);
        canvas.drawRoundRect(rim, rounded, rounded, paint);
        paint.setShader(null);
        paint.setStyle(Paint.Style.FILL);
    }

    void drawShadowInParent(Canvas canvas, View owner) {
        if (shadow != null && !transientOnly) shadow.drawShadowInParent(canvas, owner);
    }

    void drawBackdrop(Canvas canvas) {
        if (!dirty && renderer != null && renderer.drawCachedMaterial(canvas)) return;
        draw(canvas);
    }

    void release() {
        if (renderer != null) renderer.release();
        dirty = true;
        invalidateSelf();
    }

    @Override protected boolean onStateChange(int[] states) {
        boolean next = false;
        for (int state : states) if (state == android.R.attr.state_enabled) next = true;
        if (next == enabled) return false;
        enabled = next;
        dirty = true;
        invalidateSelf();
        return true;
    }

    @Override public boolean isStateful() { return true; }
    @Override public int getIntrinsicWidth() { return intrinsicWidth; }
    @Override public int getIntrinsicHeight() { return intrinsicHeight; }
    @Override public void getOutline(Outline outline) {
        outline.setRoundRect(getBounds(), Math.min(ui.dp(radius), Math.min(face.width(), face.height()) / 2));
    }
    @Override public void setAlpha(int alpha) { opacity = alpha; dirty = true; invalidateSelf(); }
    @Override public int getAlpha() { return opacity; }
    @Override public void setColorFilter(ColorFilter filter) { paint.setColorFilter(filter); invalidateSelf(); }
    @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
    @Override public boolean setVisible(boolean visible, boolean restart) {
        return super.setVisible(visible, restart);
    }
}
