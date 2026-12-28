package lab.magiccalendar;

import android.graphics.*;
import android.view.*;
import android.widget.Button;

/** Event-driven Dock with a separate optical press and two spring lens scales. */
final class LiquidDock extends ViewGroup {
    private final MagicUi ui;
    private final SlidingPager pager;
    private final GlassRenderer glass;
    private final Button[] buttons = new Button[3];
    private final int[] buttonColors = new int[3];
    private final RectF lens = new RectF();
    private final RectF bar = new RectF();
    private final Path lensClip = new Path();
    private final int[] ownLocation = new int[2], sourceLocation = new int[2];
    private final int slop, margin;
    private final SpringMotion positionMotion, pressMotion, scaleXMotion, scaleYMotion;
    private final String[] labels = {"文件", "互联", "设备"};
    private final String[] icons = {"file", "grid", "device"};
    private SoftSurface shadow;
    private Bitmap backdrop;
    private Canvas capture;
    private boolean dirty = true, active = true, dragging, directLens;
    private int pointer = -1, origin, hover = -1;
    private float position, lift, lensScaleX = 1, lensScaleY = 1;
    private float downX, downY, grabOffset;
    private VelocityTracker velocity;

    LiquidDock(HomeActivity activity, MagicUi ui, SlidingPager pager) {
        super(activity);
        this.ui = ui;
        this.pager = pager;
        glass = new GlassRenderer(ui);
        slop = ViewConfiguration.get(activity).getScaledTouchSlop();
        margin = ui.dp(20);
        setWillNotDraw(false);
        setClipChildren(false);
        setClipToPadding(false);
        setElevation(0);
        positionMotion = new SpringMotion(0, 1000, 1, this::positionChanged);
        pressMotion = new SpringMotion(0, 1000, 1, value -> {
            lift = value;
            updateLens();
            invalidate();
        });
        scaleXMotion = new SpringMotion(1, 250, .6f, value -> {
            lensScaleX = value;
            updateLens();
            invalidate();
        });
        scaleYMotion = new SpringMotion(1, 250, .7f, value -> {
            lensScaleY = value;
            updateLens();
            invalidate();
        });
        for (int i = 0; i < buttons.length; i++) {
            final int index = i;
            Button button = ui.button(null, labels[i], false, () -> pager.settle(index));
            buttons[i] = button;
            button.setBackgroundColor(Color.TRANSPARENT);
            button.setStateListAnimator(null);
            button.setTextSize(12);
            button.setPadding(ui.dp(3), ui.dp(6), ui.dp(3), ui.dp(6));
            button.setMinWidth(0);
            button.setMinimumWidth(0);
            button.setMinHeight(ui.dp(62));
            button.setCompoundDrawablesWithIntrinsicBounds(
                null, ui.icon(icons[i], ui.muted, 26), null, null);
            button.setCompoundDrawablePadding(ui.dp(3));
            addView(button);
        }
        selected(0);
    }

    private boolean positionMotionRunning() { return positionMotion != null && positionMotion.running(); }

    void selected(int value) {
        if (pointer < 0 && !positionMotionRunning()) {
            directLens = false;
            positionMotion.snapTo(value);
        }
        for (int i = 0; i < buttons.length; i++) {
            buttons[i].setSelected(i == value);
            buttons[i].setContentDescription(labels[i] + (i == value ? "，当前页面" : ""));
        }
    }

    void position(float value) {
        if (!directLens) positionMotion.snapTo(value);
    }

    float lensPosition() { return position; }
    boolean hasRuntimeShader() { return glass.gpuAvailable(); }
    boolean shaderFailed() { return glass.shaderFailed(); }
    boolean usingLiveBackdrop() { return glass.liveDrawn(); }

    void setActive(boolean value) {
        active = value;
        if (!value) {
            cancelTouch();
            positionMotion.snapTo(pager.selected());
            pressMotion.snapTo(0);
            scaleXMotion.snapTo(1);
            scaleYMotion.snapTo(1);
            directLens = false;
            releaseCapture();
        } else {
            contentChanged();
        }
    }

    void contentChanged() {
        dirty = true;
        if (active) postInvalidateOnAnimation();
    }

