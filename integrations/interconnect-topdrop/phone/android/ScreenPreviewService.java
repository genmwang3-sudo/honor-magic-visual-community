package lab.magiccalendar;

import android.app.KeyguardManager;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.ServiceInfo;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.PixelFormat;
import android.graphics.Point;
import android.graphics.Rect;
import android.hardware.display.DisplayManager;
import android.hardware.display.VirtualDisplay;
import android.media.Image;
import android.media.ImageReader;
import android.media.projection.MediaProjection;
import android.media.projection.MediaProjectionManager;
import android.os.Build;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.IBinder;
import android.os.Looper;
import android.os.PowerManager;
import android.os.SystemClock;
import android.view.Display;
import android.view.WindowManager;
import org.json.JSONObject;
import javax.net.ssl.HttpsURLConnection;
import java.io.BufferedInputStream;
import java.io.ByteArrayOutputStream;
import java.io.DataOutputStream;
import java.nio.ByteBuffer;
import java.util.HashSet;
import java.util.Set;
import java.util.UUID;
import java.util.concurrent.ArrayBlockingQueue;
import java.util.concurrent.TimeUnit;
import java.util.function.Consumer;

/** A user-approved display capture with one replaceable frame waiting for the network. */
public final class ScreenPreviewService extends Service {
    static final String STOP = "lab.magiccalendar.STOP_SCREEN_PREVIEW";
    static final int DEFAULT_FPS = 60;
    private static final int JPEG_FPS = 15;
    private static final int NOTIFICATION = 7044;
    private static final int MAX_JPEG = 400 * 1024;
    private static final String CHANNEL = "screen-preview";
    private static final Handler main = new Handler(Looper.getMainLooper());
    private static final Set<Consumer<String>> listeners = new HashSet<>();
    private static String status = "等待开始";
    private static volatile ScreenPreviewService running;

    private HandlerThread captureThread;
    private Handler capture;
    private Thread uploadThread;
    private volatile HttpsURLConnection videoLink;
    private volatile boolean stopping, requestControl;
    private volatile InputLink input;
    private boolean registeredOff, streaming, captureSizeConfirmed, video, needsKey;
    private boolean started, supportsInput, inputFailed, contentVisible = true;
    private final Runnable accessibilityChanged = this::reconcileInput;
    private AvcCapture encoder;
    private MediaProjection projection;
    private VirtualDisplay virtualDisplay;
    private ImageReader images;
    private JSONObject target;
    private String binding, session;
    private int longest, interval, density, viewport, requestedFps;
    private volatile int configuredFps;
    private volatile Geometry geometry;
    private Bitmap padded, clipped;
    private Canvas clipCanvas;
    private Rect clipBounds;
    private ByteBuffer staging;
    private final ByteArrayOutputStream jpeg = new ByteArrayOutputStream(64 * 1024);
    private final ArrayBlockingQueue<Frame> frames = new ArrayBlockingQueue<>(12);
    private final Runnable captureNext = this::readFrame;
    private final BroadcastReceiver screenOff = new BroadcastReceiver() {
        @Override public void onReceive(Context context, Intent intent) { finish("屏幕关闭，投屏已结束"); }
    };

    private static final class Geometry {
        final int viewport, width, height, rotation;
        final Point touchBounds;

        Geometry(int viewport, int width, int height, int rotation, Point touchBounds) {
            this.viewport = viewport;
            this.width = width;
            this.height = height;
            this.rotation = rotation;
            this.touchBounds = touchBounds;
        }
    }

    private static final class InputLink {
        volatile boolean ready, cancelled;
    }

    private static final class Frame {
        final Geometry geometry;
        final byte[] bytes;
        final int width, height;
        final long timeUs;
        final boolean key;

        Frame(Geometry geometry, byte[] bytes) {
            this(geometry, bytes, 0, 0, 0, false);
        }
        Frame(Geometry geometry, byte[] bytes, int width, int height, long timeUs, boolean key) {
            this.geometry=geometry;this.bytes=bytes;this.width=width;this.height=height;this.timeUs=timeUs;this.key=key;
        }
    }

