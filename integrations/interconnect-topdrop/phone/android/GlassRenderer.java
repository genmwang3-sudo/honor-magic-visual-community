package lab.magiccalendar;

import android.graphics.*;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.ColorDrawable;
import android.os.Build;
import android.util.Log;
import android.view.View;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;

/** App-local backdrop capture. Hardware layers are recorded only after a change. */
final class GlassRenderer {
    private static String cachedSource;
    private final MagicUi ui;
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final Path clip = new Path();
    private final float[] mesh = new float[25 * 9 * 2];
    private Api33 gpu;
    private Bitmap bound;
    private boolean shaderFailed;
    private boolean liveDrawn;

    GlassRenderer(MagicUi ui) { this(ui, false); }

    GlassRenderer(MagicUi ui, boolean sharedMaterial) {
        this.ui = ui;
        if (Build.VERSION.SDK_INT >= 33) {
            try {
                if (cachedSource == null) {
                    try (InputStream input = ui.a.getAssets().open("liquid-glass.agsl");
                         ByteArrayOutputStream output = new ByteArrayOutputStream()) {
                        byte[] buffer = new byte[4096];
                        int count;
                        while ((count = input.read(buffer)) != -1) output.write(buffer, 0, count);
                        cachedSource = output.toString(StandardCharsets.UTF_8.name());
                    }
                }
                gpu = new Api33(cachedSource, sharedMaterial);
            } catch (Exception failure) {
                fail(failure);
            }
        }
    }

    boolean gpuAvailable() { return gpu != null; }
    boolean shaderFailed() { return shaderFailed; }
    boolean liveDrawn() { return liveDrawn; }

    void release() {
        bound = null;
        liveDrawn = false;
        if (gpu != null) gpu.release();
        paint.setShader(null);
    }

    private void fail(Exception failure) {
        if (gpu != null) gpu.release();
        gpu = null;
        bound = null;
        shaderFailed = true;
        paint.setShader(null);
        Log.w("MagicGlass", "Using compatible local backdrop renderer", failure);
    }

    boolean drawLive(Canvas canvas, View source, View owner, RectF face, int margin,
                     RectF lens, float lift, boolean dirty, boolean pane) {
        liveDrawn = false;
        if (gpu == null || !canvas.isHardwareAccelerated()
            || owner.getWidth() <= 0 || owner.getHeight() <= 0) return false;
        try {
            gpu.drawLive(canvas, source, owner, face, margin, lens, lift, dirty, pane, ui);
            liveDrawn = true;
            return true;
        } catch (RuntimeException failure) {
            fail(failure);
            return false;
        }
    }

    void draw(Canvas canvas, Bitmap bitmap, RectF bar, float scale, int margin,
              RectF lens, float lift) {
        float radius = bar.height() / 2;
        if (bitmap == null) {
            paint.setColor(ui.dark ? 0xf02b2b32 : 0xeefaf8fb);
            canvas.drawRoundRect(bar, radius, radius, paint);
            return;
        }
        if (gpu != null && canvas.isHardwareAccelerated()) {
            try {
                if (bound != bitmap) {
                    gpu.bind(bitmap);
                    bound = bitmap;
                }
                gpu.draw(canvas, paint, bar, scale, margin, lens, lift, ui, radius, false);
                return;
            } catch (RuntimeException failure) {
                fail(failure);
            }
        }

        paint.setShader(null);
        paint.setColor(Color.WHITE);
        clip.reset();
        clip.addRoundRect(bar, radius, radius, Path.Direction.CW);
        int save = canvas.save();
        canvas.clipPath(clip);
        RectF target = new RectF(-margin, -margin,
            bitmap.getWidth() / scale - margin, bitmap.getHeight() / scale - margin);
        canvas.drawBitmap(bitmap, null, target, paint);
        paint.setColor(ui.dark ? 0x7a21242e : 0x93f4f4f4);
        canvas.drawPaint(paint);
        canvas.restoreToCount(save);

        save = canvas.save();
        clip.reset();
        clip.addRoundRect(lens, lens.height() / 2, lens.height() / 2, Path.Direction.CW);
        canvas.clipPath(clip);
        float cx = lens.centerX();
        float cy = lens.centerY();
        float halfWidth = Math.max(1, lens.width() / 2);
        float halfHeight = Math.max(1, lens.height() / 2);
        int offset = 0;
        for (int y = 0; y <= 8; y++) {
            for (int x = 0; x <= 24; x++) {
                float px = target.left + target.width() * x / 24;
                float py = target.top + target.height() * y / 8;
                float nx = (px - cx) / halfWidth;
                float ny = (py - cy) / halfHeight;
                float radial = (float) Math.sqrt(nx * nx + ny * ny);
                float edge = MotionMath.clamp(1 - Math.abs(radial - 1) * 4, 0, 1);
                float magnification = (.12f + .05f * edge) * lift;
                mesh[offset++] = px + (px - cx) * magnification;
                mesh[offset++] = py + (py - cy) * magnification;
            }
        }
        paint.setColor(Color.WHITE);
        canvas.drawBitmapMesh(bitmap, 24, 8, mesh, 0, null, 0, paint);
        paint.setColor(lift > .2f
            ? (ui.dark ? 0x33272b35 : 0x1affffff)
            : (ui.dark ? 0x70305080 : 0x3d94b8ff));
        canvas.drawPaint(paint);
        canvas.restoreToCount(save);
    }