    private void updateLens() {
        if (getWidth() == 0) return;
        float density = ui.a.getResources().getDisplayMetrics().density;
        float widthDp = Math.max(ui.dp(44), getWidth() - ui.dp(24)) / density;
        float overall = 1 + MotionMath.pressGrowth(widthDp) * MotionMath.clamp(lift, 0, 1);
        if (Math.abs(getScaleX() - overall) > .00001f) {
            setScaleX(overall);
            setScaleY(overall);
            dirty = true;
        }
        float gutter = ui.dp(12);
        float padding = ui.dp(4);
        float pitch = (getWidth() - 2 * gutter - 2 * padding) / buttons.length;
        bar.set(gutter, gutter, getWidth() - gutter, getHeight() - gutter);
        if (pitch <= 0 || positionMotion == null) return;
        float speed = Math.abs(positionMotion.velocity()) / 10;
        float stretchX = 1 / (1 - MotionMath.clamp(speed * .75f, 0, .18f));
        float stretchY = 1 - MotionMath.clamp(speed * .25f, 0, .07f);
        float halfWidth = pitch / 2 * lensScaleX * stretchX;
        float halfHeight = (bar.height() - 2 * padding) / 2 * lensScaleY * stretchY;
        halfWidth = Math.min(halfWidth, getWidth() / 2f - ui.dp(1));
        halfHeight = Math.min(halfHeight, getHeight() / 2f - ui.dp(1));
        float centerX = gutter + padding + pitch * (position + .5f);
        centerX = MotionMath.clamp(centerX, halfWidth + ui.dp(1),
            getWidth() - halfWidth - ui.dp(1));
        float centerY = getHeight() / 2f;
        lens.set(centerX - halfWidth, centerY - halfHeight,
            centerX + halfWidth, centerY + halfHeight);
        for (int i = 0; i < buttons.length; i++) {
            float weight = Math.max(0, 1 - Math.abs(i - position));
            int color = blend(ui.muted, ui.accent, weight);
            if (buttonColors[i] == color) continue;
            buttonColors[i] = color;
            buttons[i].setTextColor(color);
            android.graphics.drawable.Drawable icon = buttons[i].getCompoundDrawables()[1];
            if (icon != null) icon.setColorFilter(color, PorterDuff.Mode.SRC_IN);
        }
    }

    private static int blend(int from, int to, float fraction) {
        return Color.rgb(
            Math.round(Color.red(from) + (Color.red(to) - Color.red(from)) * fraction),
            Math.round(Color.green(from) + (Color.green(to) - Color.green(from)) * fraction),
            Math.round(Color.blue(from) + (Color.blue(to) - Color.blue(from)) * fraction));
    }

    @Override protected void onMeasure(int widthSpec, int heightSpec) {
        int width = Math.min(MeasureSpec.getSize(widthSpec), ui.dp(644));
        int padding = ui.dp(16);
        int cell = Math.max(1, (width - padding * 2) / buttons.length);
        int height = 0;
        for (Button button : buttons) {
            button.measure(MeasureSpec.makeMeasureSpec(cell, MeasureSpec.EXACTLY),
                MeasureSpec.makeMeasureSpec(0, MeasureSpec.UNSPECIFIED));
            height = Math.max(height, button.getMeasuredHeight());
        }
        setMeasuredDimension(width, height + padding * 2);
    }

    @Override protected void onLayout(boolean changed, int left, int top, int right, int bottom) {
        int padding = ui.dp(16);
        int span = getWidth() - padding * 2;
        for (int i = 0; i < buttons.length; i++) {
            buttons[i].layout(padding + span * i / buttons.length, padding,
                padding + span * (i + 1) / buttons.length, getHeight() - padding);
        }
        updateLens();
        if (changed) {
            shadow = new SoftSurface(ui, Color.TRANSPARENT,
                bar.height() / 2 / ui.a.getResources().getDisplayMetrics().density, 1);
            shadow.setBounds((int) bar.left, (int) bar.top, (int) bar.right, (int) bar.bottom);
            contentChanged();
        }
    }

    void drawShadowInParent(Canvas canvas) {
        if (shadow != null) shadow.drawShadowInParent(canvas, this);
    }

