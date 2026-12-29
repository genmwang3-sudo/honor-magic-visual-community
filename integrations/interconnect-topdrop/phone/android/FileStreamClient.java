package lab.magiccalendar;

import org.json.JSONArray;
import org.json.JSONObject;
import javax.net.ssl.HttpsURLConnection;
import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.io.RandomAccessFile;
import java.nio.charset.StandardCharsets;
import java.util.Timer;
import java.util.TimerTask;
import java.util.UUID;
import java.util.Collections;
import java.util.HashMap;
import java.util.Map;
import java.security.MessageDigest;

/** The binary body never passes through a whole-file byte array. Control messages remain small JSON. */
final class FileStreamClient {
    static final String STREAM = "files-stream-v2", LEGACY = "files-chunk-v1";
    static final long CHECKPOINT = 8L * 1024 * 1024, MAX_FILE = 10L * 1024 * 1024 * 1024;
    static final long LEGACY_MAX_FILE = 256L * 1024 * 1024;
    static final int STREAM_TIMEOUT_MS=2*60*60*1000, FINALIZE_TIMEOUT_MS=30*60*1000, IDLE_TIMEOUT_MS=60000;
    private long maximumPeerFile=LEGACY_MAX_FILE;
    long maximumFileBytes(){return maximumPeerFile;}
    static final int BUFFER = 64 * 1024, CHUNK = 1024 * 1024;
    interface Link { HttpsURLConnection open(String route) throws Exception; }
    interface Observer {
        boolean cancelled();
        void progress(long offset);
        void checkpoint(long offset) throws Exception;
        default void phase(String text){}
    }
    private final Link link;
    FileStreamClient(Link link) { this.link = link; }

    JSONObject post(String route, JSONObject value) throws Exception {
        HttpsURLConnection c = link.open(route);
        try { writeJson(c, value); return readJson(c); }
        finally { c.disconnect(); }
    }
    long begin(JSONObject job) throws Exception {
        String id = job.getString("transferId"), hash = job.getString("sha256");
        long size = job.getLong("size");
        JSONObject request = new JSONObject().put("transferId", id).put("name", job.getString("name")).put("size", size).put("sha256", hash);
        JSONObject begin = post("/v1/files/begin", request);
        long offset = begin.getLong("offset");
        validate(id, size, hash, offset);
        if (!id.equals(begin.getString("transferId")) || size != begin.getLong("size") || !hash.equals(begin.getString("sha256")))
            throw new IOException("电脑返回无效进度");
        return offset;
    }
    void complete(JSONObject job) throws Exception {complete(job,new Observer(){public boolean cancelled(){return false;}public void progress(long offset){}public void checkpoint(long offset){}});}
    void complete(JSONObject job, Observer observer) throws Exception {
        String id = job.getString("transferId");
        observer.phase("电脑正在校验并保存文件…");
        HttpsURLConnection c=link.open("/v1/files/complete");
        JSONObject done;
        try(Flight flight=new Flight(c,observer,FINALIZE_TIMEOUT_MS,FINALIZE_TIMEOUT_MS)){
            writeJson(c,new JSONObject().put("transferId",id));done=readJson(c);flight.check();
        }finally{c.disconnect();}
        if (!done.getBoolean("complete") || done.getLong("size") != job.getLong("size") ||
            !job.getString("sha256").equals(done.getString("sha256")) || !id.equals(done.getString("transferId")))
            throw new IOException("电脑最终确认校验失败");
    }

    boolean negotiate() throws Exception {
        JSONObject request = new JSONObject().put("protocols", new JSONArray().put(STREAM).put(LEGACY));
        HttpsURLConnection c = link.open("/v1/files/capabilities");
        try {
            writeJson(c, request);
            JSONObject result = readJson(c);
            String mode = result.getString("protocol");
            long declared=result.optLong("maxFileBytes",LEGACY_MAX_FILE);
            if(declared<=0)throw new IOException("电脑返回无效文件上限");
            maximumPeerFile=Math.min(MAX_FILE,declared);
            if (mode.equals(LEGACY)) return false;
            if (mode.equals(STREAM) && result.getLong("checkpointBytes") == CHECKPOINT) return true;
            throw new IOException("电脑返回了未知传输协议");
        } catch (PinnedClient.HttpFailure e) {
            // 0.3.6 explicitly rejects this authenticated route with this exact pair.
            if (e.status == 404 && "unsupported_route".equals(e.code)) {maximumPeerFile=LEGACY_MAX_FILE;return false;}
            throw e;
        } finally { c.disconnect(); }
    }