    static boolean active() { return running != null; }
    static boolean controlRequested() {
        ScreenPreviewService service = running;
        return service != null && service.requestControl;
    }
    static String controlStatus() {
        ScreenPreviewService service = running;
        if (service == null || !service.requestControl) return "";
        if (!CastAccessibilityService.available()) return "等待无障碍授权";
        if (!service.started) return "正在连接电脑…";
        if (!service.supportsInput) return "请更新电脑接收端";
        Geometry layout = service.geometry;
        if (layout == null) return "等待投屏画面";
        if (layout.touchBounds == null) return "请重新投屏并选择整个屏幕";
        if (service.inputFailed) return "控制连接中断 · 请重新开启";
        return service.inputReady() ? "已开启" : "正在连接键鼠…";
    }
    static void setControl(boolean enabled) {
        ScreenPreviewService service = running;
        if (service == null) return;
        service.requestControl = enabled;
        service.inputFailed = false;
        service.reconcileInput();
    }
    static void listen(Consumer<String> listener) { listeners.add(listener); listener.accept(status); }
    static void unlisten(Consumer<String> listener) { listeners.remove(listener); }

    private static void publish(String value) {
        status = value;
        for (Consumer<String> listener : new HashSet<>(listeners)) listener.accept(value);
    }

    @Override public IBinder onBind(Intent intent) { return null; }

    @Override public int onStartCommand(Intent intent, int flags, int id) {
        if (intent == null || STOP.equals(intent.getAction())) {
            finish("投屏已结束");
            return START_NOT_STICKY;
        }
        if (active() || stopping) return START_NOT_STICKY;
        binding = intent.getStringExtra("binding");
        if (binding == null || binding.isEmpty()) { stopSelf(); return START_NOT_STICKY; }
        longest = Math.max(480, Math.min(1280, intent.getIntExtra("size", 960)));
        requestedFps = intent.getIntExtra("fps", DEFAULT_FPS);
        if (requestedFps != 30 && requestedFps != 60 && requestedFps != 120) requestedFps = DEFAULT_FPS;
        interval = (1000 + JPEG_FPS - 1) / JPEG_FPS;
        requestControl = intent.getBooleanExtra("control", false);
        density = getResources().getDisplayMetrics().densityDpi;
        session = UUID.randomUUID().toString();
        try {
            Notification notification = notification();
            if (Build.VERSION.SDK_INT >= 29) startForeground(NOTIFICATION, notification, ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION);
            else startForeground(NOTIFICATION, notification);
            Intent consent = Build.VERSION.SDK_INT >= 33 ? intent.getParcelableExtra("consent", Intent.class) : intent.getParcelableExtra("consent");
            if (consent == null) throw new SecurityException("missing screen consent");
            projection = getSystemService(MediaProjectionManager.class).getMediaProjection(intent.getIntExtra("result", 0), consent);
            if (projection == null) throw new SecurityException("screen consent rejected");
            running = this;
            CastAccessibilityService.listen(accessibilityChanged);
            publish("正在连接电脑…");
            IntentFilter filter = new IntentFilter(Intent.ACTION_SCREEN_OFF);
            if (Build.VERSION.SDK_INT >= 33) registerReceiver(screenOff, filter, Context.RECEIVER_NOT_EXPORTED);
            else registerReceiver(screenOff, filter);
            registeredOff = true;
            captureThread = new HandlerThread("screen-preview");
            captureThread.start();
            capture = new Handler(captureThread.getLooper());
            projection.registerCallback(new MediaProjection.Callback() {
                @Override public void onStop() { main.post(() -> finish("系统已结束投屏")); }
                @Override public void onCapturedContentResize(int width, int height) {
                    if (virtualDisplay != null && !stopping) {
                        captureSizeConfirmed = true;
                        resizeSafely(width, height);
                    }
                }
                @Override public void onCapturedContentVisibilityChanged(boolean visible) {
                    main.post(() -> {
                        contentVisible = visible;
                        reportCast();
                    });
                }
            }, capture);
            capture.post(this::startSession);
        } catch (Exception unavailable) { finish("未能启动屏幕共享"); }
        return START_NOT_STICKY;
    }