    boolean drawPane(Canvas canvas, Bitmap bitmap, int width, int height,
                     float scale, float radius) {
        if (gpu == null || !canvas.isHardwareAccelerated() || bitmap == null) return false;
        try {
            if (bound != bitmap) {
                gpu.bind(bitmap);
                bound = bitmap;
            }
            gpu.draw(canvas, paint, new RectF(0, 0, width, height), scale, 0,
                new RectF(-10, -10, -9, -9), 0, ui, radius, true);
            return true;
        } catch (RuntimeException failure) {
            fail(failure);
            return false;
        }
    }

    boolean drawMaterial(Canvas canvas, View source, View owner, RectF face,
                         float radius, int tint, float opacity, float progress, boolean dirty) {
        if (gpu == null || !canvas.isHardwareAccelerated() || face.isEmpty()) return false;
        try {
            gpu.drawMaterial(canvas, source, owner, face, radius, tint, opacity, progress, dirty, ui);
            return true;
        } catch (RuntimeException failure) {
            fail(failure);
            return false;
        }
    }

    boolean drawCachedMaterial(Canvas canvas) {
        if (gpu == null || !canvas.isHardwareAccelerated()) return false;
        return gpu.drawCachedMaterial(canvas);
    }

    private static final class Api33 {
        private static RuntimeShader materialProgram;
        private final String source;
        private final RuntimeShader shader;
        private final boolean sharedMaterial;
        private RuntimeShader lensShader;
        private final Matrix sourceMatrix = new Matrix(), ownerMatrix = new Matrix();
        private final Matrix rootMatrix = new Matrix(), sourceToOwner = new Matrix();
        private final int[] rootLocation = new int[2];
        private final float[] rootOrigin = new float[2];
        private final float[] transform = new float[9], recordedTransform = new float[9];
        private final RectF noLens = new RectF(-10, -10, -9, -9);
        private final Rect capture = new Rect();
        private final Rect nextCapture = new Rect();
        private RenderNode sourceLayer, bodyLayer, lensLayer;
        private final GlassEffectState bodyEffect = new GlassEffectState(), lensEffect = new GlassEffectState();
        private View recordedSource;
        private Drawable recordedBackground;
        private int recordedBackgroundColor;
        private boolean recordedPrefix;

        Api33(String source, boolean sharedMaterial) {
            this.source = source;
            this.sharedMaterial = sharedMaterial;
            if (sharedMaterial) {
                if (materialProgram == null) materialProgram = new RuntimeShader(source);
                shader = materialProgram;
            } else shader = new RuntimeShader(source);
        }

        void bind(Bitmap bitmap) {
            BitmapShader input = new BitmapShader(bitmap, Shader.TileMode.CLAMP, Shader.TileMode.CLAMP);
            input.setFilterMode(BitmapShader.FILTER_MODE_LINEAR);
            shader.setInputShader("backdrop", input);
            shader.setFloatUniform("sourceSize", (float) bitmap.getWidth(), (float) bitmap.getHeight());
        }