    private static void writeJson(HttpsURLConnection c, JSONObject value) throws Exception {
        byte[] bytes = value.toString().getBytes(StandardCharsets.UTF_8);
        c.setRequestProperty("Content-Type", "application/json");
        c.setFixedLengthStreamingMode(bytes.length);
        try (OutputStream out = c.getOutputStream()) { out.write(bytes); }
    }
    private static JSONObject readJson(HttpsURLConnection c) throws Exception {
        PinnedClient.requireSuccess(c);
        return new JSONObject(new String(PinnedClient.readLimited(c.getInputStream(), 65536), StandardCharsets.UTF_8));
    }
    private static void validate(String id, long size, String hash, long offset) throws IOException {
        if (!UUID.fromString(id).toString().equalsIgnoreCase(id) || !hash.matches("[0-9a-f]{64}") ||
            size < 0 || size > MAX_FILE || offset < 0 || offset > size) throw new IOException("文件传输参数无效");
    }

    // HttpURLConnection has a read timeout but no write timeout. One daemon timer exists only while
    // this body is active, so a stalled write or a user pause can close its own connection.
    private static final class Flight implements AutoCloseable {
        final Timer timer = new Timer("Magic file timeout", true);
        final long started = System.nanoTime();
        final Observer observer;
        volatile long last = started;
        volatile String failure;
        Flight(HttpsURLConnection c, Observer observer) {
            this(c,observer,IDLE_TIMEOUT_MS,STREAM_TIMEOUT_MS);
        }
        Flight(HttpsURLConnection c, Observer observer, int idleMs, int totalMs) {
            this.observer = observer;
            c.setReadTimeout(idleMs);
            timer.schedule(new TimerTask() {
                @Override public void run() {
                    long now = System.nanoTime();
                    if (observer.cancelled()) failure = "传输已暂停";
                    else if (now - last > idleMs*1_000_000L || now - started > totalMs*1_000_000L) failure = "传输超时，请重试";
                    if (failure != null) { timer.cancel(); c.disconnect(); }
                }
            }, 1000, 1000);
        }
        void check() throws IOException {
            if (observer.cancelled()) throw new IOException("传输已暂停");
            if (failure != null) throw new IOException(failure);
        }
        void progressed(long offset) throws IOException {
            last = System.nanoTime();
            check();
            observer.progress(offset);
        }
        @Override public void close() { timer.cancel(); }
    }

    void upload(boolean stream, JSONObject meta, File file, long offset, Observer observer) throws Exception {
        String id = meta.getString("transferId"), hash = meta.getString("sha256");
        long size = meta.getLong("size");
        validate(id, size, hash, offset);
        if (offset == size) return; // The regular complete request still verifies the entire file.
        if (!stream) { uploadChunks(id, file, offset, size, observer); return; }
        HttpsURLConnection c = link.open("/v2/files/upload/" + id);
        try (Flight flight = new Flight(c, observer); RandomAccessFile source = new RandomAccessFile(file, "r")) {
            flight.check();
            if (source.length() != size) throw new IOException("发送缓存大小有变化");
            source.seek(offset);
            c.setRequestProperty("Content-Type", "application/octet-stream");
            c.setRequestProperty("X-Offset", Long.toString(offset));
            c.setFixedLengthStreamingMode(size - offset);
            byte[] bytes = new byte[BUFFER];
            long cursor = offset;
            try (OutputStream out = c.getOutputStream()) {
                while (cursor < size) {
                    flight.check();
                    int count = (int)Math.min(bytes.length, size - cursor);
                    source.readFully(bytes, 0, count);
                    out.write(bytes, 0, count);
                    cursor += count;
                    flight.progressed(cursor);
                }
            }
            JSONObject receipt = readJson(c);
            flight.check();
            if (!id.equals(receipt.getString("transferId")) || size != receipt.getLong("offset") ||
                size != receipt.getLong("size") || !hash.equals(receipt.getString("sha256")))
                throw new IOException("电脑返回的传输进度无效");
        } finally { c.disconnect(); }
    }

