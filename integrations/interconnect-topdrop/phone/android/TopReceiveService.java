package lab.magiccalendar;

import android.app.*;
import android.content.*;
import android.content.pm.ServiceInfo;
import android.net.Uri;
import android.net.ConnectivityManager;
import android.net.Network;
import android.net.NetworkCapabilities;
import android.net.NetworkRequest;
import android.net.LinkProperties;
import android.os.*;
import android.provider.MediaStore;
import android.widget.Toast;
import org.json.*;
import javax.net.ssl.HttpsURLConnection;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.concurrent.*;

/** Explicit, paired-PC inbound connection. Uncommitted data never enters Downloads. */
public final class TopReceiveService extends Service {
    private static final String STOP="lab.magiccalendar.STOP_TOP_RECEIVE",CHANNEL="top-receive";
    private static final int NOTIFICATION=7046;
    private static volatile TopReceiveService running;
    private static volatile String status="未开启";
    private static volatile boolean startRequested;
    private static String restartAfterStop;
    private final ExecutorService files=Executors.newSingleThreadExecutor();
    private final ExecutorService controls=Executors.newSingleThreadExecutor();
    private final Object featureGate=new Object();
    private boolean featureSending,featureDirty;
    private final java.util.function.Consumer<String> featureListener=value->reportFeatures();
    private final Runnable controlListener=TopReceiveService::reportFeatures;
    private final SyncEngine.Listener pairListener=this::pairChanged;
    private final Object reconnect=new Object();
    private final ReceiveLifecycle.Retry retry=new ReceiveLifecycle.Retry();
    private final Handler main=new Handler(Looper.getMainLooper());
    private volatile boolean stopping;
    private volatile HttpsURLConnection link;
    private volatile String linkId="",heartbeatNonce="";
    private volatile boolean linkReady;
    private volatile Job active;
    private volatile String binding;
    private volatile long generation;
    private Thread reader;
    private boolean started,networkRegistered;
    private SyncEngine engine;
    private ConnectivityManager networkManager;
    private final java.util.concurrent.ConcurrentHashMap<Network,String> networkAddresses=new java.util.concurrent.ConcurrentHashMap<>();
    private final ConnectivityManager.NetworkCallback networkCallback=new ConnectivityManager.NetworkCallback(){
        @Override public void onAvailable(Network network){networkChanged();}
        @Override public void onLost(Network network){networkAddresses.remove(network);networkChanged();}
        @Override public void onLinkPropertiesChanged(Network network,LinkProperties properties){
            String next=properties.getLinkAddresses().toString()+properties.getRoutes();
            String previous=networkAddresses.put(network,next);
            if(previous!=null&&!previous.equals(next))networkChanged();
        }
    };

