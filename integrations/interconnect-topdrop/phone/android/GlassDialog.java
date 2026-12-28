package lab.magiccalendar;

import android.animation.*;
import android.app.*;
import android.content.*;
import android.graphics.*;
import android.graphics.drawable.ColorDrawable;
import android.os.Build;
import android.text.Layout;
import android.view.*;
import android.widget.*;
import java.util.ArrayList;

/** Rounded glass, a bounded scroll viewport and a source-anchored reveal. */
final class GlassDialog {
    private final Activity host;
    private final MagicUi ui;
    private final Rect origin;
    private String title = "", message = "";
    private View field, anchor;
    private final ArrayList<String> labels = new ArrayList<>();
    private final ArrayList<DialogInterface.OnClickListener> actions = new ArrayList<>();
    private final ArrayList<Integer> codes = new ArrayList<>();

    GlassDialog(Activity host, MagicUi ui) {
        this.host = host;
        this.ui = ui;
        origin = ui.actionOrigin();
    }

    GlassDialog setTitle(String value) { title = value; return this; }
    GlassDialog setMessage(String value) { message = value; return this; }
    GlassDialog setView(View value) { field = value; return this; }
    GlassDialog anchored(View value) { anchor = value; return this; }
    GlassDialog setPositiveButton(String label, DialogInterface.OnClickListener action) {
        return item(label, action, DialogInterface.BUTTON_POSITIVE);
    }
    GlassDialog setNegativeButton(String label, DialogInterface.OnClickListener action) {
        return item(label, action, DialogInterface.BUTTON_NEGATIVE);
    }
    GlassDialog setNeutralButton(String label, DialogInterface.OnClickListener action) {
        return item(label, action, DialogInterface.BUTTON_NEUTRAL);
    }
    GlassDialog item(String label, DialogInterface.OnClickListener action, int code) {
        labels.add(label); actions.add(action); codes.add(code);
        return this;
    }

