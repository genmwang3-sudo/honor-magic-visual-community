package lab.magiccalendar;

import android.content.Context;
import java.io.*;
import java.lang.reflect.*;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.security.cert.Certificate;
import java.util.*;
import java.util.concurrent.*;
import java.util.concurrent.atomic.*;
import java.util.function.*;
import javax.net.ssl.HttpsURLConnection;
import org.json.JSONArray;
import org.json.JSONObject;

/** Real production FileEngine/FileStreamClient entry points, with owned bytes and deterministic platform boundaries. */
public final class FileAuthorizationChecks {
    static final String ORIGINAL="https://192.168.1.8:18451",MOVED="https://192.168.1.9:18453";
    static final String PIN="a".repeat(64),NEXT_PIN="b".repeat(64),TOKEN="c".repeat(64),NEW_TOKEN="d".repeat(64),PEER="e".repeat(64);
    static final AtomicInteger count=new AtomicInteger();
    static final List<String> cases=new ArrayList<>();
    static volatile FakePeer peer;
    static int sequence;
    static void check(String name,boolean condition){if(!condition)throw new AssertionError(name);count.incrementAndGet();}
    static void until(String name,BooleanSupplier done)throws Exception{
        long end=System.nanoTime()+5_000_000_000L;
        while(!done.getAsBoolean()){if(System.nanoTime()>end)throw new AssertionError("Timed out: "+name);Thread.sleep(2);}
    }
    static JSONObject pair(String endpoint,String pin,String token){return new JSONObject().put("endpoint",endpoint).put("pin",pin).put("token",token);}
    static String tag(JSONObject pair)throws Exception{return PeerTrust.digest(pair.getString("token").getBytes(StandardCharsets.US_ASCII));}
    static Object field(Object value,String name)throws Exception{Field f=FileEngine.class.getDeclaredField(name);f.setAccessible(true);return f.get(value);}
    static void instance(FileEngine value)throws Exception{Field f=FileEngine.class.getDeclaredField("instance");f.setAccessible(true);f.set(null,value);}
    static JSONObject copy(JSONObject value){return new JSONObject(value.toString());}
    static void caseDone(String name){cases.add(name);}

