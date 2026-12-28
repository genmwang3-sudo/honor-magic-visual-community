package lab.magiccalendar;

import java.io.*;
import java.net.*;
import java.nio.charset.StandardCharsets;
import java.security.*;
import java.security.cert.*;
import java.util.*;
import java.util.function.BooleanSupplier;
import javax.crypto.Mac;
import javax.crypto.spec.SecretKeySpec;
import javax.net.ssl.*;

/** Android-free trust policy. DNS-SD names and TXT never establish identity. */
final class PeerTrust {
    static final String SERVICE="_magic-link._tcp.";
    private static final SecureRandom RANDOM=new SecureRandom();
    private PeerTrust(){}
    static boolean hex64(String value){return value!=null&&value.matches("[0-9a-f]{64}");}
    static boolean source(String value){return value!=null&&value.matches("[0-9a-f]{8}(-[0-9a-f]{4}){3}-[0-9a-f]{12}");}
    static boolean privateIpv4(String value){
        if(value==null)return false;
        String[] pieces=value.split("\\.",-1);if(pieces.length!=4)return false;
        int[] p=new int[4];
        for(int i=0;i<4;i++){if(!pieces[i].matches("0|[1-9][0-9]{0,2}"))return false;p[i]=Integer.parseInt(pieces[i]);if(p[i]>255)return false;}
        return p[0]==10||p[0]==172&&p[1]>=16&&p[1]<=31||p[0]==192&&p[1]==168;
    }
    static boolean port(int value){return value==18443||value==18444||value==18445||value==18449||value==18451||value==18453;}
    static String endpoint(String value)throws IOException{
        try{
            URI u=new URI(value);
            if(!"https".equals(u.getScheme())||u.getRawUserInfo()!=null||u.getRawQuery()!=null||u.getRawFragment()!=null
                ||u.getRawPath()==null||!u.getRawPath().isEmpty()||!privateIpv4(u.getHost())||!port(u.getPort())
                ||!value.equals("https://"+u.getHost()+":"+u.getPort()))throw new IOException("电脑地址无效");
            return value;
        }catch(URISyntaxException|NullPointerException invalid){throw new IOException("电脑地址无效",invalid);}
    }
    static String nonce(){byte[] b=new byte[32];RANDOM.nextBytes(b);return hex(b);}
    static String hex(byte[] bytes){StringBuilder s=new StringBuilder(bytes.length*2);for(byte b:bytes)s.append(Character.forDigit((b>>>4)&15,16)).append(Character.forDigit(b&15,16));return s.toString();}
    static byte[] bytes(String value)throws IOException{if(!hex64(value))throw new IOException("配对凭据格式无效");byte[] b=new byte[32];for(int i=0;i<32;i++)b[i]=(byte)Integer.parseInt(value.substring(i*2,i*2+2),16);return b;}
    static String digest(byte[] value)throws GeneralSecurityException{return hex(MessageDigest.getInstance("SHA-256").digest(value));}
    static String leafPin(X509Certificate leaf)throws GeneralSecurityException{return digest(leaf.getEncoded());}
    static String peerId(X509Certificate leaf)throws GeneralSecurityException{return digest(leaf.getPublicKey().getEncoded());}
    static boolean same(String a,String b){return a!=null&&b!=null&&MessageDigest.isEqual(a.getBytes(StandardCharsets.US_ASCII),b.getBytes(StandardCharsets.US_ASCII));}
    static String legacyBinding(String endpoint,String pin,String token)throws GeneralSecurityException{return digest((endpoint+"\n"+pin+"\n"+token).getBytes(StandardCharsets.US_ASCII));}
    static String proofMessage(String nonce,String peer,String source,String endpoint)throws IOException{
        if(!hex64(nonce)||!hex64(peer)||!source(source))throw new IOException("电脑身份响应无效");
        return String.join("\n","MagicInterconnectPeer/1",nonce,peer,source,endpoint(endpoint));
    }
    static String proof(String token,String nonce,String peer,String source,String endpoint)throws Exception{
        Mac h=Mac.getInstance("HmacSHA256");h.init(new SecretKeySpec(bytes(token),"HmacSHA256"));
        return hex(h.doFinal(proofMessage(nonce,peer,source,endpoint).getBytes(StandardCharsets.US_ASCII)));
    }
    static final class Proof {
        final int version;final String peer,source,nonce,endpoint,mac;
        Proof(int version,String peer,String source,String nonce,String endpoint,String mac){this.version=version;this.peer=peer;this.source=source;this.nonce=nonce;this.endpoint=endpoint;this.mac=mac;}
    }
    static boolean verify(String token,String nonce,String source,String expectedEndpoint,String actualTlsPeer,String savedPeer,Proof value){
        try{return value!=null&&value.version==1&&hex64(value.peer)&&hex64(value.mac)&&same(value.nonce,nonce)&&same(value.source,source)
            &&same(value.endpoint,endpoint(expectedEndpoint))&&same(value.peer,actualTlsPeer)
            &&(savedPeer==null||savedPeer.isEmpty()||same(savedPeer,value.peer))
            &&same(value.mac,proof(token,nonce,value.peer,source,value.endpoint));}
        catch(Exception invalid){return false;}
    }
    static boolean certificateMatches(X509Certificate leaf,String anchor,boolean spki)throws GeneralSecurityException{
        leaf.checkValidity();return hex64(anchor)&&same(anchor,spki?peerId(leaf):leafPin(leaf));
    }
    static SSLSocketFactory fixedFactory(String anchor,boolean spki)throws Exception{
        if(!hex64(anchor))throw new IOException("电脑信任标识无效");return socketFactory(anchor,spki,false);
    }
    // Solely for /v3/peer/probe, which has no credential/body except a fresh nonce
    // and source UUID. An unknown certificate is not trusted for any business API.
    private static SSLSocketFactory probeFactory(String savedPeer)throws Exception{
        if(savedPeer!=null&&!savedPeer.isEmpty()&&!hex64(savedPeer))throw new IOException("电脑信任标识无效");
        return socketFactory(savedPeer,true,savedPeer==null||savedPeer.isEmpty());
    }
    private static SSLSocketFactory socketFactory(String anchor,boolean spki,boolean bootstrap)throws Exception{
        SSLContext ssl=SSLContext.getInstance("TLS");ssl.init(null,new TrustManager[]{new X509TrustManager(){
            public X509Certificate[] getAcceptedIssuers(){return new X509Certificate[0];}
            public void checkClientTrusted(X509Certificate[] chain,String type)throws CertificateException{throw new CertificateException("Client trust unsupported");}
            public void checkServerTrusted(X509Certificate[] chain,String type)throws CertificateException{
                try{if(chain==null||chain.length==0)throw new CertificateException("Empty chain");chain[0].checkValidity();
                    if(!bootstrap&&!certificateMatches(chain[0],anchor,spki))throw new CertificateException("电脑身份不匹配");
                }catch(CertificateException e){throw e;}catch(Exception e){throw new CertificateException(e);}
            }
        }},null);return ssl.getSocketFactory();
    }
    static X509Certificate leaf(HttpsURLConnection c)throws Exception{
        java.security.cert.Certificate[] chain=c.getServerCertificates();
        if(chain.length==0||!(chain[0] instanceof X509Certificate))throw new IOException("电脑没有有效证书");
        X509Certificate leaf=(X509Certificate)chain[0];leaf.checkValidity();return leaf;
    }
    interface Opener { HttpsURLConnection open(URL url)throws Exception; }
    interface Clock { long now(); }
    static final class Probe {
        final int status;final byte[] body;final String peer,pin;
        Probe(int status,byte[] body,String peer,String pin){this.status=status;this.body=body;this.peer=peer;this.pin=pin;}
    }
    static Probe probe(String endpoint,String savedPeer,String source,String nonce,long deadline,Clock clock,BooleanSupplier cancelled,Opener opener)throws Exception{
        endpoint(endpoint);if(!source(source)||!hex64(nonce))throw new IOException("设备身份无效");
        check(deadline,clock,cancelled);
        HttpsURLConnection c=opener.open(new URL(endpoint+"/v3/peer/probe"));
        Timer timer=new Timer("interconnect-peer-deadline",true);
        timer.schedule(new TimerTask(){public void run(){c.disconnect();}},Math.max(1,deadline-clock.now()));
        try{
            c.setSSLSocketFactory(probeFactory(savedPeer));
            c.setHostnameVerifier((host,session)->{
                try{X509Certificate cert=(X509Certificate)session.getPeerCertificates()[0];cert.checkValidity();
                    return host.equals(c.getURL().getHost())&&(savedPeer==null||savedPeer.isEmpty()||certificateMatches(cert,savedPeer,true));}
                catch(Exception bad){return false;}
            });
            int timeout=(int)Math.max(1,Math.min(2500,deadline-clock.now()));c.setConnectTimeout(timeout);c.setReadTimeout(timeout);
            c.setInstanceFollowRedirects(false);c.setRequestMethod("POST");c.setDoOutput(true);
            c.setRequestProperty("Content-Type","application/json");
            byte[] request=("{\"sourceId\":\""+source+"\",\"nonce\":\""+nonce+"\"}").getBytes(StandardCharsets.US_ASCII);
            c.setFixedLengthStreamingMode(request.length);
            try(OutputStream out=c.getOutputStream()){check(deadline,clock,cancelled);out.write(request);}
            check(deadline,clock,cancelled);int status=c.getResponseCode();X509Certificate cert=leaf(c);
            // Never follow redirects or parse an unbounded remote response.
            ByteArrayOutputStream body=new ByteArrayOutputStream();
            if(status==200){try(InputStream in=c.getInputStream()){byte[] b=new byte[1024];int n;
                while((n=in.read(b))!=-1){check(deadline,clock,cancelled);if(body.size()+n>8192)throw new IOException("电脑身份响应过大");body.write(b,0,n);}}}
            check(deadline,clock,cancelled);return new Probe(status,body.toByteArray(),peerId(cert),leafPin(cert));
        }finally{timer.cancel();c.disconnect();}
    }
    static void check(long deadline,Clock clock,BooleanSupplier cancelled)throws IOException{
        if(cancelled.getAsBoolean()||Thread.currentThread().isInterrupted())throw new IOException("连接已取消");
        if(clock.now()>=deadline)throw new SocketTimeoutException("电脑发现已超时");
    }
    static boolean trustedRevocation(int status,boolean original,String knownPeer,String oldPin,String actualPeer,String actualPin){
        return status==401&&(hex64(knownPeer)&&same(knownPeer,actualPeer)
            ||original&&(knownPeer==null||knownPeer.isEmpty())&&same(oldPin,actualPin));
    }
    static boolean legacyFallback(int status,boolean original,String knownPeer,String pin,String actualPeer,String actualPin){
        return status==404&&original&&(same(knownPeer,actualPeer)||(knownPeer==null||knownPeer.isEmpty())&&same(pin,actualPin));
    }
    static boolean mayUpdate(String currentBinding,long currentRevision,String expectedBinding,long expectedRevision,String knownPeer,String nextPeer){
        return hex64(currentBinding)&&same(currentBinding,expectedBinding)&&currentRevision>=0&&currentRevision<Long.MAX_VALUE&&currentRevision==expectedRevision
            &&hex64(nextPeer)&&(knownPeer==null||knownPeer.isEmpty()||same(knownPeer,nextPeer));
    }
    /** Shared by Android callbacks and fake NSD lifecycle checks. */
    static final class NsdSession {
        private boolean closed,failed,requested,started;private int stopAttempts;private long generation,inFlight=-1;
        synchronized void requested(){requested=true;}
        synchronized boolean started(){if(!started){started=true;if(closed)stopAttempts=0;}return closed;}
        synchronized void failed(){failed=true;}
        synchronized boolean active(){return !closed&&!failed;}
        synchronized boolean closed(){return closed;}
        synchronized long beginResolve(){if(!active()||inFlight>=0)return -1;return inFlight=++generation;}
        synchronized boolean completed(long attempt){if(!active()||inFlight!=attempt)return false;inFlight=-1;return true;}
        synchronized boolean close(){if(closed)return false;closed=true;++generation;inFlight=-1;return requested&&!failed;}
        synchronized boolean tryStop(){return requested&&stopAttempts++<2;}
    }
    static final class Candidates {
        private final Set<String> seen=new HashSet<>();
        synchronized boolean offer(String endpoint){try{endpoint(endpoint);return seen.size()<6&&seen.add(endpoint);}catch(IOException bad){return false;}}
        synchronized int size(){return seen.size();}
    }
}