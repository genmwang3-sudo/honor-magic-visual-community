package lab.magiccalendar;

import android.media.MediaCodec;
import android.media.MediaCodecInfo;
import android.media.MediaCodecList;
import android.media.MediaFormat;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.view.Surface;
import java.nio.ByteBuffer;
import java.util.Arrays;
import java.util.function.BiConsumer;
import java.util.function.Consumer;

/** Encodes the projection surface directly, without reading pixels back to the CPU. */
final class AvcCapture implements AutoCloseable {
    private static final String AVC = MediaFormat.MIMETYPE_VIDEO_AVC;
    private static final byte[] START_CODE = {0, 0, 0, 1};
    static final int MAX_BYTES = 1024 * 1024;
    final MediaCodec codec;
    final Surface surface;
    final int width, height, fps;
    private byte[] config = new byte[0];
    private boolean closed;

    static final class Packet {
        final byte[] data;
        final boolean key;
        final long timeUs;
        Packet(byte[] data, boolean key, long timeUs) {
            this.data = data;
            this.key = key;
            this.timeUs = timeUs;
        }
    }

    private AvcCapture(MediaCodec codec, Surface surface, int width, int height, int fps) {
        this.codec = codec;
        this.surface = surface;
        this.width = width;
        this.height = height;
        this.fps = fps;
    }

    static AvcCapture open(int displayWidth, int displayHeight, int side, int maxFps, Handler loop,
        BiConsumer<AvcCapture,Packet> onPacket, Consumer<AvcCapture> onError) {
        MediaCodecInfo[] codecs = new MediaCodecList(MediaCodecList.REGULAR_CODECS).getCodecInfos();
        for (int fps : new int[]{120, 60, 30}) {
            if (fps > maxFps) continue;
            for (int edge : new int[]{side, Math.min(side, 960), Math.min(side, 720)}) {
                double scale = Math.min(1.0, edge / (double) Math.max(displayWidth, displayHeight));
                for (MediaCodecInfo candidate : codecs) {
                    if (!candidate.isEncoder() || !hardware(candidate)) continue;
                    MediaCodec codec = null;
                    Surface surface = null;
                    try {
                        MediaCodecInfo.CodecCapabilities capabilities = candidate.getCapabilitiesForType(AVC);
                        if (Arrays.stream(capabilities.colorFormats).noneMatch(format -> format == MediaCodecInfo.CodecCapabilities.COLOR_FormatSurface)) continue;
                        MediaCodecInfo.VideoCapabilities video = capabilities.getVideoCapabilities();
                        int width = align(displayWidth * scale, video.getWidthAlignment());
                        int height = align(displayHeight * scale, video.getHeightAlignment());
                        if (!video.areSizeAndRateSupported(width, height, fps)) continue;
                        int bitrate = video.getBitrateRange().clamp(Math.max(1_800_000, (int) (width * height * fps * .15)));
                        MediaFormat format = MediaFormat.createVideoFormat(AVC, width, height);
                        format.setInteger(MediaFormat.KEY_COLOR_FORMAT, MediaCodecInfo.CodecCapabilities.COLOR_FormatSurface);
                        format.setInteger(MediaFormat.KEY_BIT_RATE, bitrate);
                        format.setInteger(MediaFormat.KEY_FRAME_RATE, fps);
                        format.setInteger(MediaFormat.KEY_I_FRAME_INTERVAL, 1);
                        format.setLong(MediaFormat.KEY_REPEAT_PREVIOUS_FRAME_AFTER, 750_000);
                        if (Build.VERSION.SDK_INT >= 29) {
                            format.setFloat(MediaFormat.KEY_MAX_FPS_TO_ENCODER, fps);
                            format.setInteger(MediaFormat.KEY_MAX_B_FRAMES, 0);
                        }
                        codec = MediaCodec.createByCodecName(candidate.getName());
                        AvcCapture[] current = new AvcCapture[1];
                        codec.setCallback(new MediaCodec.Callback() {
                            @Override public void onInputBufferAvailable(MediaCodec source, int id) { }
                            @Override public void onOutputFormatChanged(MediaCodec source, MediaFormat output) {
                                AvcCapture owner = current[0];
                                if (owner != null && !owner.closed)
                                    owner.config = join(copy(output.getByteBuffer("csd-0")), copy(output.getByteBuffer("csd-1")));
                            }
                            @Override public void onOutputBufferAvailable(MediaCodec source, int id, MediaCodec.BufferInfo info) {
                                AvcCapture owner = current[0];
                                if (owner == null || owner.closed) return;
                                try {
                                    Packet packet = owner.output(id, info);
                                    if (packet != null) onPacket.accept(owner, packet);
                                } catch (RuntimeException failure) { onError.accept(owner); }
                            }
                            @Override public void onError(MediaCodec source, MediaCodec.CodecException failure) {
                                if (current[0] != null && !current[0].closed) onError.accept(current[0]);
                            }
                        }, loop);
                        codec.configure(format, null, null, MediaCodec.CONFIGURE_FLAG_ENCODE);
                        surface = codec.createInputSurface();
                        current[0] = new AvcCapture(codec, surface, width, height, fps);
                        codec.start();
                        return current[0];
                    } catch (Exception unavailable) {
                        if (codec != null) codec.release();
                        if (surface != null) surface.release();
                    }
                }
            }
        }
        return null;
    }