    private void uploadChunks(String id, File file, long offset, long size, Observer observer) throws Exception {
        try (RandomAccessFile in = new RandomAccessFile(file, "r")) {
            while (offset < size) {
                if (observer.cancelled()) throw new IOException("传输已暂停");
                byte[] bytes = new byte[(int)Math.min(CHUNK, size-offset)];
                in.seek(offset);
                in.readFully(bytes);
                Map<String,String> headers = new HashMap<>();
                headers.put("X-Offset", Long.toString(offset));
                headers.put("X-Chunk-SHA256", PinnedClient.hex(MessageDigest.getInstance("SHA-256").digest(bytes)));
                PinnedClient.RawResponse response = PinnedClient.exchange(link.open("/v1/files/chunk/" + id),
                    bytes, "application/octet-stream", headers, 65536);
                long next = new JSONObject(new String(response.bytes, StandardCharsets.UTF_8)).getLong("offset");
                if (next < offset + bytes.length || next > size) throw new IOException("电脑分块确认无效");
                offset = next;
                observer.progress(offset);
            }
        }
    }
    PinnedClient.RawResponse readChunk(String id, long offset) throws Exception {
        JSONObject body = new JSONObject().put("transferId", id).put("offset", offset);
        return PinnedClient.exchange(link.open("/v1/files/download"), body.toString().getBytes(StandardCharsets.UTF_8),
            "application/json", Collections.emptyMap(), CHUNK);
    }
    private void downloadChunks(String id, File file, long offset, long size, Observer observer) throws Exception {
        try (RandomAccessFile out = new RandomAccessFile(file, "rw")) {
            if (out.length() < offset) throw new IOException("已确认的数据缺失，请重新选择文件");
            out.setLength(offset);
            out.seek(offset);
            while (offset < size) {
                if (observer.cancelled()) throw new IOException("传输已暂停");
                PinnedClient.RawResponse response = readChunk(id, offset);
                String digest = PinnedClient.hex(MessageDigest.getInstance("SHA-256").digest(response.bytes));
                if (response.bytes.length != Math.min(CHUNK, size-offset) || !Long.toString(offset).equals(response.offset) || !digest.equals(response.digest))
                    throw new IOException("接收分块校验失败");
                out.write(response.bytes);
                out.getFD().sync();
                offset += response.bytes.length;
                observer.checkpoint(offset);
                observer.progress(offset);
            }
        }
    }
    static void checkSpace(File directory,long needed) throws IOException {
        if(needed<0||directory.getUsableSpace()<needed+256L*1024*1024)throw new IOException("手机空间不足，请预留文件大小及 256 MiB 空间");
    }
    static String hashFile(File file) throws Exception {return hashFile(file,null);}
    static String hashFile(File file,Observer observer) throws Exception {
        MessageDigest digest = MessageDigest.getInstance("SHA-256");
        try (InputStream in = new FileInputStream(file)) {
            byte[] buffer = new byte[BUFFER];
            int count;
            while ((count = in.read(buffer)) != -1) {if(observer!=null&&observer.cancelled())throw new IOException("校验已暂停");digest.update(buffer, 0, count);}
        }
        return PinnedClient.hex(digest.digest());
    }
    void download(boolean stream, JSONObject meta, File file, long offset, Observer observer) throws Exception {
        checkSpace(file.getParentFile(),Math.max(0,meta.getLong("size")-offset));
        downloadBody(stream, meta, file, offset, observer);
        if (observer.cancelled()) throw new IOException("传输已暂停");
        observer.phase("正在校验完整文件…");
        if (file.length() != meta.getLong("size") || !hashFile(file,observer).equals(meta.getString("sha256"))) {
            observer.checkpoint(0);
            throw new IOException("完整文件校验失败，下次接收将从头开始");
        }
    }
    private void downloadBody(boolean stream, JSONObject meta, File file, long offset, Observer observer) throws Exception {
        String id = meta.getString("transferId"), hash = meta.getString("sha256");
        long size = meta.getLong("size");
        validate(id, size, hash, offset);
        if (!stream) { downloadChunks(id, file, offset, size, observer); return; }
        HttpsURLConnection c = link.open("/v2/files/download");
        try (Flight flight = new Flight(c, observer); RandomAccessFile out = new RandomAccessFile(file, "rw")) {
            flight.check();
            if (out.length() < offset) throw new IOException("已确认的数据缺失，请重新选择文件");
            c.setRequestProperty("Accept-Encoding", "identity");
            writeJson(c, new JSONObject().put("transferId", id).put("offset", offset));
            PinnedClient.requireSuccess(c);
            if (!id.equals(c.getHeaderField("X-Transfer-Id")) || !hash.equals(c.getHeaderField("X-File-SHA256")) ||
                !Long.toString(size).equals(c.getHeaderField("X-File-Size")) || !Long.toString(offset).equals(c.getHeaderField("X-Offset")) ||
                !"application/octet-stream".equalsIgnoreCase(c.getContentType()) || c.getContentLengthLong() != size - offset)
                throw new IOException("电脑返回的文件信息与接收任务不一致");
            out.setLength(offset);
            out.seek(offset);
            long cursor = offset;
            try (InputStream in = c.getInputStream()) {
                byte[] bytes = new byte[BUFFER];
                while (cursor < size) {
                    flight.check();
                    int limit = (int)Math.min(bytes.length, Math.min(size - cursor, CHECKPOINT - cursor % CHECKPOINT));
                    int count = in.read(bytes, 0, limit);
                    if (count <= 0) throw new IOException("文件传输提前结束");
                    out.write(bytes, 0, count);
                    cursor += count;
                    if (cursor % CHECKPOINT == 0 || cursor == size) {
                        out.getFD().sync();
                        observer.checkpoint(cursor);
                    }
                    flight.progressed(cursor);
                }
                if (in.read() != -1) throw new IOException("文件超出声明的大小");
            }
            flight.check();
        } finally { c.disconnect(); }
    }
}
