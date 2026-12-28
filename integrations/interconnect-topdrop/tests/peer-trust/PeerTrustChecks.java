package lab.magiccalendar;
import java.io.*;
import java.net.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.security.*;
import java.security.cert.*;
import java.util.*;
import java.util.concurrent.*;
import java.util.concurrent.atomic.*;
import javax.net.ssl.*;
import com.sun.net.httpserver.*;

public final class PeerTrustChecks {
    static int count;
    static void check(String message,boolean result){if(!result)throw new AssertionError(message);count++;}
    static String hex(String c){return c.repeat(64);}
    static final String SOURCE="00000000-0000-0000-0000-000000000001",ENDPOINT="https://192.168.1.8:18451";
    static long now(){return System.nanoTime()/1000000;}
    public static void main(String[] args)throws Exception{
        String token="01".repeat(32),nonce="02".repeat(32),peer="03".repeat(32),other=hex("b");
        for(String address:new String[]{"10.0.0.1","172.16.0.1","172.31.255.254","192.168.1.8"})check("private address",PeerTrust.privateIpv4(address));
        for(String address:new String[]{"8.8.8.8","127.0.0.1","0.0.0.0","224.0.0.251","172.15.1.1","172.32.0.1","100.64.1.1","192.168.01.1","example.local","::1"})check("reject locator",!PeerTrust.privateIpv4(address));
        for(int port:new int[]{18443,18444,18445,18449,18451,18453})check("compatible port",PeerTrust.port(port));
        for(String bad:new String[]{"http://192.168.1.8:18451","https://192.168.1.8:18451/","https://192.168.1.8:18451#x","https://192.168.1.8:18451?x","https://u@192.168.1.8:18451","https://192.168.1.8:18452","https://192.168.1.8:018451"}){
            boolean rejected=false;try{PeerTrust.endpoint(bad);}catch(IOException expected){rejected=true;}check("reject non canonical endpoint",rejected);
        }
        check("nonce random and lowercase",PeerTrust.hex64(PeerTrust.nonce())&&!PeerTrust.nonce().equals(PeerTrust.nonce()));
        String mac=PeerTrust.proof(token,nonce,peer,SOURCE,ENDPOINT);
        check("cross-language HMAC vector",mac.equals(args[1]));
        check("Node golden vector",PeerTrust.proof("ab".repeat(32),"cd".repeat(32),"01".repeat(32),"00112233-4455-6677-8899-aabbccddeeff","https://192.168.50.2:18451").equals("524b740dbb55e1cbc67588b5d5138543f3408422cad0647325132515fd24738a"));
        PeerTrust.Proof p=new PeerTrust.Proof(1,peer,SOURCE,nonce,ENDPOINT,mac);
        check("bootstrap proof valid",PeerTrust.verify(token,nonce,SOURCE,ENDPOINT,peer,"",p));
        check("saved SPKI proof valid",PeerTrust.verify(token,nonce,SOURCE,ENDPOINT,peer,peer,p));
        check("same name cannot replace saved key",!PeerTrust.verify(token,nonce,SOURCE,ENDPOINT,peer,other,p));
        check("different TLS leaf rejected",!PeerTrust.verify(token,nonce,SOURCE,ENDPOINT,other,"",p));
        check("replay nonce rejected",!PeerTrust.verify(token,hex("a"),SOURCE,ENDPOINT,peer,"",p));
        check("different source rejected",!PeerTrust.verify(token,nonce,SOURCE.replace("1","2"),ENDPOINT,peer,"",p));
        check("different endpoint rejected",!PeerTrust.verify(token,nonce,SOURCE,"https://192.168.1.9:18451",peer,"",p));
        check("wrong token rejected",!PeerTrust.verify(other,nonce,SOURCE,ENDPOINT,peer,"",p));
        check("wrong protocol rejected",!PeerTrust.verify(token,nonce,SOURCE,ENDPOINT,peer,"",new PeerTrust.Proof(2,peer,SOURCE,nonce,ENDPOINT,mac)));
        check("legacy fallback exact endpoint and pin",PeerTrust.legacyFallback(404,true,"",other,peer,other));
        check("legacy fallback excludes discovered endpoint",!PeerTrust.legacyFallback(404,false,"",other,peer,other));
        check("legacy fallback excludes unknown certificate",!PeerTrust.legacyFallback(404,true,"",peer,peer,other));
        check("legacy fallback after SPKI migration",PeerTrust.legacyFallback(404,true,peer,other,peer,hex("c")));
        check("saved SPKI authenticates revocation",PeerTrust.trustedRevocation(401,false,peer,other,peer,hex("c")));
        check("original old pin authenticates revocation",PeerTrust.trustedRevocation(401,true,"",other,peer,other));
        check("unknown bootstrap cannot revoke",!PeerTrust.trustedRevocation(401,false,"",other,peer,other));
        check("wrong key cannot revoke",!PeerTrust.trustedRevocation(401,true,other,other,peer,other));
        check("rate limit is not revocation",!PeerTrust.trustedRevocation(429,true,peer,other,peer,other));
        check("fresh transport CAS",PeerTrust.mayUpdate(other,0,other,0,"",peer));
        check("changed pairing CAS rejected",!PeerTrust.mayUpdate(other,0,peer,0,"",peer));
        check("old revision CAS rejected",!PeerTrust.mayUpdate(other,3,other,2,"",peer));
        check("tombstone/re-pair ABA rejected",!PeerTrust.mayUpdate(other,5,other,0,"",peer));
        check("known identity CAS cannot rotate key",!PeerTrust.mayUpdate(other,1,other,1,other,peer));
        check("revision overflow rejected",!PeerTrust.mayUpdate(other,Long.MAX_VALUE,other,Long.MAX_VALUE,"",peer));
        PeerTrust.NsdSession nsd=new PeerTrust.NsdSession();nsd.requested();
        check("fake NSD open",nsd.active()&&!nsd.started());long first=nsd.beginResolve();
        check("only one NSD resolution in flight",first>=0&&nsd.beginResolve()<0);
        check("matching callback accepted",nsd.completed(first));
        check("duplicate callback ignored",!nsd.completed(first));long second=nsd.beginResolve();
        check("old resolve callback ignored",!nsd.completed(first)&&second!=first);
        check("NSD close requests stop",nsd.close()&&nsd.tryStop());
        check("late callback cannot resurrect closed search",!nsd.completed(second)&&!nsd.active());
        check("late discovery started repeats bounded stop",nsd.started()&&nsd.tryStop()&&!nsd.tryStop());
        check("close is idempotent",!nsd.close());
        PeerTrust.NsdSession lateNsd=new PeerTrust.NsdSession();lateNsd.requested();
        check("close before started allows bounded cancellation",lateNsd.close()&&lateNsd.tryStop()&&lateNsd.tryStop()&&!lateNsd.tryStop());
        check("late successful start re-arms actual unregister",lateNsd.started()&&lateNsd.tryStop()&&lateNsd.tryStop()&&!lateNsd.tryStop());
        check("duplicate started cannot extend retry budget",lateNsd.started()&&!lateNsd.tryStop());
        PeerTrust.NsdSession failedNsd=new PeerTrust.NsdSession();failedNsd.requested();failedNsd.failed();
        check("failed discovery does not stop an unregistered listener",!failedNsd.close());
        PeerTrust.Candidates candidates=new PeerTrust.Candidates();
        for(int i=1;i<=6;i++)check("fake NSD accepts bounded candidate",candidates.offer("https://192.168.1."+i+":18451"));
        check("fake NSD duplicate rejected",!candidates.offer("https://192.168.1.1:18451"));
        check("fake NSD candidate cap",!candidates.offer("https://192.168.1.7:18451")&&candidates.size()==6);
        boolean elapsed=false;try{PeerTrust.check(4,()->4,()->false);}catch(SocketTimeoutException expected){elapsed=true;}check("fake deadline",elapsed);
        boolean stopped=false;try{PeerTrust.check(4,()->3,()->true);}catch(IOException expected){stopped=true;}check("fake cancellation",stopped);

        KeyStore store=KeyStore.getInstance("PKCS12");try(InputStream input=Files.newInputStream(Path.of(args[0]))){store.load(input,"fixture-only".toCharArray());}
        X509Certificate cert=(X509Certificate)store.getCertificate("1");if(cert==null){String alias=store.aliases().nextElement();cert=(X509Certificate)store.getCertificate(alias);}
        String actualPeer=PeerTrust.peerId(cert),actualPin=PeerTrust.leafPin(cert);
        check("same certificate SPKI pin",PeerTrust.certificateMatches(cert,actualPeer,true));
        check("legacy leaf pin",PeerTrust.certificateMatches(cert,actualPin,false));
        check("wrong key never accepted",!PeerTrust.certificateMatches(cert,other,true));
        KeyManagerFactory keys=KeyManagerFactory.getInstance(KeyManagerFactory.getDefaultAlgorithm());keys.init(store,"fixture-only".toCharArray());
        SSLContext serverContext=SSLContext.getInstance("TLS");serverContext.init(keys.getKeyManagers(),null,null);
        HttpsServer server=HttpsServer.create(new InetSocketAddress(InetAddress.getLoopbackAddress(),0),0);server.setHttpsConfigurator(new HttpsConfigurator(serverContext));
        ExecutorService executor=Executors.newCachedThreadPool(r->{Thread t=new Thread(r,"owned-peer-fixture");t.setDaemon(true);return t;});server.setExecutor(executor);
        AtomicReference<String> authorization=new AtomicReference<>(),requestBody=new AtomicReference<>();AtomicInteger status=new AtomicInteger(200),requests=new AtomicInteger();
        server.createContext("/v3/peer/probe",exchange->{
            authorization.set(exchange.getRequestHeaders().getFirst("Authorization"));requestBody.set(new String(exchange.getRequestBody().readAllBytes(),StandardCharsets.US_ASCII));requests.incrementAndGet();
            byte[] response="{}".getBytes(StandardCharsets.US_ASCII);exchange.getResponseHeaders().set("Connection","close");
            if(status.get()==302)exchange.getResponseHeaders().set("Location","https://8.8.8.8/");
            exchange.sendResponseHeaders(status.get(),response.length);try(OutputStream out=exchange.getResponseBody()){out.write(response);}
        });server.start();
        try{
            PeerTrust.Opener opener=url->(HttpsURLConnection)new URL("https://127.0.0.1:"+server.getAddress().getPort()+url.getPath()).openConnection(Proxy.NO_PROXY);
            PeerTrust.Probe result=PeerTrust.probe(ENDPOINT,"",SOURCE,nonce,now()+3000,PeerTrustChecks::now,()->false,opener);
            check("unknown TLS confined to challenge probe",result.status==200&&result.peer.equals(actualPeer)&&result.pin.equals(actualPin));
            check("probe never sends Bearer",authorization.get()==null);
            check("probe only sends UUID and fresh nonce",requestBody.get().equals("{\"sourceId\":\""+SOURCE+"\",\"nonce\":\""+nonce+"\"}"));
            result=PeerTrust.probe(ENDPOINT,actualPeer,SOURCE,nonce,now()+3000,PeerTrustChecks::now,()->false,opener);
            check("known SPKI TLS probe",result.peer.equals(actualPeer));
            int before=requests.get();boolean wrong=false;try{PeerTrust.probe(ENDPOINT,other,SOURCE,nonce,now()+3000,PeerTrustChecks::now,()->false,opener);}catch(Exception expected){wrong=true;}
            check("wrong SPKI fails before HTTP payload",wrong&&requests.get()==before);
            status.set(302);before=requests.get();result=PeerTrust.probe(ENDPOINT,"",SOURCE,nonce,now()+3000,PeerTrustChecks::now,()->false,opener);
            check("probe never follows redirect",result.status==302&&requests.get()==before+1);
            status.set(404);result=PeerTrust.probe(ENDPOINT,actualPeer,SOURCE,nonce,now()+3000,PeerTrustChecks::now,()->false,opener);
            check("owned legacy 404 retains verified TLS identity",result.status==404&&result.peer.equals(actualPeer));
        }finally{server.stop(0);executor.shutdownNow();}
        System.out.println("{\"allPass\":true,\"count\":"+count+",\"actualNsdCalled\":false,\"ownedLoopbackTls\":true,\"apkBuilt\":false}");
    }
}