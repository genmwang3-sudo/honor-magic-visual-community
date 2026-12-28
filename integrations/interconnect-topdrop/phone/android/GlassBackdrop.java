package lab.magiccalendar;

import android.graphics.Canvas;
import android.graphics.Matrix;
import android.graphics.drawable.Drawable;
import android.view.View;
import android.view.ViewGroup;

/** Internal controls share the nearest background plane, without replaying sibling content. */
final class GlassBackdrop {
    private GlassBackdrop() {}

    static View materialSource(View owner) {
        for (android.view.ViewParent parent = owner.getParent(); parent instanceof View;
             parent = parent.getParent()) {
            View candidate = (View) parent;
            if (candidate instanceof GlassPanel || candidate.getBackground() != null) return candidate;
        }
        return owner.getRootView();
    }

    static void drawLayer(Canvas canvas, View source) {
        if (source instanceof GlassPanel) {
            ((GlassPanel) source).drawGlassBackground(canvas);
            return;
        }
        Drawable background = source.getBackground();
        if (background instanceof GlassSurface) ((GlassSurface) background).drawBackdrop(canvas);
        else if (background != null) background.draw(canvas);
    }

    /** Local ancestry cancels page motion without screen-coordinate roundoff. */
    static void toOwner(View source, View owner, Matrix result, Matrix step) {
        result.reset();
        View child = owner;
        while (child != source) {
            if (!(child.getParent() instanceof View)) throw new IllegalArgumentException("Missing material ancestor");
            View parent = (View) child.getParent();
            step.set(child.getMatrix());
            step.postTranslate(child.getLeft() - parent.getScrollX(), child.getTop() - parent.getScrollY());
            result.postConcat(step);
            child = parent;
        }
        if (!result.invert(step)) throw new IllegalStateException("Glass transform is singular");
        result.set(step);
    }

    /** Hidden Dock pages retain caches; leaving the app explicitly releases them. */
    static void releaseTree(View view) {
        if (view == null) return;
        if (view.getBackground() instanceof GlassSurface) ((GlassSurface) view.getBackground()).release();
        if (view instanceof GlassToggle) ((GlassToggle) view).releaseGlass();
        if (view instanceof ViewGroup) {
            ViewGroup parent = (ViewGroup) view;
            for (int i = 0; i < parent.getChildCount(); i++) releaseTree(parent.getChildAt(i));
        }
    }
}
