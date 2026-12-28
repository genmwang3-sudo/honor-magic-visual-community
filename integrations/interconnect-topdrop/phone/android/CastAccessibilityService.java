package lab.magiccalendar;

import android.accessibilityservice.AccessibilityService;
import android.accessibilityservice.GestureDescription;
import android.accessibilityservice.InputMethod;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.graphics.Path;
import android.graphics.Point;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.provider.Settings;
import android.text.InputType;
import android.view.KeyEvent;
import android.view.accessibility.AccessibilityEvent;
import android.view.inputmethod.EditorInfo;
import org.json.JSONArray;
import org.json.JSONObject;
import java.util.ArrayDeque;
import java.util.HashSet;
import java.util.Set;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.function.Supplier;

/** System-bound service. Jobs are accepted only while the owning cast confirms their screen geometry. */
public final class CastAccessibilityService extends AccessibilityService {
    private static volatile CastAccessibilityService instance;
    private static final Set<Runnable> listeners = new HashSet<>();
    private final Handler main = new Handler(Looper.getMainLooper());
    private final ArrayDeque<Job> pending = new ArrayDeque<>();
    private final AtomicInteger waiting = new AtomicInteger();
    private boolean sendingGesture;

    private static final class Job {
        final JSONObject command;
        final Supplier<Point> activeScreen;
        final long arrival = SystemClock.elapsedRealtime();

        Job(JSONObject command, Supplier<Point> activeScreen) {
            this.command = command;
            this.activeScreen = activeScreen;
        }
    }

    static boolean available() { return instance != null; }
    static boolean enabled(Context context) {
        if (available()) return true;
        String enabled = Settings.Secure.getString(context.getContentResolver(), Settings.Secure.ENABLED_ACCESSIBILITY_SERVICES);
        if (enabled == null) return false;
        ComponentName component = new ComponentName(context, CastAccessibilityService.class);
        for (String name : enabled.split(":")) {
            if (component.equals(ComponentName.unflattenFromString(name))) return true;
        }
        return false;
    }
    static Intent settingsIntent(Context context) {
        return new Intent("android.settings.ACCESSIBILITY_DETAILS_SETTINGS")
            .putExtra(Intent.EXTRA_COMPONENT_NAME, new ComponentName(context, CastAccessibilityService.class).flattenToString());
    }
    static void listen(Runnable listener) { listeners.add(listener); listener.run(); }
    static void unlisten(Runnable listener) { listeners.remove(listener); }

    private static void changed() {
        for (Runnable listener : new HashSet<>(listeners)) listener.run();
    }

    static void submit(JSONObject command, Supplier<Point> activeScreen) {
        CastAccessibilityService active = instance;
        if (active == null) return;
        if (active.waiting.incrementAndGet() > 20) {
            active.waiting.decrementAndGet();
            return;
        }
        Job job = new Job(command, activeScreen);
        active.main.post(() -> {
            active.pending.addLast(job);
            active.next();
        });
    }

    @Override protected void onServiceConnected() {
        instance = this;
        changed();
    }
    @Override public void onAccessibilityEvent(AccessibilityEvent event) { }
    @Override public void onInterrupt() { clearPending(); }

    @Override public boolean onUnbind(Intent intent) {
        disconnect();
        return super.onUnbind(intent);
    }

    @Override public void onDestroy() {
        disconnect();
        super.onDestroy();
    }

    private void disconnect() {
        if (instance == this) {
            instance = null;
            changed();
        }
        clearPending();
    }

    private void clearPending() {
        waiting.addAndGet(-pending.size());
        pending.clear();
    }

    private void next() {
        if (sendingGesture) return;
        while (!pending.isEmpty()) {
            Job job = pending.removeFirst();
            waiting.decrementAndGet();
            if (instance != this || SystemClock.elapsedRealtime() - job.arrival > 1300) continue;
            try {
                Point bounds = job.activeScreen.get();
                if (bounds == null) continue;
                String kind = job.command.optString("kind");
                if ("pointer".equals(kind) && gesture(job.command, bounds)) return;
                if (Build.VERSION.SDK_INT >= 33 && ("text".equals(kind) || "key".equals(kind))) sendToEditor(job.command);
            } catch (RuntimeException ignored) { }
        }
    }