        void release() {
            for (RenderNode node : new RenderNode[]{sourceLayer, bodyLayer, lensLayer}) {
                if (node != null) {
                    node.setRenderEffect(null);
                    node.discardDisplayList();
                }
            }
            sourceLayer = bodyLayer = lensLayer = null;
            recordedSource = null;
            recordedBackground = null;
            bodyEffect.release(); lensEffect.release();
            if (sharedMaterial) return;
            Shader empty = new LinearGradient(0, 0, 1, 1,
                Color.TRANSPARENT, Color.TRANSPARENT, Shader.TileMode.CLAMP);
            shader.setInputShader("backdrop", empty);
            if (lensShader != null) lensShader.setInputShader("backdrop", empty);
        }

        private void configure(RuntimeShader program, RectF face, float scale, int margin,
                               RectF lens, float lift, MagicUi ui, float radius, boolean pane,
                               float pass, int tint, float opacity, boolean material) {
            program.setFloatUniform("bar", face.centerX(), face.centerY(), face.width() / 2, face.height() / 2);
            program.setFloatUniform("corner", radius);
            program.setFloatUniform("pane", pane ? 1 : 0);
            program.setFloatUniform("captureScale", scale);
            program.setFloatUniform("margin", (float) margin);
            program.setFloatUniform("density", ui.a.getResources().getDisplayMetrics().density);
            program.setFloatUniform("lens", lens.centerX(), lens.centerY(), lens.width() / 2, lens.height() / 2);
            program.setFloatUniform("lift", lift);
            program.setFloatUniform("night", ui.dark ? 1 : 0);
            program.setFloatUniform("passMode", pass);
            program.setFloatUniform("materialOn", material ? 1 : 0);
            program.setFloatUniform("materialOpacity", opacity);
            program.setFloatUniform("materialLift", 0f);
            program.setFloatUniform("materialTint", Color.red(tint) / 255f, Color.green(tint) / 255f,
                Color.blue(tint) / 255f, Color.alpha(tint) / 255f);
        }

        private void toScreen(View view, Matrix matrix) {
            matrix.reset();
            view.transformMatrixToGlobal(matrix);
            View root = view.getRootView();
            rootMatrix.reset();
            root.transformMatrixToGlobal(rootMatrix);
            rootOrigin[0] = rootOrigin[1] = 0;
            rootMatrix.mapPoints(rootOrigin);
            root.getLocationOnScreen(rootLocation);
            matrix.postTranslate(rootLocation[0] - rootOrigin[0], rootLocation[1] - rootOrigin[1]);
        }

        private void record(View source, View owner, Rect bounds, int margin, boolean prefix,
                            boolean dirty, MagicUi ui) {
            if (sourceLayer == null) {
                sourceLayer = new RenderNode("Interconnect glass source");
                sourceLayer.setClipToBounds(true);
                dirty = true;
            }
            if (!capture.equals(bounds) || source != recordedSource || prefix != recordedPrefix) dirty = true;
            capture.set(bounds);
            if (sourceLayer.setPosition(0, 0, bounds.width(), bounds.height())) dirty = true;
            if (prefix) {
                GlassBackdrop.toOwner(source, owner, sourceToOwner, ownerMatrix);
                Drawable background=source.getBackground();
                int color=background instanceof ColorDrawable?((ColorDrawable)background).getColor():0;
                if(background!=recordedBackground||color!=recordedBackgroundColor)dirty=true;
                recordedBackground=background;recordedBackgroundColor=color;
            } else {
                toScreen(source, sourceMatrix);
                toScreen(owner, ownerMatrix);
                if (!ownerMatrix.invert(sourceToOwner)) throw new IllegalStateException("Glass transform is singular");
                sourceToOwner.preConcat(sourceMatrix);
            }
            sourceToOwner.getValues(transform);
            if (!Arrays.equals(transform, recordedTransform)) dirty = true;
            if (dirty || !sourceLayer.hasDisplayList()) {
                RecordingCanvas recording = sourceLayer.beginRecording(bounds.width(), bounds.height());
                try {
                    recording.drawColor(ui.bg);
                    recording.translate(-bounds.left, -bounds.top);
                    recording.concat(sourceToOwner);
                    if (prefix) { if(source!=owner)GlassBackdrop.drawLayer(recording, source); }
                    else source.draw(recording);
                } finally {
                    sourceLayer.endRecording();
                }
                System.arraycopy(transform, 0, recordedTransform, 0, transform.length);
                recordedSource = source;
                recordedPrefix = prefix;
            }
        }

