package lab.magiccalendar;

import android.content.Context;
import android.net.*;
import android.net.nsd.*;
import android.os.*;
import org.json.JSONObject;
import java.io.IOException;
import java.net.*;
import java.nio.charset.StandardCharsets;
import java.security.cert.X509Certificate;
import java.util.*;
import java.util.concurrent.*;
import java.util.function.BooleanSupplier;
import javax.net.ssl.HttpsURLConnection;

/** Bounded standard DNS-SD locator; only TLS plus the existing secret can migrate trust. */
final class TrustedPeerDiscovery {
    private static final Object LOCK=new Object();
    private static final long DISCOVERY_COOLDOWN=30000,VALIDATED_CACHE=10000;
    private static boolean resolving;
    private static long networkEpoch,lastDiscovery=-DISCOVERY_COOLDOWN,cachedAt=-VALIDATED_CACHE,cachedRevision=-1;
    private static String cachedBinding="",networkEndpoint="";
    private static Network endpointNetwork;
    private TrustedPeerDiscovery(){}
    private static long now(){return SystemClock.elapsedRealtime();}
    static void networkChanged(Context context){
        synchronized(LOCK){++networkEpoch;lastDiscovery=-DISCOVERY_COOLDOWN;cachedAt=-VALIDATED_CACHE;endpointNetwork=null;networkEndpoint="";LOCK.notifyAll();}
    }
    static HttpsURLConnection openConnection(URL url)throws Exception{
        Network selected;
        synchronized(LOCK){selected=("https://"+url.getHost()+":"+url.getPort()).equals(networkEndpoint)?endpointNetwork:null;}
        return connect(url,selected);
    }
    private static HttpsURLConnection connect(URL url,Network network)throws Exception{
        return (HttpsURLConnection)(network==null?url.openConnection(java.net.Proxy.NO_PROXY):network.openConnection(url,java.net.Proxy.NO_PROXY));
    }
    private static JSONObject target(Context context,String binding)throws Exception{
        if(!CompanionClient.hasLocalPermission(context))throw new SecurityException("请允许互联访问局域网");
        JSONObject pair=new PrivateStore(context).loadPair();
        if(pair==null||binding==null||binding.isEmpty()||!binding.equals(SyncEngine.bindingId(pair)))throw new IOException("电脑配对已变化");
        PeerTrust.endpoint(pair.getString("endpoint"));
        if(!PeerTrust.hex64(pair.optString("token"))||!PeerTrust.hex64(pair.optString("pin"))
            ||!pair.optString("peerId").isEmpty()&&!PeerTrust.hex64(pair.optString("peerId")))throw new IOException("配对凭据无效");
        return pair;
    }
    static JSONObject resolve(Context context,String binding,BooleanSupplier cancelled)throws Exception{
        if(Looper.myLooper()!=null&&Looper.myLooper()==Looper.getMainLooper())throw new IllegalStateException("发现电脑不能在主线程运行");
        final Context app=context.getApplicationContext();final long deadline=now()+12000;
        JSONObject pair;long epoch;
        synchronized(LOCK){
            while(resolving){PeerTrust.check(deadline,TrustedPeerDiscovery::now,cancelled);LOCK.wait(Math.max(1,Math.min(200,deadline-now())));}
            PeerTrust.check(deadline,TrustedPeerDiscovery::now,cancelled);pair=target(app,binding);
            if(binding.equals(cachedBinding)&&pair.optLong("transportRevision",0)==cachedRevision&&now()-cachedAt<VALIDATED_CACHE)return pair;
            resolving=true;epoch=networkEpoch;
        }
        final long expectedEpoch=epoch;
        BooleanSupplier stopped=()->cancelled.getAsBoolean()||epoch()!=expectedEpoch;
        try{
            String source=app.getSharedPreferences("state",Context.MODE_PRIVATE).getString("sourceId","");
            if(!PeerTrust.source(source))throw new IOException("设备标识尚未恢复，请稍后重试");
            Candidate saved=new Candidate(pair.getString("endpoint"),localNetwork(app,pair.getString("endpoint")));
            Exception failure;
            try{return attempt(app,binding,pair,source,saved,Math.min(deadline,now()+3500),stopped,true);}
            catch(Exception unavailable){if(stopped.getAsBoolean()||trustedTerminal(unavailable))throw unavailable;failure=unavailable;}
            PeerTrust.check(deadline,TrustedPeerDiscovery::now,stopped);
            synchronized(LOCK){
                if(now()-lastDiscovery<DISCOVERY_COOLDOWN)throw new IOException("受信电脑暂不可达，等待网络恢复",failure);
                lastDiscovery=now();
            }
            PeerTrust.Candidates candidates=new PeerTrust.Candidates();candidates.offer(saved.endpoint);
            try(Search search=new Search(app,pair.optString("peerId"),deadline,stopped)){
                search.start();
                while(now()<deadline&&!stopped.getAsBoolean()){
                    Candidate found=search.next();if(found==null)break;
                    if(!candidates.offer(found.endpoint))continue;
                    try{return attempt(app,binding,pair,source,found,Math.min(deadline,now()+2500),stopped,false);}
                    catch(Exception unavailable){if(stopped.getAsBoolean()||trustedTerminal(unavailable))throw unavailable;failure=unavailable;}
                }
            }
            throw new IOException("受信电脑暂不可达；请检查双方网络",failure);
        }finally{synchronized(LOCK){resolving=false;LOCK.notifyAll();}}
    }
    private static boolean trustedTerminal(Exception error){return error instanceof PinnedClient.HttpFailure
        &&((PinnedClient.HttpFailure)error).status==401&&"authorization_revoked".equals(((PinnedClient.HttpFailure)error).code);}
    private static long epoch(){synchronized(LOCK){return networkEpoch;}}
    private static JSONObject attempt(Context context,String binding,JSONObject pair,String source,Candidate candidate,long deadline,BooleanSupplier stopped,boolean saved)throws Exception{
        String nonce=PeerTrust.nonce(),known=pair.optString("peerId");
        PeerTrust.Probe result=PeerTrust.probe(candidate.endpoint,known,source,nonce,deadline,TrustedPeerDiscovery::now,stopped,url->connect(url,candidate.network));
        if(PeerTrust.trustedRevocation(result.status,saved,known,pair.optString("pin"),result.peer,result.pin))
            throw new PinnedClient.HttpFailure(401,"authorization_revoked");
        if(PeerTrust.legacyFallback(result.status,saved,known,pair.optString("pin"),result.peer,result.pin)){
            // An old r5 is usable only at its original pinned address. A 404 on
            // an unknown discovered endpoint is never a migration permission.
            synchronized(LOCK){
                PeerTrust.check(deadline,TrustedPeerDiscovery::now,stopped);JSONObject latest=target(context,binding);
                if(latest.optLong("transportRevision",0)!=pair.optLong("transportRevision",0))throw new IOException("配对状态已变化，请重试");
                remember(binding,pair,candidate);return pair;
            }
        }
        if(result.status!=200)throw new IOException("电脑暂不支持身份恢复");
        JSONObject value=new JSONObject(new String(result.body,StandardCharsets.UTF_8));
        PeerTrust.Proof proof=new PeerTrust.Proof(value.getInt("version"),value.getString("peerId"),value.getString("sourceId"),value.getString("nonce"),value.getString("endpoint"),value.getString("proof"));
        if(!PeerTrust.verify(pair.getString("token"),nonce,source,candidate.endpoint,result.peer,known,proof))throw new IOException("电脑身份确认失败");
        JSONObject next;
        synchronized(LOCK){
            PeerTrust.check(deadline,TrustedPeerDiscovery::now,stopped);
            next=new PrivateStore(context).compareAndSetTransport(binding,pair.optLong("transportRevision",0),candidate.endpoint,result.peer,result.pin);
            if(next==null)throw new IOException("配对状态已变化，请重试");
            remember(binding,next,candidate);
        }
        SyncEngine.get(context).refreshTransport();return next;
    }
    private static void remember(String binding,JSONObject pair,Candidate candidate){
        synchronized(LOCK){cachedBinding=binding;cachedRevision=pair.optLong("transportRevision",0);cachedAt=now();networkEndpoint=candidate.endpoint;endpointNetwork=candidate.network;}
    }
    static void learnConnected(Context context,String binding,HttpsURLConnection c){
        try{
            if(c.getResponseCode()!=200)return;
            JSONObject pair=target(context,binding);String endpoint="https://"+c.getURL().getHost()+":"+c.getURL().getPort();
            if(!endpoint.equals(pair.getString("endpoint")))return;
            X509Certificate leaf=PeerTrust.leaf(c);String peer=PeerTrust.peerId(leaf),pin=PeerTrust.leafPin(leaf),known=pair.optString("peerId");
            if(known.isEmpty()?!PeerTrust.same(pair.getString("pin"),pin):!PeerTrust.same(known,peer))return;
            if(known.equals(peer)&&pair.optString("pin").equals(pin)&&PeerTrust.hex64(pair.optString("stableBinding")))return;
            JSONObject next=new PrivateStore(context).compareAndSetTransport(binding,pair.optLong("transportRevision",0),endpoint,peer,pin);
            // A late ready on the previous network proves identity, not that
            // its locator is still reachable. Only attempt()/remember() may
            // refresh the positive address cache after checking networkEpoch.
            if(next!=null)SyncEngine.get(context).refreshTransport();
        }catch(Exception ignored){/* Learning never invalidates a successful legacy business request. */}
    }
    private static Network localNetwork(Context context,String endpoint){
        try{
            InetAddress address=InetAddress.getByName(new URI(endpoint).getHost());
            ConnectivityManager manager=context.getSystemService(ConnectivityManager.class);
            if(manager!=null)for(Network network:manager.getAllNetworks()){
                NetworkCapabilities caps=manager.getNetworkCapabilities(network);LinkProperties links=manager.getLinkProperties(network);
                if(caps==null||links==null||caps.hasTransport(NetworkCapabilities.TRANSPORT_VPN)
                    ||!caps.hasTransport(NetworkCapabilities.TRANSPORT_WIFI)&&!caps.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET))continue;
                for(RouteInfo route:links.getRoutes())if(!route.isDefaultRoute()&&route.getDestination().contains(address))return network;
            }
        }catch(Exception unavailable){}
        return null; // Hotspot host interfaces may not have a framework Network.
    }
    private static final class Candidate {
        final String endpoint;final Network network;
        Candidate(String endpoint,Network network){this.endpoint=endpoint;this.network=network;}
    }
    private static final class Search implements NsdManager.DiscoveryListener,AutoCloseable {
        final NsdManager manager;final String known;final long deadline;final BooleanSupplier stopped;
        final BlockingQueue<NsdServiceInfo> found=new ArrayBlockingQueue<>(6);final Set<String> seen=new HashSet<>();
        final PeerTrust.NsdSession lifecycle=new PeerTrust.NsdSession();
        Search(Context context,String known,long deadline,BooleanSupplier stopped)throws IOException{
            this.manager=context.getSystemService(NsdManager.class);this.known=known;this.deadline=deadline;this.stopped=stopped;
            if(manager==null)throw new IOException("系统不支持局域网发现");
        }
        void start(){lifecycle.requested();try{manager.discoverServices(PeerTrust.SERVICE,NsdManager.PROTOCOL_DNS_SD,this);}catch(RuntimeException denied){lifecycle.failed();throw denied;}}
        public void onDiscoveryStarted(String type){if(lifecycle.started())stop();}
        public void onStartDiscoveryFailed(String type,int code){lifecycle.failed();}
        public void onStopDiscoveryFailed(String type,int code){if(lifecycle.closed())stop();}
        public void onDiscoveryStopped(String type){lifecycle.failed();}
        public void onServiceFound(NsdServiceInfo info){
            String type=info.getServiceType(),name=info.getServiceName();
            if(!lifecycle.active()||type==null||name==null||name.length()>255||!PeerTrust.SERVICE.equals(type.endsWith(".")?type:type+"."))return;
            synchronized(seen){if(seen.size()>=6||!seen.add(info.getServiceName()))return;found.offer(info);}
        }
        public void onServiceLost(NsdServiceInfo info){found.removeIf(value->value.getServiceName().equals(info.getServiceName()));}
        Candidate next()throws Exception{
            while(lifecycle.active()){
                PeerTrust.check(deadline,TrustedPeerDiscovery::now,stopped);
                NsdServiceInfo info=found.poll(Math.max(1,Math.min(200,deadline-now())),TimeUnit.MILLISECONDS);if(info==null)continue;
                final long attempt=lifecycle.beginResolve();if(attempt<0)return null;BlockingQueue<NsdServiceInfo> resolved=new ArrayBlockingQueue<>(1);
                final boolean[] rejected={false};
                NsdManager.ResolveListener listener=new NsdManager.ResolveListener(){
                    public void onResolveFailed(NsdServiceInfo service,int error){if(lifecycle.completed(attempt)){synchronized(rejected){rejected[0]=true;}}}
                    public void onServiceResolved(NsdServiceInfo service){if(lifecycle.completed(attempt))resolved.offer(service);}
                };
                // Legacy API is retained for Android 8-13. Only one resolution
                // may be outstanding; a timeout closes this entire search.
                manager.resolveService(info,listener);long end=Math.min(deadline,now()+2000);NsdServiceInfo service=null;
                while(service==null&&now()<end&&!lifecycle.closed()){
                    PeerTrust.check(deadline,TrustedPeerDiscovery::now,stopped);synchronized(rejected){if(rejected[0])break;}
                    service=resolved.poll(Math.max(1,Math.min(100,end-now())),TimeUnit.MILLISECONDS);
                }
                if(service==null){synchronized(rejected){if(rejected[0])continue;}close();return null;}
                byte[] advertised=service.getAttributes().get("id");
                if(!known.isEmpty()&&(advertised==null||!PeerTrust.same(known,new String(advertised,StandardCharsets.US_ASCII))))continue;
                InetAddress host=service.getHost();if(!(host instanceof Inet4Address)||!PeerTrust.privateIpv4(host.getHostAddress())||!PeerTrust.port(service.getPort()))continue;
                String endpoint="https://"+host.getHostAddress()+":"+service.getPort();PeerTrust.endpoint(endpoint);
                Network network=null;if(Build.VERSION.SDK_INT>=33)network=service.getNetwork();
                return new Candidate(endpoint,network);
            }
            return null;
        }
        private void stop(){if(lifecycle.tryStop())try{manager.stopServiceDiscovery(this);}catch(RuntimeException alreadyStopped){}}
        public void close(){boolean stop=lifecycle.close();found.clear();if(stop)stop();}
    }
}
