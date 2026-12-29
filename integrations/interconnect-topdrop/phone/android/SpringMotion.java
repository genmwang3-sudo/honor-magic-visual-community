package lab.magiccalendar;

import android.animation.ValueAnimator;
import android.view.Choreographer;

/**
 * Event-driven driver for the Backdrop-style spring parameters.
 * Kyant0/AndroidLiquidGlass is credited in the APK notices.
 */
final class SpringMotion implements Choreographer.FrameCallback {
    interface Listener {
        void changed(float value);
    }

    private final DampedSpring spring;
    private final Listener listener;
    private boolean running;
    private long lastFrame;

    SpringMotion(float initial, float stiffness, float dampingRatio, Listener listener) {
        spring = new DampedSpring(initial, stiffness, dampingRatio);
        this.listener = listener;
    }

    float value() { return spring.value(); }
    float velocity() { return spring.velocity(); }
    boolean running() { return running; }

    void animateTo(float target) {
        if (!ValueAnimator.areAnimatorsEnabled()) {
            snapTo(target);
            return;
        }
        spring.target(target);
        if (spring.settled()) {
            snapTo(target);
            return;
        }
        if (!running) {
            running = true;
            lastFrame = 0;
            Choreographer.getInstance().postFrameCallback(this);
        }
    }

    void snapTo(float value) {
        cancel();
        spring.snapTo(value);
        listener.changed(value);
    }

    void cancel() {
        if (running) Choreographer.getInstance().removeFrameCallback(this);
        running = false;
        lastFrame = 0;
    }

    @Override public void doFrame(long frameTimeNanos) {
        if (!running) return;
        if (lastFrame != 0) spring.advance((frameTimeNanos - lastFrame) / 1_000_000_000.0);
        lastFrame = frameTimeNanos;
        if (spring.settled()) {
            running = false;
            lastFrame = 0;
            spring.snapTo(spring.target());
        }
        listener.changed(spring.value());
        if (running && lastFrame != 0) Choreographer.getInstance().postFrameCallback(this);
    }
}
