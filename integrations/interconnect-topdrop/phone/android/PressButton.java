package lab.magiccalendar;

import android.graphics.*;
import android.view.MotionEvent;
import android.widget.Button;

/** Expanding spring press with a restrained, finger-following light reflection. */
class PressButton extends Button {
    private final MagicUi ui;
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path outline = new Path();
    private final Rect backgroundBounds = new Rect();
    private final Outline backgroundOutline = new Outline();
    private final SpringMotion motion;
    private float pressProgress;
    private float downX, downY, fingerX, fingerY, dragX, dragY;
    private float growth;
    private Shader reflection;

    PressButton(MagicUi ui) {
        super(ui.a);
        this.ui = ui;
        setStateListAnimator(null);
        setElevation(0);
        setTranslationZ(0);
        setBackgroundTintList(null);
        setDefaultFocusHighlightEnabled(false);
        setTextScaleX(1);
        motion = new SpringMotion(0, 1000, 1, value -> {
            pressProgress = value;
            applyPress();
        });
    }

    @Override public void setPressed(boolean pressed) {
        boolean changed = pressed != isPressed();
        super.setPressed(pressed);
        if (!changed || motion == null) return;
        if (pressed) {
            float side = Math.max(Math.max(getWidth(), getHeight()), ui.dp(44))
                / ui.a.getResources().getDisplayMetrics().density;
            growth = MotionMath.pressGrowth(side);
        }
        float target = pressed && isEnabled() ? 1 : 0;
        if (isAttachedToWindow()) motion.animateTo(target);
        else motion.snapTo(target);
    }

    @Override public boolean onTouchEvent(MotionEvent event) {
        if (event.getActionMasked() == MotionEvent.ACTION_DOWN) {
            downX = fingerX = event.getX();
            downY = fingerY = event.getY();
            dragX = dragY = 0;
            updateReflection();
        } else if (event.getActionMasked() == MotionEvent.ACTION_MOVE) {
            fingerX = event.getX();
            fingerY = event.getY();
            float limit = Math.max(1, Math.min(getWidth(), getHeight()));
            dragX = (float) (limit * Math.tanh(.05f * (fingerX - downX) / limit));
            dragY = (float) (limit * Math.tanh(.05f * (fingerY - downY) / limit));
            updateReflection();
            applyPress();
        }
        return super.onTouchEvent(event);
    }

    private void applyPress() {
        float progress = MotionMath.clamp(pressProgress, 0, 1);
        float scale = 1 + growth * progress;
        setScaleX(scale);
        setScaleY(scale);
        setTranslationX(dragX * progress);
        setTranslationY(dragY * progress);
        if(getBackground() instanceof GlassSurface)((GlassSurface)getBackground()).interaction(progress);
        invalidate();
        if (ui.a instanceof HomeActivity) ((HomeActivity) ui.a).refreshGlass();
    }

    private void updateReflection() {
        float radius = Math.max(1, Math.min(getWidth(), getHeight()) * 1.5f);
        reflection = new RadialGradient(fingerX, fingerY, radius,
            new int[]{0x26ffffff, 0x00ffffff}, null, Shader.TileMode.CLAMP);
    }

    private void updateOutline() {
        outline.reset();
        float radius = Math.min(ui.dp(24), getHeight() / 2f);
        backgroundOutline.setEmpty();
        if (getBackground() != null) getBackground().getOutline(backgroundOutline);
        if (backgroundOutline.getRect(backgroundBounds)) radius = backgroundOutline.getRadius();
        outline.addRoundRect(0, 0, getWidth(), getHeight(), radius, radius, Path.Direction.CW);
    }

    @Override protected void onSizeChanged(int width, int height, int oldWidth, int oldHeight) {
        super.onSizeChanged(width, height, oldWidth, oldHeight);
        updateOutline();
        fingerX = width / 2f;
        fingerY = height / 2f;
        updateReflection();
    }

    @Override protected void onDraw(Canvas canvas) {
        if (pressProgress > .001f) {
            updateOutline();
            int save = canvas.save();
            canvas.clipPath(outline);
            paint.setStyle(Paint.Style.FILL);
            paint.setShader(null);
            paint.setColor(Color.WHITE);
            paint.setAlpha(Math.round(255 * .08f * pressProgress));
            canvas.drawPaint(paint);
            paint.setShader(reflection);
            paint.setAlpha(Math.round(255 * pressProgress));
            canvas.drawPaint(paint);
            paint.setShader(null);
            canvas.restoreToCount(save);
        }
        super.onDraw(canvas);
        if (isFocused() && !isInTouchMode()) {
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(ui.dp(2));
            paint.setColor(ui.accent);
            float inset = ui.dp(2);
            float radius = Math.min(ui.dp(24), getHeight() / 2f);
            canvas.drawRoundRect(inset, inset, getWidth() - inset, getHeight() - inset,
                radius, radius, paint);
            paint.setStyle(Paint.Style.FILL);
        }
    }

    @Override protected void onDetachedFromWindow() {
        motion.snapTo(0);
        if(getBackground() instanceof GlassSurface)((GlassSurface)getBackground()).release();
        super.onDetachedFromWindow();
    }
}
