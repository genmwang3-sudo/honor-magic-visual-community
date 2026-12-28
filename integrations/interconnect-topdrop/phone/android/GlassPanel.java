package lab.magiccalendar;

import android.graphics.*;
import android.view.*;
import android.widget.FrameLayout;
import android.widget.ScrollView;

/** A bounded viewport clips content independently of the exterior shadow. */
final class GlassPanel extends FrameLayout {
    private final MagicUi ui;
    private final int desiredWidth;
    private final Path clip = new Path();
    private ScrollView viewport;
    private View glass;

    GlassPanel(MagicUi ui, int desiredWidthDp) {
        super(ui.a);
        this.ui = ui;
        desiredWidth = ui.dp(desiredWidthDp);
        setClipChildren(true);
        setClipToPadding(true);
        setClipToOutline(true);
        setOutlineProvider(new ViewOutlineProvider() {
            @Override public void getOutline(View view, Outline outline) {
                outline.setRoundRect(0, 0, view.getWidth(), view.getHeight(), ui.dp(32));
            }
        });
    }

    void install(View glass, ScrollView viewport) {
        this.glass = glass;
        this.viewport = viewport;
        viewport.setClipChildren(true);
        viewport.setVerticalScrollBarEnabled(false);
        viewport.setHorizontalScrollBarEnabled(false);
        viewport.setClipToPadding(true);
        viewport.setFillViewport(false);
        addView(glass, new LayoutParams(-1, -1));
        addView(viewport, new LayoutParams(-1, -1));
    }

    /** Internal controls sample the existing glass plane without replaying the menu content. */
    void drawGlassBackground(Canvas canvas) { if (glass != null) glass.draw(canvas); }

    /** Morph the shell without stretching glyphs or changing text layout. */
    void revealScale(float horizontal, float vertical) {
        float x = Math.max(.01f, horizontal), y = Math.max(.01f, vertical);
        setPivotX(getWidth() / 2f);
        setPivotY(getHeight() / 2f);
        setScaleX(x);
        setScaleY(y);
        viewport.setPivotX(getWidth() / 2f);
        viewport.setPivotY(getHeight() / 2f);
        viewport.setScaleX(1 / x);
        viewport.setScaleY(1 / y);
    }

    @Override protected void onMeasure(int widthSpec, int heightSpec) {
        int availableWidth = MeasureSpec.getMode(widthSpec) == MeasureSpec.UNSPECIFIED
            ? desiredWidth : MeasureSpec.getSize(widthSpec);
        int width = Math.max(1, Math.min(desiredWidth, availableWidth));
        int availableHeight = MeasureSpec.getSize(heightSpec);
        int heightLimit = Math.max(1, Math.round(availableHeight * .86f));
        viewport.measure(MeasureSpec.makeMeasureSpec(width, MeasureSpec.EXACTLY),
            MeasureSpec.makeMeasureSpec(heightLimit, MeasureSpec.AT_MOST));
        int height = Math.min(heightLimit, viewport.getMeasuredHeight());
        setMeasuredDimension(width, height);
        // Re-measure with the final viewport size so ScrollView owns the overflow.
        viewport.measure(MeasureSpec.makeMeasureSpec(width, MeasureSpec.EXACTLY),
            MeasureSpec.makeMeasureSpec(height, MeasureSpec.EXACTLY));
        glass.measure(MeasureSpec.makeMeasureSpec(width, MeasureSpec.EXACTLY),
            MeasureSpec.makeMeasureSpec(height, MeasureSpec.EXACTLY));
    }

    @Override protected void onLayout(boolean changed, int left, int top, int right, int bottom) {
        glass.layout(0, 0, getMeasuredWidth(), getMeasuredHeight());
        viewport.layout(0, 0, getMeasuredWidth(), getMeasuredHeight());
        clip.reset();
        clip.addRoundRect(0, 0, getWidth(), getHeight(), ui.dp(32), ui.dp(32), Path.Direction.CW);
    }

    @Override protected void dispatchDraw(Canvas canvas) {
        int save = canvas.save();
        canvas.clipPath(clip);
        super.dispatchDraw(canvas);
        canvas.restoreToCount(save);
    }
}