    private void captureBackdrop() {
        int width = Math.max(1, getWidth() + margin * 2);
        int height = Math.max(1, getHeight() + margin * 2);
        if (backdrop == null || backdrop.getWidth() != width || backdrop.getHeight() != height) {
            releaseCapture();
            backdrop = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888);
            capture = new Canvas(backdrop);
        }
        backdrop.eraseColor(ui.bg);
        getLocationInWindow(ownLocation);
        pager.getLocationInWindow(sourceLocation);
        int save = capture.save();
        capture.translate(margin, margin);
        capture.scale(1 / getScaleX(), 1 / getScaleY());
        capture.translate(sourceLocation[0] - ownLocation[0], sourceLocation[1] - ownLocation[1]);
        pager.draw(capture);
        capture.restoreToCount(save);
        dirty = false;
    }

    @Override protected void onDraw(Canvas canvas) {
        boolean live = active && glass.drawLive(canvas, pager, this, bar, margin,
            lens, lift, dirty, false);
        if (live) {
            dirty = false;
        } else {
            if (active && dirty && getWidth() > 0 && getHeight() > 0) captureBackdrop();
            glass.draw(canvas, backdrop, bar, 1, margin, lens, lift);
        }
    }

    @Override protected void dispatchDraw(Canvas canvas) {
        if (lift <= .001f) {
            super.dispatchDraw(canvas);
            return;
        }
        lensClip.reset();
        lensClip.addRoundRect(lens, lens.height() / 2, lens.height() / 2, Path.Direction.CW);
        int save = canvas.save();
        canvas.clipOutPath(lensClip);
        super.dispatchDraw(canvas);
        canvas.restoreToCount(save);
        save = canvas.save();
        canvas.clipPath(lensClip);
        float magnification = 1 + .20f * MotionMath.clamp(lift, 0, 1);
        canvas.scale(magnification, magnification, lens.centerX(), lens.centerY());
        super.dispatchDraw(canvas);
        canvas.restoreToCount(save);
    }

    private float slot(float x) {
        return (x - ui.dp(16)) / Math.max(1, (getWidth() - ui.dp(32)) / 3f) - .5f;
    }

    private void positionChanged(float value) {
        position = MotionMath.clamp(value, 0, 2);
        updateLens();
        invalidate();
        if (pointer < 0 && !positionMotion.running()) directLens = false;
    }

    private void liftTo(float target) {
        pressMotion.animateTo(target);
        // Catalog lens dimensions expand from 56 dp to 78 dp when held.
        float scale = 1 + (78f / 56 - 1) * target;
        scaleXMotion.animateTo(scale);
        scaleYMotion.animateTo(scale);
    }

    private void travelTo(float target) {
        directLens = true;
        positionMotion.animateTo(target);
    }

    @Override public boolean onInterceptTouchEvent(MotionEvent event) { return true; }

    @Override public boolean onTouchEvent(MotionEvent event) {
        int action = event.getActionMasked();
        if (action == MotionEvent.ACTION_DOWN) {
            cancelTouch();
            pointer = event.getPointerId(0);
            downX = event.getX();
            downY = event.getY();
            origin = pager.selected();
            hover = MotionMath.nearest(slot(downX), buttons.length);
            grabOffset = slot(downX) - hover;
            velocity = VelocityTracker.obtain();
            velocity.addMovement(event);
            pager.beginExternal();
            travelTo(hover);
            liftTo(1);
            getParent().requestDisallowInterceptTouchEvent(true);
            return true;
        }
        if (pointer < 0) return false;
        if (velocity != null) velocity.addMovement(event);
        int index = event.findPointerIndex(pointer);
        if (action == MotionEvent.ACTION_CANCEL || action == MotionEvent.ACTION_POINTER_DOWN || index < 0) {
            int target = origin;
            cancelTouch();
            travelTo(target);
            liftTo(0);
            pager.endExternal(target);
            return true;
        }
        if (action == MotionEvent.ACTION_MOVE) {
            float dx = event.getX(index) - downX, dy = event.getY(index) - downY;
            if (!dragging && (Math.abs(dx) > slop || Math.abs(dy) > slop)) dragging = true;
            if (dragging) {
                float value = MotionMath.clamp(slot(event.getX(index)) - grabOffset, 0, 2);
                positionMotion.animateTo(value);
                pager.externalPosition(value);
                int next = MotionMath.nearest(value, buttons.length);
                if (next != hover) {
                    hover = next;
                    performHapticFeedback(HapticFeedbackConstants.CLOCK_TICK);
                }
            }
            return true;
        }
        if (action == MotionEvent.ACTION_UP) {
            velocity.computeCurrentVelocity(1000);
            float speed = velocity.getXVelocity(pointer)
                / Math.max(1, (getWidth() - ui.dp(32)) / 3f);
            int target = dragging ? MotionMath.dockTarget(position, speed, buttons.length)
                : MotionMath.nearest(slot(event.getX(index)), buttons.length);
            if (Math.abs(event.getY(index) - downY) > getHeight() * 1.5f) target = origin;
            cancelTouch();
            travelTo(target);
            liftTo(0);
            performClick();
            pager.endExternal(target);
            return true;
        }
        return true;
    }

    @Override public boolean performClick() {
        super.performClick();
        return true;
    }

    private void cancelTouch() {
        pointer = -1;
        dragging = false;
        if (velocity != null) {
            velocity.recycle();
            velocity = null;
        }
    }

    private void releaseCapture() {
        glass.release();
        capture = null;
        backdrop = null;
        dirty = true;
    }

    @Override protected void onDetachedFromWindow() {
        setActive(false);
        super.onDetachedFromWindow();
    }
}