    private Notification notification() {
        NotificationManager manager = getSystemService(NotificationManager.class);
        manager.createNotificationChannel(new NotificationChannel(CHANNEL, "屏幕投送", NotificationManager.IMPORTANCE_LOW));
        PendingIntent stop = PendingIntent.getService(this, 0, new Intent(this, ScreenPreviewService.class).setAction(STOP), PendingIntent.FLAG_IMMUTABLE);
        PendingIntent open = PendingIntent.getActivity(this, 0, new Intent(this, HomeActivity.class).putExtra("page", "cast"), PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
        int glyph = getResources().getIdentifier("ic_cast", "drawable", getPackageName());
        return new Notification.Builder(this, CHANNEL).setSmallIcon(glyph)
            .setContentTitle(canControl() ? "互联正在投屏 · 已允许电脑控制" : "互联正在投屏")
            .setContentText("点击停止可结束屏幕共享").setOngoing(true).setOnlyAlertOnce(true)
            .setContentIntent(open).addAction(new Notification.Action.Builder(null, "停止", stop).build()).build();
    }

    private Display phoneDisplay() {
        return getSystemService(DisplayManager.class).getDisplay(Display.DEFAULT_DISPLAY);
    }

    private void startSession() {
        if (stopping) return;
        try {
            target = CompanionClient.currentTarget(this, binding);
            Display screen = phoneDisplay();
            Point size = new Point();
            screen.getRealSize(size);
            encoder = openVideo(size.x, size.y, screen);
            JSONObject reply = CompanionClient.send(target, "cast/start", new JSONObject().put("session", session)
                .put("stream", true).put("control", requestControl).put("liveControl", true)
                .put("avc", encoder != null).put("fps", encoder == null ? JPEG_FPS : encoder.fps));
            streaming = reply.optBoolean("stream");
            video = streaming && encoder != null && reply.optBoolean("avc");
            if (!video && encoder != null) { encoder.close(); encoder = null; }
            configuredFps = video ? encoder.fps : streaming ? JPEG_FPS : 4;
            boolean negotiatedInput = streaming && (reply.optBoolean("liveControl") || reply.optBoolean("control"));
            if (!streaming) interval = Math.max(250, interval);
            if (stopping) return;
            resize(size.x, size.y, true);
            uploadThread = new Thread(this::upload, "cast-upload");
            uploadThread.start();
            main.post(() -> {
                if (stopping) return;
                started = true;
                supportsInput = negotiatedInput;
                reconcileInput();
            });
            if (!video) capture.post(captureNext);
        } catch (Exception failure) { main.post(() -> finish(CompanionClient.describe(failure))); }
    }

    private AvcCapture openVideo(int width, int height, Display screen) {
        Display.Mode activeMode = screen.getMode();
        float fastest = activeMode.getRefreshRate();
        for (Display.Mode mode : screen.getSupportedModes()) {
            if (mode.getPhysicalWidth() == activeMode.getPhysicalWidth() && mode.getPhysicalHeight() == activeMode.getPhysicalHeight())
                fastest = Math.max(fastest, mode.getRefreshRate());
        }
        return AvcCapture.open(width, height, longest, Math.min(requestedFps, Math.round(fastest)), capture, this::videoFrame,
            failed -> { if (failed == encoder && !stopping) main.post(() -> finish("手机视频编码器已停止")); });
    }

    private String castStatus() {
        String format = video ? "H.264 · " : "兼容模式 · ";
        return "正在投屏 · " + format + configuredFps + " 帧目标" + (canControl() ? " · 可控制" : "");
    }

    private boolean inputReady() {
        InputLink link = input;
        return link != null && link.ready && !link.cancelled;
    }

    private boolean canControl() {
        Geometry layout = geometry;
        return requestControl && inputReady() && CastAccessibilityService.available() && layout != null && layout.touchBounds != null;
    }

    private void reportCast() {
        if (stopping || !started) return;
        publish(contentVisible ? castStatus() : "所选画面不可见");
        getSystemService(NotificationManager.class).notify(NOTIFICATION, notification());
    }

    private void reconcileInput() {
        if (stopping) return;
        if (!requestControl || !CastAccessibilityService.available()) {
            if (input != null) input.cancelled = true;
            inputFailed = false;
        } else if (started && supportsInput && input == null && !inputFailed) {
            InputLink link = new InputLink();
            input = link;
            new Thread(() -> readInput(link), "cast-input").start();
        }
        reportCast();
    }

    @Override public void onConfigurationChanged(android.content.res.Configuration configuration) {
        super.onConfigurationChanged(configuration);
        if (Build.VERSION.SDK_INT >= 34 || stopping || capture == null) return;
        capture.post(() -> {
            Display screen = phoneDisplay();
            if (screen == null || stopping || virtualDisplay == null) return;
            Point size = new Point();
            screen.getRealSize(size);
            resizeSafely(size.x, size.y);
        });
    }

    private void resizeSafely(int width, int height) {
        try { resize(width, height, false); }
        catch (RuntimeException failure) { main.post(() -> finish("无法调整投屏尺寸")); }
    }

    private void resize(int width, int height, boolean create) {
        if (width <= 0 || height <= 0) return;
        Display screen = phoneDisplay();
        Point actual = new Point();
        screen.getRealSize(actual);
        Point touchBounds = (Build.VERSION.SDK_INT < 34 || captureSizeConfirmed) &&
            fullDisplaySize(screen, actual, width, height) ? actual : null;
        int rotation = screen.getRotation();
        if (!create && geometry != null && geometry.width == width && geometry.height == height
            && geometry.rotation == rotation && java.util.Objects.equals(geometry.touchBounds, touchBounds)) return;
        if (video) {
            AvcCapture previous = encoder;
            if (!create && (geometry == null || geometry.width != width || geometry.height != height)) {
                encoder = openVideo(width, height, screen);
                if (encoder == null) { encoder = previous; throw new IllegalStateException("no encoder for rotated display"); }
            }
            if (create) {
                virtualDisplay = projection.createVirtualDisplay("Interconnect Screen", encoder.width, encoder.height, density,
                    DisplayManager.VIRTUAL_DISPLAY_FLAG_AUTO_MIRROR, encoder.surface, null, capture);
                if (virtualDisplay == null) throw new IllegalStateException("no display");
            } else if (previous != encoder) {
                try {
                    virtualDisplay.resize(encoder.width, encoder.height, density);
                    virtualDisplay.setSurface(encoder.surface);
                } finally { previous.close(); }
            }
            configuredFps=encoder.fps;
            frames.clear();
            geometry=new Geometry(++viewport,width,height,rotation,touchBounds);
            main.post(this::reportCast);
            needsKey=true;
            encoder.requestKeyFrame();
            return;
        }
        double scale = Math.min(1.0, longest / (double) Math.max(width, height));
        int w = Math.max(16, (int) Math.round(width * scale));
        int h = Math.max(16, (int) Math.round(height * scale));
        if (images == null || images.getWidth() != w || images.getHeight() != h) {
            ImageReader next = ImageReader.newInstance(w, h, PixelFormat.RGBA_8888, 3);
            try {
                if (create) {
                    virtualDisplay = projection.createVirtualDisplay("Interconnect Screen", w, h, density,
                        DisplayManager.VIRTUAL_DISPLAY_FLAG_AUTO_MIRROR, next.getSurface(), null, capture);
                    if (virtualDisplay == null) throw new IllegalStateException("no display");
                } else {
                    virtualDisplay.resize(w, h, density);
                    virtualDisplay.setSurface(next.getSurface());
                }
            } catch (RuntimeException failure) {
                next.close();
                throw failure;
            }
            if (images != null) images.close();
            images = next;
            releaseEncoder();
        } else {
            try (Image previous = images.acquireLatestImage()) { }
        }
        frames.clear();
        geometry = new Geometry(++viewport, width, height, rotation, touchBounds);
        main.post(this::reportCast);
    }

    private boolean fullDisplaySize(Display screen, Point actual, int width, int height) {
        if (actual.x == width && actual.y == height) return true;
        if (Build.VERSION.SDK_INT < 30) return false;
        try {
            WindowManager windows = createDisplayContext(screen).getSystemService(WindowManager.class);
            if (windows == null) return false;
            Rect bounds = windows.getMaximumWindowMetrics().getBounds();
            return bounds.width() == width && bounds.height() == height;
        } catch (RuntimeException unavailable) {
            return false;
        }
    }

    private void videoFrame(AvcCapture source, AvcCapture.Packet packet) {
        if (stopping || source != encoder || geometry == null) return;
        Geometry layout = geometry;
        Display screen = phoneDisplay();
        if (screen == null) return;
        if (screen.getRotation() != layout.rotation) {
            Point real = new Point();
            screen.getRealSize(real);
            if (Build.VERSION.SDK_INT < 34 || (layout.touchBounds != null && real.equals(layout.touchBounds)))
                resizeSafely(real.x, real.y);
            return;
        }
        if (needsKey && !packet.key) return;
        Frame frame = new Frame(layout,packet.data,source.width,source.height,packet.timeUs,packet.key);
        if (frames.offer(frame)) { needsKey=false; return; }
        frames.clear();
        if (packet.key) frames.offer(frame);
        else { needsKey=true; source.requestKeyFrame(); }
    }

    private void readFrame() {
        if (stopping) return;
        long started = SystemClock.elapsedRealtime();
        try {
            if (!binding.equals(SyncEngine.get(this).state().binding)) throw new SecurityException("pair changed");
            Geometry source = geometry;
            Display screen = phoneDisplay();
            if (source != null && screen != null && source.rotation != screen.getRotation()) {
                Point size = new Point();
                screen.getRealSize(size);
                if (Build.VERSION.SDK_INT < 34 || (source.touchBounds != null && size.equals(source.touchBounds))) {
                    resize(size.x, size.y, false);
                }
                source = geometry;
            }
            try (Image image = images == null ? null : images.acquireLatestImage()) {
                if (image != null && source != null && screen != null && source.rotation == screen.getRotation()) {
                    byte[] encoded = encode(image);
                    if (encoded != null) {
                        frames.poll();
                        frames.offer(new Frame(source, encoded));
                    }
                }
            }
            if (!stopping) capture.postDelayed(captureNext, Math.max(5, interval - (SystemClock.elapsedRealtime() - started)));
        } catch (Exception failure) { main.post(() -> finish(CompanionClient.describe(failure))); }
    }

    private void upload() {
        HttpsURLConnection connection = null;
        try {
            Frame last = null;
            DataOutputStream output = null;
            while (!stopping) {
                Frame current = frames.poll(1400, TimeUnit.MILLISECONDS);
                if (current != null) last = current;
                if (!binding.equals(SyncEngine.get(this).state().binding)) throw new SecurityException("pair changed");
                if (last == null || stopping || last.geometry != geometry) continue;
                if (!streaming) {
                    CompanionClient.frame(target, session, last.bytes);
                    continue;
                }
                if (output == null) {
                    connection = CompanionClient.castLink(target, "stream");
                    videoLink = connection;
                    output = CompanionClient.startFrames(connection, session, video);
                }
                if (video && current == null) {
                    output.writeLong(0);
                    output.writeLong(0);
                    output.writeLong(0);
                    output.flush();
                    continue;
                }
                output.writeInt(last.bytes.length);
                output.writeInt(last.geometry.touchBounds == null ? 0 : last.geometry.viewport);
                if (video) {
                    output.writeShort(last.width);
                    output.writeShort(last.height);
                    output.writeInt(last.key ? 1 : 0);
                    output.writeLong(last.timeUs);
                }
                output.write(last.bytes);
                output.flush();
            }
        } catch (Exception failure) {
            if (!stopping) main.post(() -> finish(CompanionClient.describe(failure)));
        } finally {
            if (connection != null) connection.disconnect();
            videoLink = null;
        }
    }

    private boolean unlocked() {
        return getSystemService(PowerManager.class).isInteractive() && !getSystemService(KeyguardManager.class).isKeyguardLocked();
    }

    private Point validateInput(InputLink link, int forViewport) {
        Geometry current = geometry;
        if (!readsInput(link) || !link.ready || !contentVisible || !CastAccessibilityService.available() || !unlocked()
            || current == null || current.touchBounds == null || forViewport != current.viewport
            || !binding.equals(SyncEngine.get(this).state().binding)) return null;
        Display screen = phoneDisplay();
        Point size = new Point();
        if (screen == null || current.rotation != screen.getRotation()) return null;
        screen.getRealSize(size);
        return size.equals(current.touchBounds) ? size : null;
    }

    private boolean readsInput(InputLink link) {
        return !stopping && requestControl && input == link && !link.cancelled;
    }

    private void readInput(InputLink link) {
        byte[] line = new byte[4096];
        for (int attempt = 0; attempt < 2 && readsInput(link); attempt++) {
            HttpsURLConnection connection = null;
            try {
                connection = CompanionClient.castLink(target, "input");
                try (BufferedInputStream commands = CompanionClient.openCastInput(connection, session)) {
                    if (!readsInput(link)) break;
                    link.ready = true;
                    main.post(this::reportCast);
                    while (readsInput(link)) {
                        JSONObject command = CompanionClient.readCastCommand(commands, line);
                        int forViewport = command.optInt("viewport", 0);
                        if (forViewport > 0 && readsInput(link))
                            CastAccessibilityService.submit(command, () -> validateInput(link, forViewport));
                    }
                }
            } catch (Exception ignored) {
            } finally {
                link.ready = false;
                main.post(this::reportCast);
                if (connection != null) connection.disconnect();
            }
            if (readsInput(link)) SystemClock.sleep(220);
        }
        main.post(() -> {
            if (input != link) return;
            inputFailed = readsInput(link);
            input = null;
            reconcileInput();
        });
    }

    private byte[] encode(Image image) {
        Image.Plane plane = image.getPlanes()[0];
        int width = image.getWidth(), height = image.getHeight(), stride = plane.getRowStride() / 4;
        if (plane.getPixelStride() != 4 || stride < width) return null;
        ByteBuffer pixels = plane.getBuffer();
        int length = stride * height * 4;
        if (pixels.remaining() < length) {
            if (staging == null || staging.capacity() < length) staging = ByteBuffer.allocateDirect(length);
            staging.clear();
            staging.put(pixels);
            staging.position(0).limit(length);
            pixels = staging;
        }
        if (padded == null || padded.getWidth() != stride || padded.getHeight() != height) {
            if (padded != null) padded.recycle();
            if (clipped != null) clipped.recycle();
            padded = Bitmap.createBitmap(stride, height, Bitmap.Config.ARGB_8888);
            padded.setHasAlpha(false);
            clipped = width == stride ? null : Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888);
            if(clipped != null) clipped.setHasAlpha(false);
            clipCanvas = clipped == null ? null : new Canvas(clipped);
            clipBounds = clipped == null ? null : new Rect(0, 0, width, height);
        }
        padded.copyPixelsFromBuffer(pixels);
        Bitmap frame = padded;
        if (clipped != null) {
            clipped.eraseColor(Color.BLACK);
            clipCanvas.drawBitmap(padded, clipBounds, clipBounds, null);
            frame = clipped;
        }
        jpeg.reset();
        frame.compress(Bitmap.CompressFormat.JPEG, 64, jpeg);
        if (jpeg.size() > MAX_JPEG) {
            jpeg.reset();
            frame.compress(Bitmap.CompressFormat.JPEG, 44, jpeg);
        }
        return jpeg.size() > 0 && jpeg.size() <= MAX_JPEG ? jpeg.toByteArray() : null;
    }

