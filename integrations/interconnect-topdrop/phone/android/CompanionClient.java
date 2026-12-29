package lab.magiccalendar;

import android.content.Context;
import android.content.pm.PackageManager;
import android.os.Build;
import org.json.JSONObject;
import java.io.IOException;
import java.io.BufferedInputStream;
import java.io.DataOutputStream;
import java.io.EOFException;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import javax.net.ssl.HttpsURLConnection;
import java.nio.charset.StandardCharsets;
import java.util.Collections;

final class CompanionClient {
    private static final String API="/v1/companion/";

    static boolean hasLocalPermission(Context context) {
        return Build.VERSION.SDK_INT<37 || context.checkSelfPermission("android.permission.ACCESS_LOCAL_NETWORK")==PackageManager.PERMISSION_GRANTED;
    }

    static JSONObject currentTarget(Context context,String binding) throws Exception {
        if(!hasLocalPermission(context))throw new SecurityException("请允许局域网访问");
        JSONObject pair=new PrivateStore(context).loadPair();
        if(pair==null||binding.isEmpty()||!binding.equals(SyncEngine.bindingId(pair)))throw new IOException("电脑配对已变化");
        return pair;
    }

    static JSONObject send(JSONObject pair,String route,JSONObject payload) throws Exception {
        return PinnedClient.post(pair,API+route,pair.getString("token"),payload.toString().getBytes(StandardCharsets.UTF_8));
    }

    static void frame(JSONObject pair,String session,byte[] jpeg) throws Exception {
        javax.net.ssl.HttpsURLConnection connection=PinnedClient.open(pair,API+"cast/frame",pair.getString("token"));
        connection.setConnectTimeout(2500);
        connection.setReadTimeout(4000);
        PinnedClient.exchange(connection,jpeg,"image/jpeg",Collections.singletonMap("X-Cast-Session",session),1024);
    }

    static HttpsURLConnection castLink(JSONObject pair, String operation) throws Exception {
        HttpsURLConnection connection = PinnedClient.open(pair, API + "cast/" + operation, pair.getString("token"));
        connection.setConnectTimeout(3000);
        connection.setReadTimeout(5500);
        return connection;
    }

    static DataOutputStream startFrames(HttpURLConnection connection, String session, boolean avc) throws IOException {
        connection.setRequestProperty("Content-Type", avc ? "application/x-interconnect-avc" : "application/x-interconnect-jpeg");
        connection.setRequestProperty("X-Cast-Session", session);
        connection.setChunkedStreamingMode(16 * 1024);
        return new DataOutputStream(connection.getOutputStream());
    }

    static BufferedInputStream openCastInput(HttpsURLConnection connection, String session) throws Exception {
        byte[] request = new JSONObject().put("session", session).put("enable", true).toString().getBytes(StandardCharsets.UTF_8);
        connection.setRequestProperty("Content-Type", "application/json");
        connection.setFixedLengthStreamingMode(request.length);
        try (OutputStream writing = connection.getOutputStream()) { writing.write(request); }
        PinnedClient.requireSuccess(connection);
        String contentType = connection.getContentType();
        if (contentType == null || !contentType.startsWith("application/x-ndjson")) throw new IOException("unexpected input stream");
        return new BufferedInputStream(connection.getInputStream());
    }

    static JSONObject readCastCommand(BufferedInputStream input, byte[] buffer) throws Exception {
        int length = 0;
        while (length < buffer.length) {
            int next = input.read();
            if (next < 0) throw new EOFException("cast input closed");
            if (next == '\n') return new JSONObject(new String(buffer, 0, length, StandardCharsets.UTF_8));
            buffer[length++] = (byte) next;
        }
        throw new IOException("cast input too long");
    }

    static String describe(Exception failure) {
        if(failure instanceof PinnedClient.HttpFailure){
            int status=((PinnedClient.HttpFailure)failure).status;
            if(status==404)return "请使用 0.4.8 电脑接收端";
            if(status==401||status==403)return "电脑授权已变化，请重新配对";
            if(status==409)return "电脑已结束当前会话";
        }
        if(failure instanceof SecurityException)return "请允许系统权限后重试";
        return "暂时连不到电脑";
    }
}