    static final class Gate {
        final CountDownLatch entered=new CountDownLatch(1),release=new CountDownLatch(1);
        void block()throws IOException{
            entered.countDown();
            try{if(!release.await(5,TimeUnit.SECONDS))throw new IOException("Fixture gate timed out");}
            catch(InterruptedException e){Thread.currentThread().interrupt();throw new IOException(e);}
        }
        void reached()throws Exception{check("deterministic boundary reached",entered.await(5,TimeUnit.SECONDS));}
        void unblock(){release.countDown();}
    }
    static final class Fixture implements AutoCloseable {
        final Context context;final PrivateStore store;final SyncEngine sync;final FileEngine files;
        final JSONObject original,job;final String stable;final byte[] bytes;final Path payload;final FakePeer server;
        Fixture()throws Exception{this(false,false,j->{});}
        Fixture(boolean legacyPair,boolean legacyJob,Consumer<JSONObject> editJob)throws Exception{this(legacyPair,legacyJob,editJob,3*FileStreamClient.BUFFER);}
        Fixture(boolean legacyPair,boolean legacyJob,Consumer<JSONObject> editJob,int byteCount)throws Exception{
            Path root=Path.of(System.getProperty("fixture.root")).resolve("case-"+(++sequence));Files.createDirectories(root);
            context=new Context(root.toFile());store=new PrivateStore(context);TrustedPeerDiscovery.reset();
            if(legacyPair)store.fixtureSeedRaw(pair(ORIGINAL,PIN,TOKEN));else store.savePair(pair(ORIGINAL,PIN,TOKEN));
            original=store.loadPair();stable=SyncEngine.bindingId(original);
            bytes=new byte[byteCount];for(int i=0;i<bytes.length;i++)bytes[i]=(byte)(i*31+7);
            job=new JSONObject().put("transferId",UUID.randomUUID().toString()).put("name","owned-fixture.bin").put("endpoint",ORIGINAL).put("pin",PIN)
                .put("size",(long)bytes.length).put("sha256",PeerTrust.digest(bytes));
            if(!legacyJob)job.put("targetBinding",stable).put("pairTag",tag(original));
            editJob.accept(job);
            store.write("file-upload-v3.json",job.toString().getBytes(StandardCharsets.UTF_8));
            payload=root.resolve("tx-"+job.getString("transferId")+".bin");Files.write(payload,bytes);
            server=new FakePeer(copy(job),bytes);peer=server;sync=new SyncEngine(context);files=FileEngine.get(context);
            idle();
        }
        void idle()throws Exception{((ExecutorService)field(files,"worker")).submit(()->{}).get(5,TimeUnit.SECONDS);if(files.state().busy)throw new AssertionError("FileEngine worker barrier left busy state");}
        void cleanTask(String reason)throws Exception{
            check(reason+": operation binding cleared","".equals(field(files,"operationBinding")));
            check(reason+": connection reference cleared",field(files,"connection")==null);
        }
        void restoreDownload(long checkpoint)throws Exception{
            JSONObject saved=copy(job).put("received",checkpoint).put("complete",false);store.write("file-download-v3.json",saved.toString().getBytes(StandardCharsets.UTF_8));
            Field field=FileEngine.class.getDeclaredField("download");field.setAccessible(true);field.set(files,saved);
            Files.write(context.getFilesDir().toPath().resolve("rx-"+job.getString("transferId")+".bin"),Arrays.copyOf(bytes,(int)checkpoint));
        }
        JSONObject saved(String name)throws Exception{byte[] raw=store.read(name);return raw==null?null:new JSONObject(new String(raw,StandardCharsets.UTF_8));}
        void replaceAuthorization()throws Exception{store.savePair(pair(ORIGINAL,PIN,NEW_TOKEN));sync.fixturePublish();}
        JSONObject migrate()throws Exception{
            JSONObject now=store.loadPair();
            JSONObject moved=store.compareAndSetTransport(stable,now.optLong("transportRevision",0),MOVED,PEER,NEXT_PIN);
            check("trusted store migration accepted",moved!=null);sync.fixturePublish();return moved;
        }
        public void close()throws Exception{
            TrustedPeerDiscovery.beforeReturn=()->{};
            for(FakeConnection c:server.connections)c.disconnect();
            files.cancel();ExecutorService worker=(ExecutorService)field(files,"worker");worker.shutdownNow();
            if(!worker.awaitTermination(5,TimeUnit.SECONDS))throw new AssertionError("FileEngine fixture worker leaked");
            sync.fixtureClose();instance(null);
        }
    }

