package lab.magiccalendar;

import org.json.JSONObject;
import javax.net.ssl.HttpsURLConnection;
import javax.net.ssl.SSLContext;
import javax.net.ssl.SSLSocketFactory;
import javax.net.ssl.TrustManager;
import javax.net.ssl.X509TrustManager;
import java.net.URL;
import java.net.Proxy;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.security.cert.X509Certificate;
import java.security.cert.CertificateException;
import java.io.ByteArrayOutputStream;
import java.io.InputStream;

/** Only the scanned certificate or its authenticated SPKI migration is trusted. No global TLS overrides. */
public final class PinnedClient {
    public static final class HttpFailure extends java.io.IOException {
        public final int status; public final String code;
        HttpFailure(int status,String code){super("HTTP "+status+": "+code);this.status=status;this.code=code;}
    }
    public static String hex(byte[] bytes) {
        char[] result = new char[bytes.length * 2];
        String digits = "0123456789abcdef";
        for (int i = 0; i < bytes.length; i++) {
            int value = bytes[i] & 255;
            result[i * 2] = digits.charAt(value >>> 4);
            result[i * 2 + 1] = digits.charAt(value & 15);
        }
        return new String(result);
    }
    public static void validateEndpoint(String endpoint,String pin)throws Exception{
        PeerTrust.endpoint(endpoint);if(!PeerTrust.hex64(pin))throw new IllegalArgumentException("配对地址格式无效");
    }
    static HttpsURLConnection open(JSONObject connection,String route,String token)throws Exception{
        String endpoint=connection.getString("endpoint"),pin=connection.getString("pin"),peer=connection.optString("peerId");
        validateEndpoint(endpoint,pin);
        if(!peer.isEmpty()&&!PeerTrust.hex64(peer))throw new IllegalArgumentException("电脑身份无效");
        return transport(new URL(endpoint+route),peer.isEmpty()?pin:peer,!peer.isEmpty(),token);
    }
    private static String cachedOrigin,cachedAnchor;
    private static boolean cachedSpki;
    private static SSLSocketFactory cachedFactory;
    private static synchronized SSLSocketFactory factory(String origin,String anchor,boolean spki)throws Exception{
        if(origin.equals(cachedOrigin)&&anchor.equals(cachedAnchor)&&spki==cachedSpki)return cachedFactory;
        cachedFactory=PeerTrust.fixedFactory(anchor,spki);cachedOrigin=origin;cachedAnchor=anchor;cachedSpki=spki;return cachedFactory;
    }
    static HttpsURLConnection transport(URL target,String pin,String token)throws Exception{return transport(target,pin,false,token);}
    private static HttpsURLConnection transport(URL target,String anchor,boolean spki,String token)throws Exception{
        PeerTrust.endpoint("https://"+target.getHost()+":"+target.getPort());
        if(target.getUserInfo()!=null||target.getRef()!=null||!PeerTrust.hex64(token)||!PeerTrust.hex64(anchor)||!"https".equals(target.getProtocol()))
            throw new IllegalArgumentException("配对凭据无效");
        HttpsURLConnection c=TrustedPeerDiscovery.openConnection(target);
        c.setSSLSocketFactory(factory(target.getAuthority(),anchor,spki));
        // The scanned certificate or saved SPKI is the identity; an IP SAN is a
        // locator. This verifier is local to this one pinned connection.
        c.setHostnameVerifier((host,session)->{
            try{return host.equals(target.getHost())&&PeerTrust.certificateMatches((X509Certificate)session.getPeerCertificates()[0],anchor,spki);}
            catch(Exception invalid){return false;}
        });
        c.setConnectTimeout(7000);c.setReadTimeout(15000);c.setInstanceFollowRedirects(false);
        c.setRequestMethod("POST");c.setDoOutput(true);c.setRequestProperty("Authorization","Bearer "+token);return c;
    }
    static byte[] readLimited(InputStream stream, int limit) throws java.io.IOException {
        if (stream == null) return new byte[0];
        try (InputStream in = stream; ByteArrayOutputStream bytes = new ByteArrayOutputStream()) {
            byte[] buffer = new byte[8192];
            int count;
            while ((count = in.read(buffer)) != -1) {
                if (bytes.size() + count > limit) throw new java.io.IOException("响应过大");
                bytes.write(buffer, 0, count);
            }
            return bytes.toByteArray();
        }
    }
    static void requireSuccess(HttpsURLConnection c) throws Exception {
        int status = c.getResponseCode();
        if (status == 200) return;
        String code = "invalid_response";
        byte[] bytes = readLimited(c.getErrorStream(), 65536);
        try { code = new JSONObject(new String(bytes, StandardCharsets.UTF_8)).optString("error", code); }
        catch (org.json.JSONException ignored) {}
        throw new HttpFailure(status, code);
    }
    public static final class RawResponse {
        public final byte[] bytes; public final String digest,offset;
        RawResponse(byte[] bytes,String digest,String offset){this.bytes=bytes;this.digest=digest;this.offset=offset;}
    }
    public static JSONObject post(JSONObject connection,String route,String token,byte[] body)throws Exception {
        return new JSONObject(new String(exchange(connection,route,token,body,"application/json; charset=utf-8",java.util.Collections.emptyMap(),65536).bytes,StandardCharsets.UTF_8));
    }
    public static RawResponse exchange(JSONObject connection,String route,String token,byte[] body,String contentType,java.util.Map<String,String> headers,int maxResponse)throws Exception {
        return exchange(open(connection,route,token), body, contentType, headers, maxResponse);
    }
    static RawResponse exchange(HttpsURLConnection c, byte[] body, String contentType, java.util.Map<String,String> headers, int maxResponse) throws Exception {
        c.setRequestProperty("Content-Type",contentType);
        for(java.util.Map.Entry<String,String> header:headers.entrySet())c.setRequestProperty(header.getKey(),header.getValue());
        c.setFixedLengthStreamingMode(body.length);
        try {
            try (java.io.OutputStream out = c.getOutputStream()) { out.write(body); }
            requireSuccess(c);
            return new RawResponse(readLimited(c.getInputStream(), maxResponse), c.getHeaderField("X-Chunk-SHA256"), c.getHeaderField("X-Offset"));
        } finally { c.disconnect(); }
    }
}
