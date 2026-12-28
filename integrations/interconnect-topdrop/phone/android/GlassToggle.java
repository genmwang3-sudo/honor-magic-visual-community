package lab.magiccalendar;

import android.graphics.Color;
import android.graphics.drawable.StateListDrawable;
import android.text.TextUtils;
import android.widget.Switch;

/** Native switch semantics with refractive track and thumb materials. */
final class GlassToggle extends Switch {
    private final GlassSurface off, on, thumb;

    GlassToggle(MagicUi ui) {
        super(ui.a);
        setThumbTintList(null);
        setTrackTintList(null);
        setShowText(false);
        setSplitTrack(false);
        setSwitchMinWidth(ui.dp(52));
        setSwitchPadding(ui.dp(12));
        setMaxLines(2);
        setEllipsize(TextUtils.TruncateAt.END);
        setTypeface(android.graphics.Typeface.create("sans-serif",android.graphics.Typeface.NORMAL));
        setTextScaleX(1);
        off = ui.material(ui.well, 18, .62f, 0).intrinsic(52, 32);
        on = ui.material(0xff087ff5, 18, .82f, 0).intrinsic(52, 32);
        thumb = ui.material(Color.WHITE, 18, .82f, 0).intrinsic(28, 28);
        StateListDrawable track = new StateListDrawable();
        track.addState(new int[]{android.R.attr.state_checked}, on);
        track.addState(new int[]{}, off);
        setTrackDrawable(track);
        setThumbDrawable(thumb);
    }

    void releaseGlass() {
        off.release();
        on.release();
        thumb.release();
    }

    @Override protected void onDetachedFromWindow() {
        releaseGlass();
        super.onDetachedFromWindow();
    }
}