    private static SharedPreferences policy(Context context){return context.getSharedPreferences("top-receive",MODE_PRIVATE);}
    private static synchronized boolean saveIntent(Context context,boolean requested,String binding,boolean paused){
        SharedPreferences saved=policy(context);
        if(saved.contains("requested")&&saved.getBoolean("requested",false)==requested
                &&binding.equals(saved.getString("requestedBinding",""))
                &&(paused?binding.equals(saved.getString("pausedBinding","")):!requested||saved.getString("pausedBinding","").isEmpty()))return true;
        SharedPreferences.Editor next=saved.edit().putBoolean("requested",requested).putString("requestedBinding",binding);
        if(paused)next.putString("pausedBinding",binding);else if(requested)next.remove("pausedBinding");
        return next.commit();
    }
    static void ensureAutomatic(HomeActivity host,SyncEngine.State state){
        if(Build.VERSION.SDK_INT<29)return;
        SharedPreferences saved=policy(host);
        // A quick Home during cold start removes the Activity listener. Hand an
        // already enabled receiver to its own listener while the app is visible.
        // No peer is contacted until pairChanged verifies this exact binding.
        if(ReceiveLifecycle.initialLoadPending(state.busy,state.paired)){
            String remembered=saved.getString("requestedBinding","");
            if(!active()&&canRestore(saved)&&remembered.matches("[0-9a-f]{64}")
                    &&CompanionClient.hasLocalPermission(host))requestStart(host,remembered);
            return;
        }
        if(state.busy||!state.paired||!state.topReceive)return;
        if(!ReceiveLifecycle.automaticAllowed(state.binding,saved.getString("pausedBinding",""),saved.contains("requested"),
                saved.getBoolean("requested",false),saved.getString("requestedBinding","")))return;
        if(!CompanionClient.hasLocalPermission(host)){status="请允许局域网访问后开启顶部接收";return;}
        if(host.permissionOwner>=0||host.resultOwner>=0)return;
        if(Build.VERSION.SDK_INT>=33&&host.checkSelfPermission("android.permission.POST_NOTIFICATIONS")!=android.content.pm.PackageManager.PERMISSION_GRANTED
            &&!saved.getBoolean("notificationAsked",false)){
            saved.edit().putBoolean("notificationAsked",true).apply();
            host.requestPermissions(new String[]{"android.permission.POST_NOTIFICATIONS"},8127);return;
        }
        if(!saveIntent(host,true,state.binding,false)){status="无法保存顶部接收设置";return;}
        if(active()){running.pairChanged(state);return;}
        requestStart(host,state.binding);
    }
    private static synchronized void requestStart(Context context,String target){
        if(running!=null&&running.stopping){restartAfterStop=target;return;}
        if(startRequested)return;
        startRequested=true;
        try{context.startForegroundService(new Intent(context,TopReceiveService.class).putExtra("binding",target));}
        catch(RuntimeException unavailable){startRequested=false;status="系统暂不允许启动接收，请打开互联后重试";}
    }
    // BOOT_COMPLETED / MY_PACKAGE_REPLACED only, after credential unlock.
    // Reads the existing encrypted pair, never scans or creates trust here.
    static void restoreAfterSystemEvent(Context context){
        if(Build.VERSION.SDK_INT<29||active())return;
        UserManager users=context.getSystemService(UserManager.class);
        if(users==null||!users.isUserUnlocked())return;
        SharedPreferences saved=policy(context);
        if(!missingReceiveChoice(saved)&&!canRestore(saved))return;
        if(!CompanionClient.hasLocalPermission(context)){status="请允许局域网访问后恢复接收";return;}
        try{
            JSONObject pair=new PrivateStore(context).loadPair();
            if(pair==null||!pair.optBoolean("topReceive",false))return;
            String target=SyncEngine.bindingId(pair);
            PinnedClient.validateEndpoint(pair.getString("endpoint"),pair.getString("pin"));
            if(!pair.getString("token").matches("[0-9a-f]{64}")||!target.matches("[0-9a-f]{64}")){
                status="配对信息无效，请重新配对";return;
            }
            // Recheck under the same lock as explicit enable/pause after reading the keystore.
            synchronized(TopReceiveService.class){
                if(missingReceiveChoice(saved)){
                    // v22 stored only a per-binding pause. Its encrypted pair predates transportRevision.
                    if(pair.has("transportRevision")||target.equals(saved.getString("pausedBinding","")))return;
                    if(!saveIntent(context,true,target,false)){status="无法保存顶部接收设置";return;}
                }
                if(!canRestore(saved))return;
                if(!target.equals(saved.getString("requestedBinding",""))){
                    status="配对已变化，请打开互联确认接收";return;
                }
                requestStart(context,target);
            }
        }catch(Exception unavailable){status="暂时无法恢复接收，请打开互联后重试";}
    }
    private static boolean missingReceiveChoice(SharedPreferences saved){
        return !saved.contains("requested")&&!saved.contains("requestedBinding");
    }
    private static boolean canRestore(SharedPreferences saved){
        return ReceiveLifecycle.canRestore(saved.getBoolean("requested",false),
            saved.getString("requestedBinding",""),saved.getString("pausedBinding",""));
    }
    static boolean active(){return running!=null&&!running.stopping;}
    static String status(){return status;}
    static void toggle(HomeActivity host){
        SyncEngine.State state=SyncEngine.get(host).state();
        if(active()){
            String target=state.binding.isEmpty()?policy(host).getString("requestedBinding",""):state.binding;
            if(!saveIntent(host,false,target,true)){Toast.makeText(host,"无法保存暂停设置",Toast.LENGTH_LONG).show();return;}
            running.finish("已暂停顶部接收");return;
        }
        if(Build.VERSION.SDK_INT<29){Toast.makeText(host,"顶部接收需要 Android 10 或更高版本",Toast.LENGTH_LONG).show();return;}
        if(!state.paired){host.navigate("device");return;}
        if(!state.topReceive){Toast.makeText(host,"请先与配套电脑端重新配对",Toast.LENGTH_LONG).show();return;}
        if(!CompanionClient.hasLocalPermission(host)){Toast.makeText(host,"请先在应用权限中允许局域网访问",Toast.LENGTH_LONG).show();return;}
        if(!saveIntent(host,true,state.binding,false)){Toast.makeText(host,"无法保存顶部接收设置",Toast.LENGTH_LONG).show();return;}
        requestStart(host,state.binding);
    }
    @Override public IBinder onBind(Intent intent){return null;}
    @Override public int onStartCommand(Intent intent,int flags,int id){
        startRequested=false;
        if(engine==null){finish("等待手机首次解锁后恢复接收");return START_NOT_STICKY;}
        SharedPreferences saved=policy(this);
        if(intent!=null&&STOP.equals(intent.getAction())){
            String target=binding!=null?binding:saved.getString("requestedBinding","");
            saveIntent(this,false,target,true);finish("已暂停顶部接收");return START_NOT_STICKY;
        }
        // A sticky recreation has no Intent. Only a durable prior user choice
        // permits restoration; a null Intent is never interpreted as a pause.
        if(Build.VERSION.SDK_INT<29||stopping||!canRestore(saved)){finish("顶部接收未启用");return START_NOT_STICKY;}
        started=true;running=this;
        try{showStatus("正在恢复电脑连接…",true);}
        catch(RuntimeException denied){finish("系统暂不允许恢复接收，请打开互联后重试");return START_NOT_STICKY;}
        pairChanged(SyncEngine.get(this).state());
        return stopping?START_NOT_STICKY:START_STICKY;
    }
    private void pairChanged(SyncEngine.State state){
        if(!started||stopping||ReceiveLifecycle.initialLoadPending(state.busy,state.paired))return;
        SharedPreferences saved=policy(this);
        if(!saved.getBoolean("requested",false)){finish("顶部接收已关闭");return;}
        if(!state.paired){saveIntent(this,false,saved.getString("requestedBinding",""),false);finish("配对已撤销");return;}
        if(state.binding.equals(saved.getString("pausedBinding",""))){finish("已暂停顶部接收");return;}
        if(binding==null&&!state.binding.equals(saved.getString("requestedBinding",""))){
            finish("配对已变化，请打开互联确认接收");return;
        }
        if(!state.topReceive){finish("需要配套的顶部接收电脑端");return;}
        if(!CompanionClient.hasLocalPermission(this)){finish("请允许局域网访问后恢复接收");return;}
        if(state.binding.equals(binding)&&reader!=null&&reader.isAlive())return;
        if(!saveIntent(this,true,state.binding,false)){finish("无法保存顶部接收设置");return;}
        linkReady=false;generation++;
        Job job=active;if(job!=null)job.cancel();
        binding=state.binding;
        HttpsURLConnection current=link;if(current!=null)current.disconnect();
        synchronized(reconnect){reconnect.notifyAll();}
        if(reader==null||!reader.isAlive()){reader=new Thread(this::connect,"interconnect-top-receive");reader.start();}
    }
    private void update(String message){
        // Only the initial foreground promotion is required for reception.
        // Optional notification updates must not take down a live reader.
        try{showStatus(message,false);}catch(RuntimeException unavailable){/* Keep status available to the Activity. */}
    }
    private synchronized void showStatus(String message,boolean promote){
        if(stopping)return;
        status=message;
        NotificationManager manager=getSystemService(NotificationManager.class);
        if(promote)manager.createNotificationChannel(new NotificationChannel(CHANNEL,"电脑顶部接收",NotificationManager.IMPORTANCE_LOW));
        PendingIntent open=PendingIntent.getActivity(this,0,new Intent(this,HomeActivity.class).putExtra("page","files"),PendingIntent.FLAG_IMMUTABLE|PendingIntent.FLAG_UPDATE_CURRENT);
        PendingIntent stop=PendingIntent.getService(this,0,new Intent(this,TopReceiveService.class).setAction(STOP),PendingIntent.FLAG_IMMUTABLE|PendingIntent.FLAG_UPDATE_CURRENT);
        int icon=getResources().getIdentifier("ic_down","drawable",getPackageName());
        Notification notice=new Notification.Builder(this,CHANNEL).setSmallIcon(icon)
            .setContentTitle("互联 · 顶部接收").setContentText(message).setContentIntent(open).setOngoing(true)
            .addAction(new Notification.Action.Builder(null,"暂停",stop).build()).build();
        if(promote)startForeground(NOTIFICATION,notice,ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE);
        else manager.notify(NOTIFICATION,notice);
    }
    private void checkBinding()throws Exception{
        if(stopping||binding==null||!binding.equals(SyncEngine.get(this).state().binding))throw new IOException("配对已变化");
    }
    private JSONObject target()throws Exception{checkBinding();return CompanionClient.currentTarget(this,binding);}
    private static JSONObject post(JSONObject pair,String route,JSONObject body)throws Exception{
        return PinnedClient.post(pair,"/v3/topdrop/"+route,pair.getString("token"),body.toString().getBytes(StandardCharsets.UTF_8));
    }
    static void reportFeatures(){
        TopReceiveService service=running;
        if(service!=null)service.queueFeatureState();
    }
    private void queueFeatureState(){
        synchronized(featureGate){
            if(stopping||binding==null||!linkReady)return;
            // Keep only one in-flight request and one dirty bit. No event carries
            // a snapshot into the executor; the worker reads the newest state.
            featureDirty=true;
            if(featureSending)return;
            featureSending=true;
            try{controls.execute(this::sendFeatureStates);}
            catch(RejectedExecutionException stopped){featureSending=false;featureDirty=false;}
        }
    }
    private boolean featureOwner(long ownerGeneration,String ownerBinding,HttpsURLConnection ownerLink){
        return !stopping&&linkReady&&generation==ownerGeneration&&ownerBinding.equals(binding)&&link==ownerLink;
    }
    private static boolean optionalFlag(java.util.function.BooleanSupplier read){
        try{return read.getAsBoolean();}catch(RuntimeException unavailable){return false;}
    }
    private void sendFeatureStates(){
        for(;;){
            final long ownerGeneration;final String ownerBinding,currentLink,currentNonce;final HttpsURLConnection ownerLink;
            synchronized(featureGate){
                if(stopping||!linkReady||binding==null||!featureDirty){featureSending=false;featureDirty=false;return;}
                featureDirty=false;ownerGeneration=generation;ownerBinding=binding;ownerLink=link;
                currentLink=linkId;currentNonce=heartbeatNonce;
            }
            try{
                JSONObject destination=CompanionClient.currentTarget(this,ownerBinding);
                // A denied optional status query is not a lost file link. The
                // authenticated target, binding and nonce checks stay mandatory.
                boolean notices=optionalFlag(()->NoticeMirrorService.authorized(this));
                boolean cast=optionalFlag(ScreenPreviewService::active);
                String consent;
                try{consent=PhoneClipboard.consent(this,ownerBinding);}catch(RuntimeException unavailable){consent="";}
                JSONObject body=new JSONObject().put("notificationsAuthorized",notices)
                    .put("notificationsEnabled",notices&&optionalFlag(()->NoticeMirrorService.enabled(this,ownerBinding)))
                    .put("castActive",cast).put("controlActive",cast&&optionalFlag(()->ScreenPreviewService.controlRequested()&&CastAccessibilityService.available()))
                    .put("accessibilityAuthorized",optionalFlag(()->CastAccessibilityService.enabled(this)))
                    .put("clipboardEnabled",!consent.isEmpty()).put("clipboardConsent",consent)
                    .put("linkId",currentLink).put("heartbeat",currentNonce);
                if(!featureOwner(ownerGeneration,ownerBinding,ownerLink)||!currentLink.equals(linkId)||!currentNonce.equals(heartbeatNonce)){
                    synchronized(featureGate){featureDirty=featureDirty||linkReady;}
                    continue;
                }
                post(destination,"feature-state",body);
            }catch(Exception unavailable){
                synchronized(featureGate){
                    if(featureOwner(ownerGeneration,ownerBinding,ownerLink)){
                        // Never replay the failed sample. A newer challenge that
                        // arrived during its POST still needs its own response.
                        if(featureDirty&&!currentNonce.equals(heartbeatNonce))continue;
                        featureSending=false;featureDirty=false;return;
                    }
                }
                // An already queued ready/event for a new connection is a new
                // report, never a retry of the failed old connection's snapshot.
            }
        }
    }
    // Wi-Fi loss and recovery can arrive in the same 500 ms window. Keep
    // one trailing signal so a failed leading attempt cannot sleep for 30 s.
    private boolean networkPending;
    private HttpsURLConnection pendingNetworkLink;
    private final Runnable networkSettled=()->{
        HttpsURLConnection observed;
        synchronized(retry){
            if(stopping||!networkPending)return;
            networkPending=false;
            observed=pendingNetworkLink;pendingNetworkLink=null;
            // A ready channel established after the burst has already recovered.
            if(linkReady&&link!=observed)return;
            retry.wake(SystemClock.elapsedRealtime());
        }
        wakeConnection(observed);
    };
    private void networkChanged(){
        HttpsURLConnection observed=link;
        synchronized(retry){
            if(stopping)return;
            if(!retry.networkChanged(SystemClock.elapsedRealtime())){
                pendingNetworkLink=linkReady?observed:null;
                if(!networkPending)networkPending=main.postDelayed(networkSettled,500);
                return;
            }
            if(networkPending){main.removeCallbacks(networkSettled);networkPending=false;pendingNetworkLink=null;}
        }
        wakeConnection(observed);
    }
    private void wakeConnection(HttpsURLConnection observed){
        if(stopping)return;
        TrustedPeerDiscovery.networkChanged(this);
        // A new LAN can make a blocked old control socket useless. Wake it
        // promptly, but do not interrupt a committed file merely because another
        // interface appeared; its socket failure follows the normal fail path.
        Job job=active;HttpsURLConnection current=link;
        if(current!=null&&current==observed&&(job==null||!job.committed))current.disconnect();
        synchronized(reconnect){reconnect.notifyAll();}
    }
    private void awaitReconnect(int delay,long observed,long attemptGeneration)throws InterruptedException{
        long end=SystemClock.elapsedRealtime()+delay;
        synchronized(reconnect){
            while(!stopping&&generation==attemptGeneration&&retry.version()==observed){
                long left=end-SystemClock.elapsedRealtime();if(left<=0)break;reconnect.wait(left);
            }
        }
    }
    private void waitForStopOrNewBinding(long networkVersion,long attemptGeneration){
        try{awaitReconnect(1000,networkVersion,attemptGeneration);}catch(InterruptedException ignored){}
    }
    private void connect(){
        while(!stopping){
            long attemptGeneration=generation,networkVersion=retry.version();
            HttpsURLConnection current=null;
            String attemptBinding=binding,attemptLink="";
            try {
                checkBinding();
                JSONObject pair=TrustedPeerDiscovery.resolve(this,binding,()->stopping||attemptGeneration!=generation);
                if(attemptGeneration!=generation)continue;
                linkReady=false;linkId="";heartbeatNonce="";
                current=PinnedClient.open(pair,"/v3/topdrop/link",pair.getString("token"));link=current;
                current.setReadTimeout(25000);byte[] request="{\"heartbeat\":1,\"clipboard\":1}".getBytes(StandardCharsets.UTF_8);current.setFixedLengthStreamingMode(request.length);
                current.setRequestProperty("Content-Type","application/json");try(OutputStream out=current.getOutputStream()){out.write(request);}
                PinnedClient.requireSuccess(current);
                if(current.getContentType()==null||!current.getContentType().startsWith("application/x-ndjson"))throw new IOException("接收端版本不匹配");
                try(BufferedInputStream input=new BufferedInputStream(current.getInputStream())){
                    byte[] line=new byte[32768];
                    while(!stopping&&attemptGeneration==generation){
                        checkBinding();JSONObject event=CompanionClient.readCastCommand(input,line);
                        if(attemptGeneration!=generation)break;
                        String type=event.optString("type");
                        if("ready".equals(type)||"ping".equals(type)){
                            linkId=event.optString("linkId","");heartbeatNonce=event.optString("nonce","");
                            if("ready".equals(type)){
                                attemptLink=linkId;PhoneClipboard.link(attemptBinding,attemptLink);
                                linkReady=true;retry.connected();
                                try{TrustedPeerDiscovery.learnConnected(this,binding,current);}catch(RuntimeException unavailable){/* Keep the authenticated legacy connection usable. */}
                                update("已连接 · 可从电脑顶部发送");
                            }
                            reportFeatures();
                        }
                        else if("clipboard".equals(type)&&attemptLink.equals(event.optString("linkId")))PhoneClipboard.hint(attemptBinding,attemptLink,event);
                        else if("feature".equals(type))FeatureRequests.accept(this,event);
                        else if("prepare".equals(type)){
                            cancelUncommitted();Job job=new Job(event,pair);active=job;files.execute(()->receive(job));
                        }else if("commit".equals(type)){Job job=active;if(job!=null&&job.id.equals(event.optString("id")))job.commit();}
                        else if("cancel".equals(type)){Job job=active;if(job!=null&&job.id.equals(event.optString("id")))job.cancel();}
                    }
                }
            }catch(Exception error){
                cancelUncommitted();if(stopping)break;
                if(attemptGeneration!=generation)continue;
                if(error instanceof PinnedClient.HttpFailure){PinnedClient.HttpFailure http=(PinnedClient.HttpFailure)error;
                    if(ReceiveLifecycle.revoked(http.status,http.code)){
                        main.post(()->{if(generation==attemptGeneration){saveIntent(this,false,binding,false);finish("电脑已撤销授权，请重新配对");}});
                        waitForStopOrNewBinding(networkVersion,attemptGeneration);continue;
                    }
                    if(http.status==404){main.post(()->{if(generation==attemptGeneration)finish("需要配套的顶部接收电脑端");});waitForStopOrNewBinding(networkVersion,attemptGeneration);continue;}
                }
                if(error instanceof SecurityException){main.post(()->{if(generation==attemptGeneration)finish("请允许局域网访问后恢复接收");});waitForStopOrNewBinding(networkVersion,attemptGeneration);continue;}
                update("连接中断 · 等待电脑");
            }finally{
                PhoneClipboard.offline(attemptBinding,attemptLink);
                if(link==current){linkReady=false;link=null;linkId="";heartbeatNonce="";}
                if(current!=null)current.disconnect();
            }
            if(stopping)break;
            try{awaitReconnect(retry.failureDelay(),networkVersion,attemptGeneration);}
            catch(InterruptedException interrupted){if(stopping)break;}
        }
    }
    private void cancelUncommitted(){Job job=active;if(job!=null&&!job.committed)job.cancel();}
    private final class Job {
        final String id;final JSONArray entries;final JSONObject pair;final long ownerGeneration=generation;
        volatile boolean canceled,committed;volatile HttpsURLConnection data;
        private boolean receiving;
        synchronized boolean beginReceive(){if(receiving)return false;receiving=true;return true;}
        Job(JSONObject packet,JSONObject target)throws Exception{
            id=packet.getString("id");entries=packet.getJSONArray("files");pair=target;
            if(!id.matches("[0-9a-f-]{36}")||entries.length()<1||entries.length()>16)throw new IOException("文件清单无效");
        }
        synchronized void commit(){committed=true;notifyAll();}
        synchronized void cancel(){canceled=true;notifyAll();HttpsURLConnection c=data;if(c!=null)c.disconnect();}
        void check()throws Exception{checkBinding();if(canceled||ownerGeneration!=generation)throw new IOException("传输已撤销");}
        synchronized void awaitCommit()throws Exception{long end=SystemClock.elapsedRealtime()+35000;
            while(!committed&&!canceled&&!stopping){long left=end-SystemClock.elapsedRealtime();if(left<=0)throw new IOException("承接已超时");wait(Math.min(1000,left));check();}check();}
    }
    private void download(Job job,int index,String stage,long expected,OutputStream output,MessageDigest digest)throws Exception{
        job.check();HttpsURLConnection c=PinnedClient.open(job.pair,"/v3/topdrop/data",job.pair.getString("token"));job.data=c;
        try {
            byte[] request=new JSONObject().put("id",job.id).put("index",index).put("stage",stage).toString().getBytes(StandardCharsets.UTF_8);
            c.setRequestProperty("Content-Type","application/json");c.setFixedLengthStreamingMode(request.length);
            try(OutputStream out=c.getOutputStream()){out.write(request);}PinnedClient.requireSuccess(c);
            if(c.getContentLengthLong()!=expected)throw new IOException("文件长度不匹配");
            byte[] buffer=new byte[256*1024];long count=0;
            try(InputStream input=c.getInputStream()){int n;while((n=input.read(buffer))!=-1){job.check();count+=n;if(count>expected)throw new IOException("文件超出预期长度");output.write(buffer,0,n);digest.update(buffer,0,n);}}
            if(count!=expected)throw new EOFException("文件不完整");output.flush();
        }finally{job.data=null;c.disconnect();}
    }
    // Only small saved receipts may be retried. Content/publication is never replayed.
    private boolean confirmSaved(Job job,int index){
        for(int attempt=0;attempt<2;attempt++){
            try{
                job.check();JSONObject destination=target();job.check();
                if(!job.pair.getString("token").equals(destination.getString("token")))return false;
                if(post(destination,"saved",new JSONObject().put("id",job.id).put("index",index)).optBoolean("saved",false))return true;
                return false;
            }catch(Exception error){
                if(!(error instanceof IOException)||error instanceof PinnedClient.HttpFailure
                        &&((PinnedClient.HttpFailure)error).status<500)return false;
            }
        }
        return false;
    }
    private String savedStatus(int saved,int total,boolean unknown){
        if(saved==total)return unknown?"已保存 "+saved+" 个文件 · 电脑确认未知，请勿重复发送":"接收完成 · 已保存到下载/互联";
        return "已保存 "+saved+"/"+total+" 个文件"+(unknown?" · 电脑确认未知":"")+" · 其余未保存，请勿重发已保存文件";
    }
    private void receive(Job job){
        if(!job.beginReceive())return;
        File directory=new File(getCacheDir(),"topdrop-"+job.id);File[] parts=new File[job.entries.length()];
        boolean[] publishedFiles=new boolean[parts.length];int saved=0,confirmed=0,index=0;boolean confirmationUnknown=false;
        try {
            if(!directory.mkdir())throw new IOException("无法创建临时缓存");long total=0,preTotal=0;
            MessageDigest[] digests=new MessageDigest[parts.length];
            for(int i=0;i<parts.length;i++){
                index=i;job.check();JSONObject entry=job.entries.getJSONObject(i);long size=entry.getLong("size"),pre=entry.getLong("pre");
                if(!entry.optString("transferId").matches("[0-9a-f-]{36}"))throw new IOException("文件标识无效");
                if(entry.getInt("index")!=i||size<0||size>10L*1024*1024*1024||pre<0||pre>size)throw new IOException("文件清单无效");
                total+=size;preTotal+=pre;if(total>10L*1024*1024*1024||preTotal>8L*1024*1024)throw new IOException("文件清单超限");
                digests[i]=MessageDigest.getInstance("SHA-256");parts[i]=new File(directory,i+".part");
                try(FileOutputStream out=new FileOutputStream(parts[i])){if(pre>0||size==0)download(job,i,"pre",pre,out,digests[i]);out.getFD().sync();}
            }
            job.awaitCommit();update("正在接收 "+parts.length+" 个文件…");
            for(int i=0;i<parts.length;i++){
                index=i;job.check();JSONObject entry=job.entries.getJSONObject(i);Uri pending=null;boolean published=false;
                try {
                    ContentValues values=new ContentValues();String name=entry.getString("name").replaceAll("[\\\\/\\p{Cntrl}]","_");
                    if(name.isEmpty()||name.length()>255)throw new IOException("文件名无效");
                    values.put(MediaStore.Downloads.DISPLAY_NAME,name);values.put(MediaStore.Downloads.MIME_TYPE,"application/octet-stream");
                    values.put(MediaStore.Downloads.RELATIVE_PATH,Environment.DIRECTORY_DOWNLOADS+"/互联");values.put(MediaStore.Downloads.IS_PENDING,1);
                    pending=getContentResolver().insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI,values);if(pending==null)throw new IOException("无法保存到下载");
                    rememberPending(pending);
                    try(OutputStream out=getContentResolver().openOutputStream(pending,"w")){
                        if(out==null)throw new IOException("无法写入下载");
                        try(InputStream pre=new FileInputStream(parts[i])){byte[] buffer=new byte[256*1024];int n;while((n=pre.read(buffer))!=-1){job.check();out.write(buffer,0,n);}}
                        long remaining=entry.getLong("size")-entry.getLong("pre");if(remaining>0)download(job,i,"rest",remaining,out,digests[i]);out.flush();
                    }
                    job.check();String hash=PinnedClient.hex(digests[i].digest());
                    post(job.pair,"verify",new JSONObject().put("id",job.id).put("index",i).put("sha256",hash));
                    // Record publication before any journal/history/receipt operation can throw.
                    target();job.check();ContentValues done=new ContentValues();done.put(MediaStore.Downloads.IS_PENDING,0);
                    if(getContentResolver().update(pending,done,null,null)!=1)throw new IOException("无法完成保存");
                    published=true;publishedFiles[i]=true;saved++;forgetPending(pending);
                    FileEngine.get(this).recordTopReceived(new JSONObject().put("transferId",entry.getString("transferId"))
                        .put("name",name).put("size",entry.getLong("size")).put("complete",true).put("completedAt",System.currentTimeMillis()));
                    if(!confirmSaved(job,i)){
                        confirmationUnknown=true;
                        // Do not save later entries while the PC cannot confirm this one.
                        break;
                    }
                    confirmed++;
                }finally{if(pending!=null&&!published){getContentResolver().delete(pending,null,null);forgetPending(pending);}}
                parts[i].delete();
            }
            if(!stopping&&job.ownerGeneration==generation)update(savedStatus(saved,parts.length,confirmationUnknown));
        }catch(Exception error){
            if(!stopping&&job.ownerGeneration==generation){
                if(saved>0)update(savedStatus(saved,parts.length,saved>confirmed));
                else if(!job.canceled)update(job.committed?"接收未完成 · 尚未保存文件":"承接已撤销");
                // A published file must never be reported as a failed save.
                if(!job.canceled&&!publishedFiles[index]){
                    try{job.check();post(target(),"failed",new JSONObject().put("id",job.id).put("index",index).put("notSaved",true));}
                    catch(Exception ignored){}
                }
            }
        }finally{for(File part:parts)if(part!=null)part.delete();directory.delete();if(active==job)active=null;}
    }
    // Only our own unexposed MediaStore rows are journaled, so process death
    // cannot leave incomplete files visible or delete a completed user file.
    private synchronized void rememberPending(Uri uri){getSharedPreferences("topdrop-pending",MODE_PRIVATE).edit().putBoolean(uri.toString(),true).commit();}
    private synchronized void forgetPending(Uri uri){getSharedPreferences("topdrop-pending",MODE_PRIVATE).edit().remove(uri.toString()).commit();}
    @Override public void onCreate(){super.onCreate();
        UserManager users=getSystemService(UserManager.class);
        if(users==null||!users.isUserUnlocked()){stopSelf();return;}
        engine=SyncEngine.get(this);engine.addListener(pairListener);
        try{
            networkManager=getSystemService(ConnectivityManager.class);
            NetworkRequest request=new NetworkRequest.Builder().clearCapabilities()
                .addTransportType(NetworkCapabilities.TRANSPORT_WIFI).addTransportType(NetworkCapabilities.TRANSPORT_ETHERNET).build();
            networkManager.registerNetworkCallback(request,networkCallback);networkRegistered=true;
        }catch(RuntimeException unavailable){networkRegistered=false;}
        NoticeMirrorService.listen(featureListener);ScreenPreviewService.listen(featureListener);CastAccessibilityService.listen(controlListener);files.execute(()->{
        for(String raw:getSharedPreferences("topdrop-pending",MODE_PRIVATE).getAll().keySet()){
            Uri uri=Uri.parse(raw);try(android.database.Cursor c=getContentResolver().query(uri,new String[]{MediaStore.Downloads.IS_PENDING},null,null,null)){
                if(c!=null&&c.moveToFirst()&&c.getInt(0)==1)getContentResolver().delete(uri,null,null);
            }catch(Exception ignored){}forgetPending(uri);
        }
        File[] stale=getCacheDir().listFiles((dir,name)->name.matches("topdrop-[0-9a-f-]{36}"));
        if(stale!=null)for(File dir:stale){File[] entries=dir.listFiles();if(entries!=null)for(File file:entries)if(file.getName().matches("[0-9]+\\.part"))file.delete();dir.delete();}
    });}
    private void finish(String message){
        if(stopping)return;
        shutdown(message);stopSelf();
    }
    private void shutdown(String message){
        synchronized(this){stopping=true;linkReady=false;status=message;generation++;}
        synchronized(retry){networkPending=false;pendingNetworkLink=null;main.removeCallbacks(networkSettled);}
        PhoneClipboard.offline(binding,linkId);
        Job job=active;if(job!=null)job.cancel();HttpsURLConnection c=link;if(c!=null)c.disconnect();
        synchronized(reconnect){reconnect.notifyAll();}
        if(reader!=null)reader.interrupt();stopForeground(STOP_FOREGROUND_REMOVE);
    }
    @Override public void onDestroy(){
        // A system teardown must not call stopSelf and cancel sticky recreation.
        if(!stopping)shutdown("接收服务已结束，等待系统恢复");
        if(running==this)running=null;
        if(engine!=null)engine.removeListener(pairListener);
        if(networkRegistered)try{networkManager.unregisterNetworkCallback(networkCallback);}catch(RuntimeException ignored){}
        networkRegistered=false;networkAddresses.clear();
        NoticeMirrorService.unlisten(featureListener);ScreenPreviewService.unlisten(featureListener);CastAccessibilityService.unlisten(controlListener);
        files.shutdownNow();controls.shutdownNow();super.onDestroy();
        String deferred;
        synchronized(TopReceiveService.class){deferred=restartAfterStop;restartAfterStop=null;}
        if(deferred!=null){
            UserManager users=getSystemService(UserManager.class);
            if(users!=null&&users.isUserUnlocked()){
                SharedPreferences saved=policy(this);
                if(deferred.equals(saved.getString("requestedBinding",""))
                        &&ReceiveLifecycle.canRestore(saved.getBoolean("requested",false),deferred,saved.getString("pausedBinding","")))
                    requestStart(getApplicationContext(),deferred);
            }
        }
    }
}