    Dialog show() {
        MotionDialog dialog = new MotionDialog(host, ui);
        boolean options = message.isEmpty() && field == null && codes.stream().anyMatch(code -> code >= 0);
        dialog.contextual = anchor != null || options;
        dialog.origin = origin;
        if (anchor != null && anchor.isAttachedToWindow()) {
            int[] point = new int[2];
            anchor.getLocationOnScreen(point);
            dialog.origin = new Rect(point[0], point[1],
                point[0] + Math.round(anchor.getWidth() * anchor.getScaleX()),
                point[1] + Math.round(anchor.getHeight() * anchor.getScaleY()));
        }

        FrameLayout root = new FrameLayout(host) {
            @Override protected void onMeasure(int widthSpec, int heightSpec) {
                int width = MeasureSpec.getSize(widthSpec), height = MeasureSpec.getSize(heightSpec);
                setMeasuredDimension(width, height);
                dialog.barrier.measure(MeasureSpec.makeMeasureSpec(width, MeasureSpec.EXACTLY),
                    MeasureSpec.makeMeasureSpec(height, MeasureSpec.EXACTLY));
                int availableWidth = Math.max(1, width - getPaddingLeft() - getPaddingRight() - ui.dp(32));
                int availableHeight = Math.max(1, height - getPaddingTop() - getPaddingBottom() - ui.dp(32));
                dialog.panel.measure(MeasureSpec.makeMeasureSpec(availableWidth, MeasureSpec.AT_MOST),
                    MeasureSpec.makeMeasureSpec(availableHeight, MeasureSpec.AT_MOST));
            }

            @Override protected void onLayout(boolean changed, int left, int top, int right, int bottom) {
                dialog.barrier.layout(0, 0, getWidth(), getHeight());
                dialog.placePanel();
            }

            @Override protected boolean drawChild(Canvas canvas, View child, long drawingTime) {
                if (child == dialog.panel) dialog.shadow.drawShadowInParent(canvas, child);
                return super.drawChild(canvas, child, drawingTime);
            }
        };
        root.setBackgroundColor(Color.TRANSPARENT);
        root.setClipChildren(false);
        root.setClipToPadding(false);
        View barrier = new View(host);
        barrier.setBackgroundColor(ui.dark ? 0x55000000 : 0x18000000);
        barrier.setContentDescription("关闭菜单");
        barrier.setOnClickListener(view -> dialog.dismiss());
        root.addView(barrier, new FrameLayout.LayoutParams(-1, -1));

        LinearLayout body = ui.column();
        body.setClipChildren(true);
        body.setClipToPadding(true);
        body.setPadding(ui.dp(22), ui.dp(20), ui.dp(22), ui.dp(18));
        Surface background = new Surface(host, ui);
        ScrollView viewport = new ScrollView(host);
        viewport.setVerticalScrollBarEnabled(false);
        viewport.addView(body, new ScrollView.LayoutParams(-1, -2));
        GlassPanel panel = new GlassPanel(ui, dialog.contextual ? 320 : 420);
        panel.install(background, viewport);

        if (!title.isEmpty()) {
            TextView heading = ui.text(body, title, 21, true, ui.ink);
            heading.setHorizontallyScrolling(false);
            heading.setBreakStrategy(Layout.BREAK_STRATEGY_HIGH_QUALITY);
        }
        if (!message.isEmpty()) {
            TextView text = ui.text(body, message, 15, false, ui.muted);
            text.setHorizontallyScrolling(false);
            text.setBreakStrategy(Layout.BREAK_STRATEGY_HIGH_QUALITY);
            text.setTextIsSelectable(true);
            ui.space(body, 8);
        }
        if (field != null) {
            if (field.getParent() != null) ((ViewGroup) field.getParent()).removeView(field);
            field.setBackground(ui.material(ui.well, 18, .62f, 0));
            body.addView(field, new LinearLayout.LayoutParams(-1, -2));
            ui.space(body, 12);
        }
        for (int i = 0; i < labels.size(); i++) {
            final int index = i;
            Button button = ui.button(body, labels.get(i), false, () -> dialog.dismissThen(() -> {
                DialogInterface.OnClickListener action = actions.get(index);
                if (action != null) action.onClick(dialog, codes.get(index));
            }));
            button.setTextColor(codes.get(i) == DialogInterface.BUTTON_POSITIVE ? ui.accent : ui.ink);
            button.setGravity((dialog.contextual ? Gravity.START : Gravity.CENTER) | Gravity.CENTER_VERTICAL);
            button.setBackground(ui.material(ui.surface, 18, .46f, 0));
        }

        root.addView(panel, new FrameLayout.LayoutParams(-2, -2));
        panel.setOnClickListener(view -> {});
        dialog.panel = panel;
        dialog.barrier = barrier;
        dialog.root = root;
        dialog.background = background;
        dialog.contentViewport = viewport;
        dialog.shadow = new SoftSurface(ui, Color.TRANSPARENT, 32, 2);
        background.setAlpha(0);
        viewport.setAlpha(0);
        barrier.setAlpha(0);

        Window window = dialog.getWindow();
        window.setBackgroundDrawable(new ColorDrawable(Color.TRANSPARENT));
        window.setWindowAnimations(0);
        window.setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE);
        window.clearFlags(WindowManager.LayoutParams.FLAG_DIM_BEHIND);
        dialog.setContentView(root);
        dialog.setOnDismissListener(ignored -> {
            dialog.cancelMotion();
            background.clear();
        });
        root.setOnApplyWindowInsetsListener((view, insets) -> {
            int left, top, right, bottom;
            if (Build.VERSION.SDK_INT >= 30) {
                Insets safe = insets.getInsets(WindowInsets.Type.systemBars()
                    | WindowInsets.Type.displayCutout() | WindowInsets.Type.ime());
                left = safe.left; top = safe.top; right = safe.right; bottom = safe.bottom;
            } else {
                left = insets.getSystemWindowInsetLeft(); top = insets.getSystemWindowInsetTop();
                right = insets.getSystemWindowInsetRight(); bottom = insets.getSystemWindowInsetBottom();
            }
            root.setPadding(left, top, right, bottom);
            return insets;
        });
        if (Build.VERSION.SDK_INT >= 30) window.setDecorFitsSystemWindows(false);
        dialog.show();
        window.setLayout(-1, -1);
        if (Build.VERSION.SDK_INT >= 29) window.setNavigationBarContrastEnforced(false);
        window.setNavigationBarColor(Color.TRANSPARENT);
        window.setStatusBarColor(Color.TRANSPARENT);
        if (Build.VERSION.SDK_INT >= 30 && window.getInsetsController() != null) {
            window.getInsetsController().setSystemBarsAppearance(ui.dark ? 0 : 24, 24);
        }
        root.requestApplyInsets();
        panel.getViewTreeObserver().addOnPreDrawListener(new ViewTreeObserver.OnPreDrawListener() {
            @Override public boolean onPreDraw() {
                panel.getViewTreeObserver().removeOnPreDrawListener(this);
                background.captureBehind(host.getWindow().getDecorView());
                dialog.ready = true;
                dialog.prepareOrigin();
                dialog.applyProgress(0);
                dialog.animateTo(1);
                return true;
            }
        });
        return dialog;
    }

    private static final class MotionDialog extends Dialog {
        private final MagicUi ui;
        FrameLayout root;
        GlassPanel panel;
        View barrier, contentViewport;
        Surface background;
        SoftSurface shadow;
        Rect origin;
        boolean contextual, ready, closing;
        private ValueAnimator motion;
        private Runnable afterClose;
        private float progress, initialX = .94f, initialY = .94f;
        private float initialOffsetX, initialOffsetY;
        private final int[] rootPosition = new int[2];

        MotionDialog(Activity host, MagicUi ui) {
            super(host, android.R.style.Theme_Material_Light_NoActionBar);
            this.ui = ui;
        }

        void placePanel() {
            int width = panel.getMeasuredWidth(), height = panel.getMeasuredHeight(), gap = ui.dp(16);
            int minX = root.getPaddingLeft() + gap, minY = root.getPaddingTop() + gap;
            int maxX = root.getWidth() - root.getPaddingRight() - gap;
            int maxY = root.getHeight() - root.getPaddingBottom() - gap;
            int left = minX + Math.max(0, maxX - minX - width) / 2;
            int top = minY + Math.max(0, maxY - minY - height) / 2;
            root.getLocationOnScreen(rootPosition);
            if (contextual && origin != null) {
                left = Math.max(minX, Math.min(maxX - width, origin.right - rootPosition[0] - width));
                top = MotionMath.popupTop(origin.top - rootPosition[1], origin.bottom - rootPosition[1],
                    height, minY, maxY, ui.dp(8));
            }
            panel.layout(left, top, left + width, top + height);
            shadow.setBounds(0, 0, width, height);
            if (ready) {
                prepareOrigin();
                applyProgress(progress);
            }
        }

        void prepareOrigin() {
            if (origin == null) {
                initialOffsetX = initialOffsetY = 0;
                return;
            }
            root.getLocationOnScreen(rootPosition);
            initialX = MotionMath.clamp(origin.width() / (float) Math.max(1, panel.getWidth()), .22f, 1);
            initialY = MotionMath.clamp(origin.height() / (float) Math.max(1, panel.getHeight()), .16f, 1);
            float centerX = MotionMath.popupCenter(origin.exactCenterX() - rootPosition[0],
                panel.getWidth() * initialX / 2, root.getPaddingLeft() + ui.dp(16),
                root.getWidth() - root.getPaddingRight() - ui.dp(16));
            float centerY = MotionMath.popupCenter(origin.exactCenterY() - rootPosition[1],
                panel.getHeight() * initialY / 2, root.getPaddingTop() + ui.dp(16),
                root.getHeight() - root.getPaddingBottom() - ui.dp(16));
            initialOffsetX = centerX - panel.getLeft() - panel.getWidth() / 2f;
            initialOffsetY = centerY - panel.getTop() - panel.getHeight() / 2f;
        }

        void applyProgress(float value) {
            progress = MotionMath.clamp(value, 0, 1);
            panel.revealScale(initialX + (1 - initialX) * progress,
                initialY + (1 - initialY) * progress);
            panel.setTranslationX(initialOffsetX * (1 - progress));
            panel.setTranslationY(initialOffsetY * (1 - progress));
            background.setAlpha(progress);
            barrier.setAlpha(progress);
            contentViewport.setAlpha(MotionMath.clamp((progress - .35f) / .65f, 0, 1));
            if (Build.VERSION.SDK_INT >= 31) {
                float blur = ui.dp(6) * (1 - progress) * (1 - progress);
                contentViewport.setRenderEffect(blur > .1f
                    ? RenderEffect.createBlurEffect(blur, blur, Shader.TileMode.CLAMP) : null);
            }
            shadow.setAlpha(Math.round(255 * progress));
            background.invalidate();
            root.invalidate();
        }

        void animateTo(float target) {
            cancelMotion();
            if (!ValueAnimator.areAnimatorsEnabled()) {
                applyProgress(target);
                if (closing) completeClose();
                return;
            }
            ValueAnimator run = ValueAnimator.ofFloat(progress, target);
            motion = run;
            run.setDuration(Math.max(1, Math.round((closing ? 200 : 320) * Math.abs(target - progress))));
            run.setInterpolator(value -> MotionMath.ease(value));
            run.addUpdateListener(value -> applyProgress((float) value.getAnimatedValue()));
            run.addListener(new AnimatorListenerAdapter() {
                @Override public void onAnimationEnd(Animator animator) {
                    if (motion != animator) return;
                    motion = null;
                    if (closing) completeClose();
                }
            });
            run.start();
        }

        void cancelMotion() {
            ValueAnimator previous = motion;
            motion = null;
            if (previous != null) previous.cancel();
        }

        @Override public void dismiss() { dismissThen(null); }

        void dismissThen(Runnable after) {
            if (closing) return;
            closing = true;
            afterClose = after;
            if (!ready || !panel.isAttachedToWindow()) completeClose();
            else animateTo(0);
        }

        private void completeClose() {
            super.dismiss();
            Runnable action = afterClose;
            afterClose = null;
            if (action != null) action.run();
        }
    }

    private static final class Surface extends View {
        private final GlassRenderer glass;
        private final MagicUi ui;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
        private final RectF face = new RectF(), noLens = new RectF(-10, -10, -9, -9);
        private final Path clip = new Path();
        private final ViewTreeObserver.OnDrawListener sourceChanged = () -> {
            dirty = true;
            postInvalidateOnAnimation();
        };
        private View source;
        private ViewTreeObserver observer;
        private Bitmap image;
        private boolean dirty = true;
        private static final float BITMAP_SCALE = .5f;

        Surface(Activity activity, MagicUi ui) {
            super(activity);
            this.ui = ui;
            glass = new GlassRenderer(ui);
            setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
        }

        void captureBehind(View value) {
            if (source != value) {
                if (observer != null && observer.isAlive()) observer.removeOnDrawListener(sourceChanged);
                source = value;
                observer = source.getViewTreeObserver();
                observer.addOnDrawListener(sourceChanged);
            }
            dirty = true;
            invalidate();
        }

        void clear() {
            if (observer != null && observer.isAlive()) observer.removeOnDrawListener(sourceChanged);
            observer = null;
            source = null;
            image = null;
            glass.release();
        }

        private void captureBitmap() {
            int width = Math.max(1, (int) Math.ceil(getWidth() * BITMAP_SCALE));
            int height = Math.max(1, (int) Math.ceil(getHeight() * BITMAP_SCALE));
            if (image == null || image.getWidth() != width || image.getHeight() != height) {
                image = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888);
            }
            Canvas canvas = new Canvas(image);
            canvas.drawColor(ui.bg);
            int[] here = new int[2], there = new int[2];
            getLocationOnScreen(here);
            source.getLocationOnScreen(there);
            canvas.scale(BITMAP_SCALE, BITMAP_SCALE);
            canvas.translate(there[0] - here[0], there[1] - here[1]);
            source.draw(canvas);
            blur(image, 4);
            dirty = false;
        }

        @Override protected void onDraw(Canvas canvas) {
            face.set(0, 0, getWidth(), getHeight());
            if (source != null && glass.drawLive(canvas, source, this, face, ui.dp(32),
                noLens, 0, dirty, true)) {
                dirty = false;
                return;
            }
            if (source != null && (dirty || image == null)) captureBitmap();
            if (glass.drawPane(canvas, image, getWidth(), getHeight(), BITMAP_SCALE, ui.dp(32))) return;
            clip.reset();
            clip.addRoundRect(face, ui.dp(32), ui.dp(32), Path.Direction.CW);
            int save = canvas.save();
            canvas.clipPath(clip);
            paint.setShader(null);
            paint.setColor(Color.WHITE);
            if (image != null) canvas.drawBitmap(image, null, face, paint);
            paint.setColor(ui.dark ? 0xc9272931 : 0xaafffcff);
            canvas.drawPaint(paint);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(.5f * getResources().getDisplayMetrics().density);
            paint.setColor(ui.dark ? 0x668d96a6 : 0xc0ffffff);
            canvas.drawRoundRect(.5f, .5f, getWidth() - .5f, getHeight() - .5f,
                ui.dp(32), ui.dp(32), paint);
            paint.setStyle(Paint.Style.FILL);
            canvas.restoreToCount(save);
        }

        @Override protected void onDetachedFromWindow() {
            clear();
            super.onDetachedFromWindow();
        }

        // Compatible once-per-change blur for Android versions without RuntimeShader.
        static void blur(Bitmap bitmap, int radius) {
            int width = bitmap.getWidth(), height = bitmap.getHeight();
            int[] pixels = new int[width * height], scratch = new int[width * height];
            bitmap.getPixels(pixels, 0, width, 0, 0, width, height);
            for (int pass = 0; pass < 2; pass++) {
                for (int y = 0; y < height; y++) {
                    for (int x = 0; x < width; x++) {
                        int red = 0, green = 0, blue = 0, count = 0;
                        for (int k = -radius; k <= radius; k++) {
                            int xx = pass == 0 ? Math.max(0, Math.min(width - 1, x + k)) : x;
                            int yy = pass == 1 ? Math.max(0, Math.min(height - 1, y + k)) : y;
                            int color = pixels[yy * width + xx];
                            red += Color.red(color); green += Color.green(color); blue += Color.blue(color);
                            count++;
                        }
                        scratch[y * width + x] = Color.rgb(red / count, green / count, blue / count);
                    }
                }
                int[] swap = pixels; pixels = scratch; scratch = swap;
            }
            bitmap.setPixels(pixels, 0, width, 0, 0, width, height);
        }
    }
}