    private boolean gesture(JSONObject command, Point bounds) {
        JSONArray points = command.optJSONArray("points");
        int duration = command.optInt("duration", -1);
        if (points == null || points.length() < 1 || points.length() > 32 || duration < 40 || duration > 700) return false;
        Path path = new Path();
        for (int i = 0; i < points.length(); i++) {
            JSONArray point = points.optJSONArray(i);
            if (point == null || point.length() != 2) return false;
            double x = point.optDouble(0), y = point.optDouble(1);
            if (!Double.isFinite(x) || !Double.isFinite(y) || x < 0 || x > 1 || y < 0 || y > 1) return false;
            float px = (float) (x * (bounds.x - 1)), py = (float) (y * (bounds.y - 1));
            if (i == 0) {
                path.moveTo(px, py);
                if (points.length() == 1) path.lineTo(px, py);
            }
            else path.lineTo(px, py);
        }
        GestureDescription input = new GestureDescription.Builder()
            .addStroke(new GestureDescription.StrokeDescription(path, 0, duration)).build();
        sendingGesture = dispatchGesture(input, new GestureResultCallback() {
            @Override public void onCompleted(GestureDescription gesture) { resume(); }
            @Override public void onCancelled(GestureDescription gesture) { resume(); }
            private void resume() {
                sendingGesture = false;
                next();
            }
        }, main);
        return sendingGesture;
    }

    private void sendToEditor(JSONObject command) {
        InputMethod method = getInputMethod();
        if (method == null || !method.getCurrentInputStarted()) return;
        EditorInfo editor = method.getCurrentInputEditorInfo();
        InputMethod.AccessibilityInputConnection input = method.getCurrentInputConnection();
        if (editor == null || input == null || editor.inputType == InputType.TYPE_NULL || isProtectedEditor(editor.inputType)) return;
        if ("text".equals(command.optString("kind"))) {
            String text = command.optString("text");
            if (!text.isEmpty() && text.length() <= 256) input.commitText(text, 1, null);
            return;
        }
        int key = switch (command.optString("key")) {
            case "Backspace" -> KeyEvent.KEYCODE_DEL;
            case "Delete" -> KeyEvent.KEYCODE_FORWARD_DEL;
            case "Enter" -> KeyEvent.KEYCODE_ENTER;
            case "ArrowLeft" -> KeyEvent.KEYCODE_DPAD_LEFT;
            case "ArrowRight" -> KeyEvent.KEYCODE_DPAD_RIGHT;
            case "ArrowUp" -> KeyEvent.KEYCODE_DPAD_UP;
            case "ArrowDown" -> KeyEvent.KEYCODE_DPAD_DOWN;
            case "Home" -> KeyEvent.KEYCODE_MOVE_HOME;
            case "End" -> KeyEvent.KEYCODE_MOVE_END;
            case "Tab" -> KeyEvent.KEYCODE_TAB;
            default -> KeyEvent.KEYCODE_UNKNOWN;
        };
        if (key == KeyEvent.KEYCODE_UNKNOWN) return;
        if (key == KeyEvent.KEYCODE_ENTER && (editor.imeOptions & EditorInfo.IME_FLAG_NO_ENTER_ACTION) == 0) {
            int action = editor.imeOptions & EditorInfo.IME_MASK_ACTION;
            if (action >= EditorInfo.IME_ACTION_GO && action <= EditorInfo.IME_ACTION_PREVIOUS) {
                input.performEditorAction(action);
                return;
            }
        }
        input.sendKeyEvent(new KeyEvent(KeyEvent.ACTION_DOWN, key));
        input.sendKeyEvent(new KeyEvent(KeyEvent.ACTION_UP, key));
    }

    private static boolean isProtectedEditor(int inputType) {
        int kind = inputType & InputType.TYPE_MASK_CLASS;
        int variation = inputType & InputType.TYPE_MASK_VARIATION;
        return (kind == InputType.TYPE_CLASS_NUMBER && variation == InputType.TYPE_NUMBER_VARIATION_PASSWORD)
            || (kind == InputType.TYPE_CLASS_TEXT && (variation == InputType.TYPE_TEXT_VARIATION_PASSWORD
            || variation == InputType.TYPE_TEXT_VARIATION_VISIBLE_PASSWORD || variation == InputType.TYPE_TEXT_VARIATION_WEB_PASSWORD));
    }
}