    static final class FakePeer {
        final JSONObject meta;final byte[] payload;
        final List<FakeConnection> connections=new CopyOnWriteArrayList<>();
        final AtomicLong uploadBytes=new AtomicLong(),downloadBytes=new AtomicLong();
        volatile Gate uploadGate,downloadGate,openGate;volatile String blockedOpenRoute="";
        volatile boolean failOffers,badLegacyProof,gallery;
        FakePeer(JSONObject meta,byte[] payload){this.meta=meta;this.payload=payload;}
        HttpsURLConnection open(JSONObject pair,String route,String token)throws Exception{
            if(!token.equals(pair.getString("token")))throw new IOException("Fixture bearer mismatch");
            FakeConnection c=new FakeConnection(this,new URL(pair.getString("endpoint")+route),token);connections.add(c);
            Gate gate=openGate;if(gate!=null&&route.equals(blockedOpenRoute))gate.block();
            return c;
        }
        int calls(String route){return (int)connections.stream().filter(c->c.getURL().getPath().equals(route)).count();}
        FakeConnection latest(String route){return connections.stream().filter(c->c.getURL().getPath().equals(route)).reduce((a,b)->b).orElseThrow();}
    }
    static final class FakeConnection extends HttpsURLConnection {
        final FakePeer server;final String bearer;final ByteArrayOutputStream request=new ByteArrayOutputStream();
        volatile boolean disconnected;boolean uploadBlocked,downloadBlocked;int position;
        FakeConnection(FakePeer server,URL url,String bearer){super(url);this.server=server;this.bearer=bearer;}
        String route(){return url.getPath();}
        void alive()throws IOException{if(disconnected)throw new IOException("Owned fake HTTPS connection disconnected");}
        public void disconnect(){
            disconnected=true;
            if(route().startsWith("/v2/files/upload/")&&server.uploadGate!=null)server.uploadGate.unblock();
            if(route().equals("/v2/files/download")&&server.downloadGate!=null)server.downloadGate.unblock();
        }
        public boolean usingProxy(){return false;}public void connect()throws IOException{alive();}
        public String getCipherSuite(){return "FAKE-NO-SOCKET";}
        public Certificate[] getLocalCertificates(){return new Certificate[0];}
        public Certificate[] getServerCertificates(){return new Certificate[0];}
        public OutputStream getOutputStream()throws IOException{
            alive();return new OutputStream(){
                public void write(int value)throws IOException{write(new byte[]{(byte)value},0,1);}
                public void write(byte[] bytes,int offset,int size)throws IOException{
                    alive();
                    if(route().startsWith("/v2/files/upload/")){
                        if(!uploadBlocked&&server.uploadGate!=null&&server.uploadBytes.get()>=FileStreamClient.BUFFER){uploadBlocked=true;server.uploadGate.block();}
                        alive();server.uploadBytes.addAndGet(size);
                    }else request.write(bytes,offset,size);
                }
            };
        }
        public int getResponseCode()throws IOException{alive();return server.failOffers&&route().equals("/v1/files/offers")?503:200;}
        public InputStream getErrorStream(){return new ByteArrayInputStream(new JSONObject().put("error","owned_fixture_failure").toString().getBytes(StandardCharsets.UTF_8));}
        JSONObject response()throws IOException{
            alive();String route=route();
            if(route.equals("/v1/files/offers"))return new JSONObject().put("files",new JSONArray());
            if(route.equals("/v1/files/capabilities"))return new JSONObject().put("protocol",FileStreamClient.STREAM).put("checkpointBytes",FileStreamClient.CHECKPOINT).put("maxFileBytes",FileStreamClient.MAX_FILE);
            if(server.gallery&&route.equals("/v1/files/begin")){
                // Use the current batch member's ID. Expected length and digest stay independently fixed.
                JSONObject start=new JSONObject(request.toString(StandardCharsets.UTF_8));
                server.meta.put("transferId",start.getString("transferId"));
            }
            JSONObject answer=new JSONObject().put("transferId",server.meta.getString("transferId")).put("size",server.meta.getLong("size"))
                .put("sha256",server.badLegacyProof&&route.equals("/v1/files/status")?"f".repeat(64):server.meta.getString("sha256"));
            if(route.equals("/v1/files/begin"))return answer.put("offset",0L);
            if(route.startsWith("/v2/files/upload/"))return answer.put("offset",server.meta.getLong("size"));
            if(route.equals("/v1/files/complete"))return answer.put("complete",true);
            if(route.equals("/v1/files/status"))return answer;
            throw new IOException("Unexpected production route in fixture: "+route);
        }
        long requestedOffset(){return route().equals("/v2/files/download")&&request.size()>0?new JSONObject(new String(request.toByteArray(),StandardCharsets.UTF_8)).getLong("offset"):0;}
        public InputStream getInputStream()throws IOException{
            alive();
            if(route().equals("/v2/files/download")){position=(int)requestedOffset();return new InputStream(){
                public int read()throws IOException{byte[] one=new byte[1];int n=read(one,0,1);return n<0?-1:one[0]&255;}
                public int read(byte[] bytes,int offset,int limit)throws IOException{
                    alive();
                    if(!downloadBlocked&&server.downloadGate!=null&&position>=FileStreamClient.BUFFER){downloadBlocked=true;server.downloadGate.block();}
                    alive();if(position==server.payload.length)return -1;
                    int n=Math.min(limit,server.payload.length-position);System.arraycopy(server.payload,position,bytes,offset,n);position+=n;server.downloadBytes.addAndGet(n);return n;
                }
            };
            }
            return new ByteArrayInputStream(response().toString().getBytes(StandardCharsets.UTF_8));
        }
        public String getHeaderField(String name){
            if(name.equals("X-Transfer-Id"))return server.meta.getString("transferId");
            if(name.equals("X-File-SHA256"))return server.meta.getString("sha256");
            if(name.equals("X-File-Size"))return Long.toString(server.meta.getLong("size"));
            if(name.equals("X-Offset"))return Long.toString(requestedOffset());
            return null;
        }
        public String getContentType(){return "application/octet-stream";}
        public long getContentLengthLong(){return server.meta.getLong("size")-requestedOffset();}
    }