    private static int align(double value, int alignment) {
        return Math.max(alignment, (int) (value / alignment) * alignment);
    }

    private static boolean hardware(MediaCodecInfo info) {
        if (Build.VERSION.SDK_INT >= 29) return info.isHardwareAccelerated() && !info.isAlias();
        String name = info.getName();
        return !name.startsWith("OMX.google.") && !name.startsWith("c2.android.");
    }

    private Packet output(int id, MediaCodec.BufferInfo info) {
        try {
            ByteBuffer bytes = codec.getOutputBuffer(id);
            if (bytes == null || info.size < 1 || info.size > MAX_BYTES) return null;
            bytes.position(info.offset).limit(info.offset + info.size);
            byte[] data = annexB(copy(bytes));
            if (data == null) return null;
            if ((info.flags & MediaCodec.BUFFER_FLAG_CODEC_CONFIG) != 0) {
                if (containsNal(data,7) && containsNal(data,8)) config = data;
                else if (!containsNal(config,7) || !containsNal(config,8)) config = join(config, data);
                return null;
            }
            boolean key = (info.flags & MediaCodec.BUFFER_FLAG_KEY_FRAME) != 0;
            if (key && (!containsNal(data,7) || !containsNal(data,8))) data = join(config, data);
            return data.length <= MAX_BYTES ? new Packet(data, key, Math.max(0,info.presentationTimeUs)) : null;
        } finally { codec.releaseOutputBuffer(id, false); }
    }

    private static boolean containsNal(byte[] data, int kind) {
        for (int i = 2; i + 1 < data.length; i++) {
            if (data[i - 2] == 0 && data[i - 1] == 0 && data[i] == 1 && (data[i + 1] & 31) == kind) return true;
        }
        return false;
    }

    private static byte[] annexB(byte[] data) {
        if (data.length < 4) return null;
        if (data[0] == 0 && data[1] == 0 && (data[2] == 1 || (data[2] == 0 && data[3] == 1))) return data;
        int offset = 0;
        while (offset + 4 <= data.length) {
            int size = ByteBuffer.wrap(data, offset, 4).getInt();
            if (size < 1 || size > data.length - offset - 4) return null;
            System.arraycopy(START_CODE, 0, data, offset, 4);
            offset += size + 4;
        }
        return offset == data.length ? data : null;
    }

    private static byte[] copy(ByteBuffer data) {
        if (data == null) return new byte[0];
        ByteBuffer view = data.duplicate();
        byte[] bytes = new byte[view.remaining()];
        view.get(bytes);
        return bytes;
    }

    private static byte[] join(byte[] left, byte[] right) {
        byte[] bytes = Arrays.copyOf(left, left.length + right.length);
        System.arraycopy(right, 0, bytes, left.length, right.length);
        return bytes;
    }

    void requestKeyFrame() {
        Bundle request = new Bundle();
        request.putInt(MediaCodec.PARAMETER_KEY_REQUEST_SYNC_FRAME, 0);
        try { codec.setParameters(request); }
        catch (IllegalArgumentException | IllegalStateException ignored) { }
    }

    @Override public void close() {
        if (closed) return;
        closed = true;
        try { codec.stop(); }
        finally { codec.release(); surface.release(); }
    }
}