    private void releaseEncoder() {
        if (padded != null) padded.recycle();
        if (clipped != null) clipped.recycle();
        padded = clipped = null;
        clipCanvas = null;
        clipBounds = null;
        staging = null;
    }

    private void finish(String value) {
        if (stopping) return;
        stopping = true;
        if (running == this) running = null;
        if (input != null) input.cancelled = true;
        publish(value);
        stopForeground(STOP_FOREGROUND_REMOVE);
        stopSelf();
    }

    @Override public void onDestroy() {
        if (!stopping) {
            stopping = true;
            if (running == this) running = null;
            if (input != null) input.cancelled = true;
            publish("投屏已结束");
        }
        CastAccessibilityService.unlisten(accessibilityChanged);
        if (registeredOff) unregisterReceiver(screenOff);
        frames.clear();
        if (uploadThread != null) uploadThread.interrupt();
        if (capture != null) {
            capture.removeCallbacks(captureNext);
            capture.post(() -> {
                if (virtualDisplay != null) virtualDisplay.release();
                if (images != null) images.close();
                if (encoder != null) encoder.close();
                releaseEncoder();
                if (projection != null) projection.stop();
                try {
                    if (target != null) {
                        HttpsURLConnection stop = CompanionClient.castLink(target, "stop");
                        PinnedClient.exchange(stop, new JSONObject().put("session",session).toString().getBytes(java.nio.charset.StandardCharsets.UTF_8),
                            "application/json", java.util.Collections.emptyMap(), 1024);
                    }
                } catch (Exception ignored) { }
                HttpsURLConnection video = videoLink;
                if (video != null) video.disconnect();
                captureThread.quitSafely();
            });
        } else if (projection != null) projection.stop();
        super.onDestroy();
    }
}