    static void baseline()throws Exception{
        try(Fixture f=new Fixture()){
            f.files.refreshOffers();f.idle();
            check("actual refreshOffers made exactly one guarded request",f.server.calls("/v1/files/offers")==1);
            check("actual discovery entered from pair()",TrustedPeerDiscovery.resolves.get()==1);
            check("control connection closed by production exchange",f.server.latest("/v1/files/offers").disconnected);
            check("successful task remains ready",f.files.state().result==FileEngine.Result.READY);
            f.cleanTask("success");
            f.files.retryUpload();f.idle();
            check("actual complete executed once",f.server.calls("/v1/files/complete")==1);
            check("actual FileStreamClient uploaded all owned bytes",f.server.uploadBytes.get()==f.bytes.length);
            check("actual task classified sent",f.files.state().result==FileEngine.Result.SENT);
            check("metadata saved complete",f.saved("file-upload-v3.json").optBoolean("complete"));
            f.cleanTask("completed upload");
            FileEngine.bindingPublished("f".repeat(64));
            check("completed task not canceled by later authorization publish",!((AtomicBoolean)field(f.files,"cancel")).get());
            check("owned source unchanged",Arrays.equals(f.bytes,Files.readAllBytes(f.payload)));
        }caseDone("actual-public-entry-success");
    }
    static void forgetUpload()throws Exception{
        try(Fixture f=new Fixture()){
            Gate gate=new Gate();f.server.uploadGate=gate;
            AtomicBoolean stoppedBeforeTombstone=new AtomicBoolean();
            f.store.memory.beforeClear=()->{
                try{stoppedBeforeTombstone.set(((AtomicBoolean)field(f.files,"cancel")).get()&&f.server.latest("/v2/files/upload/"+f.job.getString("transferId")).disconnected);}
                catch(Exception ignored){}
            };
            f.files.retryUpload();gate.reached();long sent=f.server.uploadBytes.get();
            f.sync.forgetPair();f.sync.worker.submit(()->{}).get(5,TimeUnit.SECONDS);
            check("forget interrupts before store tombstone",stoppedBeforeTombstone.get());f.idle();
            check("forgetPair published empty authorization",f.sync.published.binding.isEmpty()&&f.store.loadPair()==null);
            check("upload stopped after bounded first chunk",sent==FileStreamClient.BUFFER&&f.server.uploadBytes.get()==sent);
            check("cancelled upload never completes",f.server.calls("/v1/files/complete")==0);
            check("revoked upload never reports usage",f.context.shortcuts.used.isEmpty());
            check("forgotten task interrupted",f.files.state().result==FileEngine.Result.INTERRUPTED);
            FakeConnection old=f.server.latest("/v2/files/upload/"+f.job.getString("transferId"));
            boolean denied=false;try{old.getOutputStream().write(1);}catch(IOException expected){denied=true;}
            check("old HTTPS connection cannot accept another write",denied&&f.server.uploadBytes.get()==sent);
            check("cache and pending metadata preserved",Files.size(f.payload)==f.bytes.length&&!f.saved("file-upload-v3.json").optBoolean("complete"));
            f.cleanTask("forgotten upload");
        }caseDone("actual-forget-aborts-stream-upload");
    }
    static void forgetDownload()throws Exception{
        try(Fixture f=new Fixture()){
            Gate gate=new Gate();f.server.downloadGate=gate;
            f.files.receive(copy(f.job));gate.reached();long read=f.server.downloadBytes.get();
            f.sync.forgetPair();f.sync.worker.submit(()->{}).get(5,TimeUnit.SECONDS);f.idle();
            check("download stream disconnected",f.server.latest("/v2/files/download").disconnected);
            check("download stops at owned first chunk",read==FileStreamClient.BUFFER&&f.server.downloadBytes.get()==read);
            Path rx=f.context.getFilesDir().toPath().resolve("rx-"+f.job.getString("transferId")+".bin");
            check("partial cache retained without complete receipt",Files.size(rx)==read&&!f.saved("file-download-v3.json").optBoolean("complete"));
            check("incomplete receive cannot be saved as completed",!f.files.state().canSaveCurrentTransfer());
            f.cleanTask("forgotten download");
        }caseDone("actual-forget-aborts-stream-download");
    }
    static void staleDiscovery()throws Exception{
        try(Fixture f=new Fixture()){
            Gate gate=new Gate();TrustedPeerDiscovery.beforeReturn=gate::block;
            f.files.refreshOffers();gate.reached();f.replaceAuthorization();gate.unblock();f.idle();
            check("new pair has different stable binding",!f.stable.equals(f.sync.published.binding));
            check("late old discovery cannot open request",f.server.connections.isEmpty());
            check("stale target exits interrupted",f.files.state().result==FileEngine.Result.INTERRUPTED);
            f.cleanTask("late discovery");
        }caseDone("binding-checked-after-async-discovery");
    }
    static void staleOpen()throws Exception{
        try(Fixture f=new Fixture()){
            Gate gate=new Gate();f.server.openGate=gate;f.server.blockedOpenRoute="/v1/files/offers";
            f.files.refreshOffers();gate.reached();f.replaceAuthorization();gate.unblock();f.idle();
            FakeConnection late=f.server.latest("/v1/files/offers");
            check("late constructed connection closed before request body",late.disconnected&&late.request.size()==0);
            check("binding switch flagged active operation canceled",((AtomicBoolean)field(f.files,"cancel")).get());
            check("late connection task interrupted",f.files.state().result==FileEngine.Result.INTERRUPTED);
            f.cleanTask("late open");
        }caseDone("binding-rechecked-before-connection-use");
    }
    static void trustedMigration()throws Exception{
        try(Fixture f=new Fixture()){
            Gate gate=new Gate();f.server.uploadGate=gate;
            f.files.retryUpload();gate.reached();
            FakeConnection old=f.server.latest("/v2/files/upload/"+f.job.getString("transferId"));JSONObject moved=f.migrate();
            check("actual migration preserves stable binding",f.stable.equals(SyncEngine.bindingId(moved))&&f.sync.published.binding.equals(f.stable));
            check("same stable peer does not cancel active task",!((AtomicBoolean)field(f.files,"cancel")).get()&&!old.disconnected);
            gate.unblock();f.idle();
            check("trusted migration old authenticated flight completes",f.files.state().result==FileEngine.Result.SENT&&f.server.calls("/v1/files/complete")==1);
            check("no duplicate bytes after migration",f.server.uploadBytes.get()==f.bytes.length);
            f.cleanTask("trusted migration");
            f.files.refreshOffers();f.idle();
            check("next public request uses migrated locator",f.server.latest("/v1/files/offers").getURL().toString().startsWith(MOVED+"/"));
            check("old upload remains authorized under stable binding",SyncEngine.sameTarget(f.saved("file-upload-v3.json"),f.store.loadPair()));
        }caseDone("trusted-migration-keeps-current-flight-and-new-locator");
    }
    static void jobMatrix()throws Exception{
        try(Fixture f=new Fixture(false,false,j->j.put("targetBinding","f".repeat(64)))){
            f.files.retryUpload();f.idle();check("explicit foreign targetBinding refused before any network",f.server.connections.isEmpty()&&f.files.state().result==FileEngine.Result.INTERRUPTED);f.cleanTask("foreign target");
        }
        try(Fixture f=new Fixture(false,false,j->j.put("pairTag","f".repeat(64)))){
            f.files.retryUpload();f.idle();check("wrong pairTag refused even with correct stable ID",f.server.connections.isEmpty()&&f.files.state().result==FileEngine.Result.INTERRUPTED);f.cleanTask("foreign tag");
        }
        try(Fixture f=new Fixture()){
            f.replaceAuthorization();f.files.retryUpload();f.idle();
            check("replacement authorization cannot adopt old modern task",f.server.connections.isEmpty()&&f.files.state().result==FileEngine.Result.INTERRUPTED);
            check("old task remains unchanged after refusal",f.saved("file-upload-v3.json").getString("targetBinding").equals(f.stable));
        }
        try(Fixture f=new Fixture(true,true,j->{})){
            f.replaceAuthorization();f.files.retryUpload();f.idle();
            check("replacement pair cannot adopt old v22 untagged task",f.server.connections.isEmpty()&&f.files.state().result==FileEngine.Result.INTERRUPTED);
            check("savePair revokes legacy task eligibility",!f.store.loadPair().optBoolean("legacyJobsAllowed",true));
        }
        try(Fixture f=new Fixture(true,true,j->j.put("endpoint",MOVED))){
            f.files.retryUpload();f.idle();
            check("legacy task from other endpoint rejected",f.server.connections.isEmpty()&&f.files.state().result==FileEngine.Result.INTERRUPTED);
        }
        try(Fixture f=new Fixture(true,true,j->j.put("pairTag","f".repeat(64)))){
            f.files.retryUpload();f.idle();
            check("legacy task with wrong token tag rejected",f.server.connections.isEmpty()&&f.files.state().result==FileEngine.Result.INTERRUPTED);
        }caseDone("old-target-and-credential-task-guards");
    }
    static void legacyProof()throws Exception{
        try(Fixture f=new Fixture(true,true,j->{})){
            f.migrate();f.files.retryUpload();f.idle();
            check("qualified original v22 job survives trusted migration",f.files.state().result==FileEngine.Result.SENT);
            check("untagged job requires actual authenticated ownership query",f.server.calls("/v1/files/status")==1);
            check("ownership proof uses new verified locator",f.server.latest("/v1/files/status").getURL().toString().startsWith(MOVED+"/"));
            check("ownership proof adds current token tag",f.saved("file-upload-v3.json").getString("pairTag").equals(tag(f.store.loadPair())));
        }
        try(Fixture f=new Fixture(true,true,j->{})){
            f.server.badLegacyProof=true;f.files.retryUpload();f.idle();
            check("wrong server ownership proof prevents payload",f.files.state().result==FileEngine.Result.INTERRUPTED&&f.server.uploadBytes.get()==0);
            check("failed proof never tags or completes old job",!f.saved("file-upload-v3.json").has("pairTag")&&f.server.calls("/v1/files/complete")==0);
            f.cleanTask("legacy proof failure");
        }caseDone("v22-task-ownership-proof-and-migration");
    }
    static void pauseResume()throws Exception{
        try(Fixture f=new Fixture()){
            Gate gate=new Gate();f.server.uploadGate=gate;f.files.retryUpload();gate.reached();long before=f.server.uploadBytes.get();
            f.files.cancel();f.idle();
            check("manual pause disconnects in-flight transfer",f.server.latest("/v2/files/upload/"+f.job.getString("transferId")).disconnected);
            check("pause keeps valid pair and metadata",f.stable.equals(SyncEngine.bindingId(f.store.loadPair()))&&!f.saved("file-upload-v3.json").optBoolean("complete"));
            check("paused task stops writing",f.server.uploadBytes.get()==before);
            f.cleanTask("pause");
            f.server.uploadGate=null;f.server.uploadBytes.set(0);f.files.retryUpload();f.idle();
            check("explicit retry clears pause and uses current authorization",!((AtomicBoolean)field(f.files,"cancel")).get()&&f.files.state().result==FileEngine.Result.SENT);
            check("retry saves one success receipt",f.server.calls("/v1/files/complete")==1);
            f.cleanTask("resume");
        }caseDone("manual-pause-and-explicit-resume");
    }
    static void failedTask()throws Exception{
        try(Fixture f=new Fixture()){
            f.server.failOffers=true;f.files.refreshOffers();f.idle();
            check("failed real exchange disconnects",f.server.latest("/v1/files/offers").disconnected);
            check("HTTP error classified interrupted",f.files.state().result==FileEngine.Result.INTERRUPTED);
            f.cleanTask("HTTP failure");
            f.server.failOffers=false;f.files.refreshOffers();f.idle();
            check("next explicit task can run after failed cleanup",f.server.calls("/v1/files/offers")==2&&f.files.state().result==FileEngine.Result.READY);
            f.cleanTask("success after failure");
        }caseDone("failed-task-cleans-authorization-and-connection");
    }
    static void replaceDuringUpload()throws Exception{
        try(Fixture f=new Fixture()){
            Gate gate=new Gate();f.server.uploadGate=gate;f.files.retryUpload();gate.reached();long before=f.server.uploadBytes.get();
            f.replaceAuthorization();
            check("replacement publication disconnects old in-flight channel",f.server.latest("/v2/files/upload/"+f.job.getString("transferId")).disconnected);
            f.idle();int requests=f.server.connections.size();
            check("old flight does not finish under replacement authorization",f.server.uploadBytes.get()==before&&f.server.calls("/v1/files/complete")==0);
            f.cleanTask("replacement during upload");
            f.files.retryUpload();f.idle();
            check("new authorization cannot resume prior job",f.server.connections.size()==requests&&f.files.state().result==FileEngine.Result.INTERRUPTED);
            f.files.refreshOffers();f.idle();
            check("new independent request uses replacement credential",f.server.latest("/v1/files/offers").bearer.equals(NEW_TOKEN));
            check("old metadata binding stays intact",f.saved("file-upload-v3.json").getString("targetBinding").equals(f.stable));
        }caseDone("authorization-replacement-aborts-old-flight-and-job");
    }
    static void receiveCheckpointAcrossMigration()throws Exception{
        int size=(int)FileStreamClient.CHECKPOINT+2*FileStreamClient.BUFFER;
        try(Fixture f=new Fixture(false,false,j->{},size)){
            long checkpoint=FileStreamClient.CHECKPOINT;f.restoreDownload(checkpoint);
            List<Long> writes=new CopyOnWriteArrayList<>();
            f.store.memory.onWrite=(name,raw)->{if(name.equals("file-download-v3.json"))writes.add(new JSONObject(new String(raw,StandardCharsets.UTF_8)).getLong("received"));};
            f.migrate();f.files.receive(copy(f.job));f.idle();
            FakeConnection c=f.server.latest("/v2/files/download");
            check("actual receive resumes stored checkpoint after trusted locator move",c.requestedOffset()==checkpoint&&c.getURL().toString().startsWith(MOVED+"/"));
            check("actual receive does not rewrite checkpoint to zero for same stable pair",!writes.contains(0L)&&writes.contains((long)size));
            check("migrated receive requests remaining bytes only",f.server.downloadBytes.get()==size-checkpoint);
            check("migrated completed download retains original stable ownership",f.saved("file-download-v3.json").getString("targetBinding").equals(f.stable)&&f.files.state().result==FileEngine.Result.RECEIVED);
            Path rx=f.context.getFilesDir().toPath().resolve("rx-"+f.job.getString("transferId")+".bin");
            check("existing prefix and new tail validate as entire owned file",Arrays.equals(f.bytes,Files.readAllBytes(rx)));
            f.cleanTask("receive after migration");
        }
        try(Fixture f=new Fixture(false,false,j->{},size)){
            f.restoreDownload(FileStreamClient.CHECKPOINT);List<Long> writes=new CopyOnWriteArrayList<>();
            f.store.memory.onWrite=(name,raw)->{if(name.equals("file-download-v3.json"))writes.add(new JSONObject(new String(raw,StandardCharsets.UTF_8)).getLong("received"));};
            f.replaceAuthorization();f.files.receive(copy(f.job));f.idle();
            check("new pair explicit receive starts from zero rather than claiming old checkpoint",f.server.latest("/v2/files/download").requestedOffset()==0&&writes.contains(0L));
            check("new pair download is newly bound and tagged",f.saved("file-download-v3.json").getString("targetBinding").equals(f.sync.published.binding)&&!f.sync.published.binding.equals(f.stable)&&f.saved("file-download-v3.json").getString("pairTag").equals(tag(f.store.loadPair())));
            check("new explicit receive fetched every byte",f.server.downloadBytes.get()==size&&f.files.state().result==FileEngine.Result.RECEIVED);
            f.cleanTask("new pair explicit receive");
        }caseDone("actual-receive-preserves-trusted-checkpoint-and-rejects-new-pair-adoption");
    }
    static void authorizationProjection()throws Exception{
        try(Fixture f=new Fixture()){
            FileEngine.bindingPublished("");f.files.refreshOffers();f.idle();
            check("saved credential cannot bypass missing published authorization",f.server.connections.isEmpty()&&f.files.state().result==FileEngine.Result.INTERRUPTED);
            f.sync.fixturePublish();f.files.refreshOffers();f.idle();
            check("actual SyncEngine publish re-enables correct saved binding",f.server.calls("/v1/files/offers")==1&&f.files.state().result==FileEngine.Result.READY);
            f.cleanTask("published authorization");
        }caseDone("actual-sync-publication-is-required");
    }
    public static void main(String[] args)throws Exception{
        if(args.length>0){if(args[0].equals("--forget-upload"))forgetUpload();else if(args[0].equals("--job-guards"))jobMatrix();else if(args[0].equals("--late-open"))staleOpen();else throw new AssertionError("Unknown selector");return;}
        ShareTargetChecks.run();
        baseline();forgetUpload();forgetDownload();staleDiscovery();staleOpen();trustedMigration();jobMatrix();legacyProof();pauseResume();failedTask();replaceDuringUpload();receiveCheckpointAcrossMigration();authorizationProjection();
        System.out.println("{\"allPass\":true,\"count\":"+count.get()+",\"cases\":[\""+String.join("\",\"",cases)+"\"],\"productionFileEngine\":true,\"productionFileStreamClient\":true,\"actualExtractedSyncNotifications\":true,\"networkSocketsOpened\":false,\"apkBuilt\":false}");
    }
}