        private RenderNode output(RenderNode node, String label, RuntimeShader program,
                                  GlassEffectState state, float frostedRadius, int margin,
                                  RectF face, RectF lens, float lift, float radius, boolean pane,
                                  float pass, int tint, float opacity, float progress, boolean material, MagicUi ui) {
            boolean fresh = node == null;
            if (node == null) {
                node = new RenderNode(label);
                node.setClipToBounds(true);
            }
            boolean sizeChanged = node.getWidth() != capture.width() || node.getHeight() != capture.height();
            node.setPosition(capture.left, capture.top, capture.right, capture.bottom);
            if (sizeChanged || !node.hasDisplayList()) {
                RecordingCanvas recording = node.beginRecording(capture.width(), capture.height());
                try { recording.drawRenderNode(sourceLayer); }
                finally { node.endRecording(); }
            }
            boolean changed = state.update(program,face,lens,lift,radius,pane,pass,tint,opacity,progress,
                material,capture,margin,frostedRadius,ui);
            if (fresh || changed) node.setRenderEffect(state.effect());
            return node;
        }

        void drawLive(Canvas canvas, View source, View owner, RectF face, int margin,
                      RectF lens, float lift, boolean dirty, boolean pane, MagicUi ui) {
            nextCapture.set(-margin,-margin,owner.getWidth()+margin,owner.getHeight()+margin);
            record(source, owner, nextCapture, margin, false, dirty, ui);
            bodyLayer = output(bodyLayer, "Interconnect glass base", shader, bodyEffect, ui.dp(pane ? 12 : 8), margin,
                face,noLens,0,pane?ui.dp(32):face.height()/2,pane,1,0,1,0,false,ui);
            canvas.drawRenderNode(bodyLayer);
            if (!pane) {
                if (lensShader == null) lensShader = new RuntimeShader(this.source);
                lensLayer = output(lensLayer, "Interconnect selected lens", lensShader, lensEffect, 0, margin,
                    face,lens,lift,face.height()/2,false,2,0,1,0,false,ui);
                canvas.drawRenderNode(lensLayer);
            }
        }

        void drawMaterial(Canvas canvas, View source, View owner, RectF face, float radius,
                          int tint, float opacity, float progress, boolean dirty, MagicUi ui) {
            int margin = ui.dp(24);
            nextCapture.set((int) Math.floor(face.left) - margin, (int) Math.floor(face.top) - margin,
                (int) Math.ceil(face.right) + margin, (int) Math.ceil(face.bottom) + margin);
            record(source, owner, nextCapture, margin, true, dirty, ui);
            bodyLayer = output(bodyLayer, "Interconnect component glass", shader, bodyEffect, ui.dp(4), margin,
                face,noLens,0,radius,true,1,tint,opacity,progress,true,ui);
            canvas.drawRenderNode(bodyLayer);
        }

        boolean drawCachedMaterial(Canvas canvas) {
            if (bodyLayer == null || !bodyLayer.hasDisplayList()) return false;
            canvas.drawRenderNode(bodyLayer);
            return true;
        }

        void draw(Canvas canvas, Paint paint, RectF face, float scale, float margin,
                  RectF lens, float lift, MagicUi ui, float radius, boolean pane) {
            configure(shader, face, scale, Math.round(margin), lens, lift, ui, radius, pane, 0, 0, 1, false);
            shader.setFloatUniform("origin", 0, 0);
            shader.setFloatUniform("sourceOffset", 0, 0);
            paint.setShader(shader);
            paint.setColor(Color.WHITE);
            RectF bounds = new RectF(face);
            if (!pane) bounds.union(lens);
            bounds.inset(-1, -1);
            canvas.drawRect(bounds, paint);
            paint.setShader(null);
        }
    }
}
