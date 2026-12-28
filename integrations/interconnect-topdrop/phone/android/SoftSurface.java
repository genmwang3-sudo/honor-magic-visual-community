package lab.magiccalendar;

import android.graphics.*;
import android.graphics.drawable.Drawable;
import android.view.View;

/** Rounded face with a cached shadow drawn by its parent, outside the face layer. */
final class SoftSurface extends Drawable {
    private final MagicUi ui;
    private final int color;
    private final int level;
    private final float radius;
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final RectF face = new RectF();
    private Bitmap shadow;
    private RectF shadowOutput;
    private Shader edgeLight;
    private int opacity = 255;

    SoftSurface(MagicUi ui, int color, float radius, int level) {
        this.ui = ui;
        this.color = color;
        this.radius = radius;
        this.level = level;
    }

    @Override protected void onBoundsChange(Rect bounds) {
        shadow = null;
        face.set(bounds);
        edgeLight = new LinearGradient(face.left, face.top, face.right, face.bottom,
            ui.dark ? new int[]{0x55ffffff, 0x08ffffff, 0x00ffffff, 0x22ffffff}
                : new int[]{0xb0ffffff, 0x20ffffff, 0x08ffffff, 0x66ffffff},
            new float[]{0, .38f, .65f, 1}, Shader.TileMode.CLAMP);
    }

    private float faceRadius() {
        return Math.min(ui.dp(radius), Math.min(face.width(), face.height()) / 2);
    }

    private void prepareShadow() {
        if (shadow != null || face.isEmpty() || level <= 0) return;
        // Backdrop Shadow defaults use a 24 dp radius and a 4 dp vertical offset.
        float density = ui.a.getResources().getDisplayMetrics().density;
        float blurDp = level == 1 ? 24 : 32;
        float sigma = blurDp * density / 2;
        float offset = (level == 1 ? 4 : 6) * density;
        float alpha = ui.dark ? (level == 1 ? .25f : .32f) : (level == 1 ? .10f : .14f);
        int pad = (int) Math.ceil(3 * sigma + Math.abs(offset) + 2 * density);
        float scale = Math.min(1, 2 / density);
        int width = Math.max(1, (int) Math.ceil((face.width() + 2 * pad) * scale));
        int height = Math.max(1, (int) Math.ceil((face.height() + 2 * pad) * scale));
        shadow = Bitmap.createBitmap(width, height, Bitmap.Config.ALPHA_8);
        Canvas cache = new Canvas(shadow);
        cache.scale(scale, scale);
        cache.translate(pad, pad);
        Paint silhouette = new Paint(Paint.ANTI_ALIAS_FLAG);
        silhouette.setColor(Color.argb(Math.round(alpha * 255), 0, 0, 0));
        silhouette.setMaskFilter(new BlurMaskFilter(Math.max(.01f, (sigma - .5f) / .57735f),
            BlurMaskFilter.Blur.NORMAL));
        float rounded = faceRadius();
        cache.drawRoundRect(0, offset, face.width(), face.height() + offset,
            rounded, rounded, silhouette);
        Paint clear = new Paint(Paint.ANTI_ALIAS_FLAG);
        clear.setXfermode(new PorterDuffXfermode(PorterDuff.Mode.CLEAR));
        cache.drawRoundRect(0, 0, face.width(), face.height(), rounded, rounded, clear);
        shadowOutput = new RectF(face.left - pad, face.top - pad,
            face.right + pad, face.bottom + pad);
    }

    void drawShadowInParent(Canvas canvas, View owner) {
        if (owner.getAlpha() <= 0 || level <= 0) return;
        prepareShadow();
        if (shadow == null) return;
        int save = canvas.save();
        canvas.translate(owner.getLeft(), owner.getTop());
        canvas.concat(owner.getMatrix());
        paint.setShader(null);
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(Color.BLACK);
        paint.setAlpha(Math.round(opacity * owner.getAlpha()));
        canvas.drawBitmap(shadow, null, shadowOutput, paint);
        canvas.restoreToCount(save);
    }

    @Override public void draw(Canvas canvas) {
        if (face.isEmpty() || Color.alpha(color) == 0) return;
        float rounded = faceRadius();
        paint.setShader(null);
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(color);
        paint.setAlpha(Color.alpha(color) * opacity / 255);
        canvas.drawRoundRect(face, rounded, rounded, paint);
        float width = .5f * ui.a.getResources().getDisplayMetrics().density;
        RectF rim = new RectF(face);
        rim.inset(width / 2, width / 2);
        paint.setAlpha(opacity);
        paint.setStyle(Paint.Style.STROKE);
        paint.setStrokeWidth(width);
        paint.setShader(edgeLight);
        canvas.drawRoundRect(rim, Math.max(0, rounded - width / 2),
            Math.max(0, rounded - width / 2), paint);
        paint.setShader(null);
        paint.setStyle(Paint.Style.FILL);
    }

    @Override public void getOutline(Outline outline) {
        outline.setRoundRect(getBounds(), faceRadius());
    }

    @Override public void setAlpha(int alpha) {
        opacity = alpha;
        invalidateSelf();
    }

    @Override public void setColorFilter(ColorFilter filter) {
        paint.setColorFilter(filter);
        invalidateSelf();
    }

    @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
}
