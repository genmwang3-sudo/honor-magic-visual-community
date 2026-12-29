package lab.magiccalendar;

import android.content.Context;
import android.content.ContentResolver;
import android.database.Cursor;
import android.net.Uri;
import android.os.Handler;
import android.os.Looper;
import android.provider.OpenableColumns;
import org.json.JSONArray;
import org.json.JSONObject;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.*;
import java.util.concurrent.Executors;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.atomic.AtomicBoolean;

public final class FileEngine {
    private static final int CHUNK=1024*1024;
    private static final long MAX_FILE=FileStreamClient.MAX_FILE;
    private static volatile FileEngine instance;
    private static final Object BINDING_GATE=new Object();
    private static String authorizedBinding="";
    private String operationBinding="";
    private volatile javax.net.ssl.HttpsURLConnection connection;
    static void bindingPublished(String binding){
        javax.net.ssl.HttpsURLConnection interrupt=null;
        synchronized(BINDING_GATE){
            authorizedBinding=binding;FileEngine engine=instance;
            if(engine!=null&&!engine.operationBinding.isEmpty()&&!engine.operationBinding.equals(binding)){
                engine.cancel.set(true);interrupt=engine.connection;
            }
        }
        if(interrupt!=null)interrupt.disconnect();
    }
    public static synchronized FileEngine get(Context c){if(instance==null)instance=new FileEngine(c.getApplicationContext());return instance;}
    public interface Listener{void changed(State state);}
    enum Result { READY, SENT, RECEIVED, SAVED, INTERRUPTED }
    public static final class State{
        public final boolean busy,canSave,canRetryUpload,canRetryDownload;
        public final String message,offers,name,receivedId,history;
        public final int sharedRemaining;
        final Result result;
        State(boolean busy,String message,String offers,String name,String id,boolean save,boolean upload,boolean download,int sharedRemaining,String history,Result result){
            this.busy=busy;this.message=message;this.offers=offers;this.name=name;this.receivedId=id;this.canSave=save;
            this.canRetryUpload=upload;this.canRetryDownload=download;this.sharedRemaining=sharedRemaining;this.history=history;this.result=result;
        }
        boolean canSaveCurrentTransfer(){return !busy&&result==Result.RECEIVED&&canSave;}
    }
    private final Context context;private final PrivateStore store;private final Handler main=new Handler(Looper.getMainLooper());
    private final TransferHistory history;
    private final ExecutorService worker=Executors.newSingleThreadExecutor();private final AtomicBoolean busy=new AtomicBoolean(true),cancel=new AtomicBoolean();
    private final Set<Listener> listeners=new HashSet<>();private volatile State state=new State(true,"正在恢复传输状态…","[]","","",false,false,false,0,"[]",Result.READY);
    private JSONObject upload,download;private JSONArray offers=new JSONArray();private String message="就绪";
    private Result result=Result.READY;
    // Worker-owned. Android grants for the untouched files are temporary, so do not persist this queue.
    private SharedBatch sharedBatch;
    private static final class SharedBatch {
        final ArrayDeque<Uri> remaining;
        final int total;
        final JSONObject target;
        final boolean automatic;
        SharedBatch(List<Uri> files, JSONObject target, boolean automatic) {
            this.remaining = new ArrayDeque<>(files);
            this.total = files.size();
            this.target = target;
            this.automatic = automatic;
        }
    }
    interface Operation{void run()throws Exception;}
    void recordTopReceived(JSONObject receipt){worker.execute(()->{history.record(receipt,"receive");publish();});}
    private FileEngine(Context c){
        context=c;
        store=new PrivateStore(c);
        history=new TransferHistory(store);
        worker.execute(()->{
            history.load();
            try{
                upload=read("file-upload-v3.json");
                download=read("file-download-v3.json");
                history.record(upload,"send");
                history.record(download,"receive");
                message="选择一个文件发送，或查看电脑提供的文件。";
                long sentAt=completedAt(upload), receivedAt=completedAt(download);
                if(sentAt>=0&&sentAt>=receivedAt){
                    result=Result.SENT;
                    message=upload.optString("name");
                }else if(receivedAt>=0){
                    result=Result.RECEIVED;
                    message=download.optString("name");
                }
            }catch(Exception e){result=Result.INTERRUPTED;message=error(e);}
            finally{busy.set(false);publish();}
        });
    }
    public State state(){return state;}
    public void addListener(Listener l){listeners.add(l);l.changed(state);}
    public void removeListener(Listener l){listeners.remove(l);}
    public void cancel(){cancel.set(true);javax.net.ssl.HttpsURLConnection current=connection;if(current!=null)current.disconnect();}
    private void checkCancel()throws IOException{if(cancel.get())throw new IOException("已暂停；已确认的分块会保留，可继续传输");}
    private static long completedAt(JSONObject transfer){
        return transfer!=null&&transfer.optBoolean("complete")?transfer.optLong("completedAt"): -1;
    }
    private boolean task(String text,Operation operation){
        if(!busy.compareAndSet(false,true))return false;
        cancel.set(false);
        worker.execute(()->{
            result=Result.READY;
            message=text;
            publish();
            String sentTo=null;
            try{
                operation.run();
                if(result==Result.SENT&&!cancel.get())sentTo=operationBinding;
            }
            catch(Exception e){result=Result.INTERRUPTED;message=cancel.get()?"传输已暂停，可继续":error(e);}
            finally{synchronized(BINDING_GATE){operationBinding="";connection=null;}busy.set(false);publish();}
            if(sentTo!=null)ComputerShareTarget.sent(context,sentTo);
        });
        return true;
    }
    private static String error(Exception e) {
        if (e instanceof PinnedClient.HttpFailure) {
            PinnedClient.HttpFailure failure = (PinnedClient.HttpFailure)e;
            if (failure.status == 401 || failure.status == 403) return "设备授权已变化，请检查配对后重试。";
            if ("transfer_not_found".equals(failure.code)) return "电脑上的文件任务不存在，请重新选择文件。";
            if ("insufficient_disk_space".equals(failure.code)) return "电脑空间不足，请为接收缓存和下载副本预留空间。";
            if ("downloads_save_failed".equals(failure.code)) return "电脑未能保存到下载，请检查空间或目录权限后继续。";
        }
        return "未完成：" + (e.getMessage() == null ? e.getClass().getSimpleName() : e.getMessage());
    }
    private JSONObject read(String name)throws Exception{byte[] b=store.read(name);if(b==null)return null;String text=new String(b,StandardCharsets.UTF_8);return text.trim().equals("null")?null:new JSONObject(text);}
    private void write(String name,JSONObject value)throws Exception{store.write(name,value.toString().getBytes(StandardCharsets.UTF_8));}
    private JSONObject pair()throws Exception{
        JSONObject p=store.loadPair();if(p==null)throw new IOException("请先在日程首页配对电脑");
        p=TrustedPeerDiscovery.resolve(context,SyncEngine.bindingId(p),cancel::get);
        synchronized(BINDING_GATE){
            String binding=SyncEngine.bindingId(p);
            if(binding.isEmpty()||!binding.equals(authorizedBinding))throw new IOException("设备授权已变化，请检查配对后重试");
            operationBinding=binding;
        }
        checkCancel();return p;
    }
    private javax.net.ssl.HttpsURLConnection open(JSONObject pair,String route)throws Exception{
        javax.net.ssl.HttpsURLConnection next=PinnedClient.open(pair,route,pair.getString("token"));
        synchronized(BINDING_GATE){
            if(cancel.get()||operationBinding.isEmpty()||!operationBinding.equals(authorizedBinding)||!operationBinding.equals(SyncEngine.bindingId(pair))){next.disconnect();throw new IOException("设备授权已变化");}
            connection=next;
        }
        return next;
    }
    private JSONObject post(JSONObject p,String route,JSONObject body)throws Exception{
        PinnedClient.RawResponse response=PinnedClient.exchange(open(p,route),body.toString().getBytes(StandardCharsets.UTF_8),"application/json; charset=utf-8",Collections.emptyMap(),65536);
        checkCancel();return new JSONObject(new String(response.bytes,StandardCharsets.UTF_8));
    }
    private String pairTag(JSONObject pair) throws Exception {
        return PinnedClient.hex(MessageDigest.getInstance("SHA-256").digest(pair.getString("token").getBytes(StandardCharsets.US_ASCII)));
    }
    private void binding(JSONObject job, JSONObject pair) throws Exception {
        if (!SyncEngine.sameTarget(job,pair) ||
            (job.has("pairTag") && !job.getString("pairTag").equals(pairTag(pair))))
            throw new IOException("目标电脑或授权已变化，请重新选择文件");
    }
    private FileStreamClient streamClient(JSONObject pair) {
        return new FileStreamClient(route -> open(pair,route));
    }
    private File payload(JSONObject m,boolean receiving)throws Exception{String id=m.getString("transferId");UUID.fromString(id);return new File(context.getFilesDir(),(receiving?"rx-":"tx-")+id+".bin");}
    private static String name(String raw){String n=raw==null?"文件.bin":raw.replaceAll("[\\\\/:*?\"<>|\\x00-\\x1f]","_").replaceAll("^[. ]+|[. ]+$","");if(n.isEmpty())n="文件.bin";if(n.matches("(?i)^(con|prn|aux|nul|com[0-9]|lpt[0-9])(?:\\..*)?$"))n="文件_"+n;if(n.length()>110)n=n.substring(0,110);return n;}
    private final class Meter implements FileStreamClient.Observer {
        final String mode, direction;
        final long size, startOffset, started = System.nanoTime();
        long lastPublish;
        Meter(boolean fast, String direction, long offset, long size) {
            this.mode = fast ? "流式" : "分块";
            this.direction = direction;
            this.size = size;
            this.startOffset = offset;
            progress(offset);
        }
        public boolean cancelled() { return cancel.get(); }
        public void checkpoint(long offset) throws Exception { saveReceived(offset, false); }
        public void phase(String text){message=text;publish();}
        public void progress(long offset) {
            long now = System.nanoTime();
            if (offset != size && lastPublish != 0 && now - lastPublish < 200_000_000L) return;
            lastPublish = now;
            long percent = size == 0 ? 100 : offset * 100 / size;
            message = mode + direction + " " + percent + "%" + rate(offset);
            publish();
        }
        String rate(long offset) {
            long bytes = offset - startOffset;
            if (bytes < CHUNK) return "";
            double seconds = Math.max(.001, (System.nanoTime() - started) / 1_000_000_000d);
            return String.format(Locale.ROOT, " · %.1f MiB/s", bytes / 1048576d / seconds);
        }
    }
    public void chooseAndSend(Uri uri) {
        task("正在准备所选文件…", () -> {
            if (sharedBatch != null) throw new IOException("请先继续或取消待发送的分享文件");
            prepareUpload(uri, pair(),false);
            sendUpload(false);
        });
    }

    boolean sendSharedFiles(List<Uri> files, String confirmedBinding, boolean automatic) {
        if (files.isEmpty() || files.size() > SharedFiles.LIMIT || confirmedBinding.isEmpty()) return false;
        List<Uri> selection = new ArrayList<>(files);
        return task("正在准备分享的文件…", () -> {
            if (sharedBatch != null || hasUnfinishedUpload()) throw new IOException("请先完成正在等待的发送任务");
            JSONObject destination = pair();
            if (!SyncEngine.bindingId(destination).equals(confirmedBinding))
                throw new IOException("目标电脑已变化，请重新确认分享");
            JSONObject target = new JSONObject()
                .put("endpoint", destination.getString("endpoint"))
                .put("pin", destination.getString("pin"))
                .put("targetBinding",SyncEngine.bindingId(destination))
                .put("pairTag", pairTag(destination));
            sharedBatch = new SharedBatch(selection, target, automatic);
            sendSharedBatch();
        });
    }

    private boolean hasUnfinishedUpload() {
        return upload != null && !upload.optBoolean("complete");
    }

    private void sendSharedBatch() throws Exception {
        SharedBatch batch = sharedBatch;
        while (!batch.remaining.isEmpty()) {
            checkCancel();
            JSONObject destination = pair();
            binding(batch.target, destination);
            if (hasUnfinishedUpload()) {
                sendUpload(true);
            } else {
                Uri next = batch.remaining.peekFirst();
                message = "准备第 " + (batch.total - batch.remaining.size() + 1) + " 个文件，共 " + batch.total + " 个";
                publish();
                try{
                    SharedFiles.requireReadAccess(context,next,batch.automatic);
                    prepareUpload(next,destination,true);
                }catch(SharedFiles.MissingGrant|SecurityException denied){
                    batch.remaining.removeFirst();
                    if(batch.remaining.isEmpty())sharedBatch=null;
                    throw new IOException("无法读取相册授权的文件，请从相册重新分享",denied);
                }
                sendUpload(false);
            }
            batch.remaining.removeFirst();
            // This temporary copy is no longer needed after a verified desktop receipt.
            payload(upload, false).delete();
            publish();
        }
        sharedBatch = null;
        message = "发送成功 · " + batch.total + " 个文件";
    }

    void cancelRemainingSharedFiles() {
        task("正在取消待发送文件…", () -> {
            sharedBatch = null;
            message = hasUnfinishedUpload() ? "后续分享已取消，当前文件可继续发送" : "待发送的分享文件已取消";
        });
    }

    private void prepareUpload(Uri uri, JSONObject p, boolean fromShare) throws Exception {
        String fileName="文件.bin";long declared=-1;
        ContentResolver resolver=context.getContentResolver();
        try(Cursor c=resolver.query(uri,new String[]{OpenableColumns.DISPLAY_NAME,OpenableColumns.SIZE},null,null,null)){
            if(c!=null&&c.moveToFirst()){
                int label=c.getColumnIndex(OpenableColumns.DISPLAY_NAME),size=c.getColumnIndex(OpenableColumns.SIZE);
                if(label>=0&&!c.isNull(label))fileName=name(c.getString(label));
                if(size>=0&&!c.isNull(size))declared=c.getLong(size);
            }
        }catch(IllegalArgumentException|UnsupportedOperationException refused){
            if(!fromShare)throw refused;
        }
        if(fromShare&&fileName.equals("文件.bin")){
            String mime=resolver.getType(uri);
            String extension=mime==null?null:android.webkit.MimeTypeMap.getSingleton().getExtensionFromMimeType(mime);
            if(extension!=null)fileName="分享文件."+extension;
        }
        if(!fromShare&&declared>MAX_FILE)throw new IOException("单文件上限为 10 GiB");
        FileStreamClient preflight=streamClient(p);preflight.negotiate();
        if(!fromShare&&declared>preflight.maximumFileBytes())throw new IOException("电脑接收端上限较低，请更新电脑接收端至 0.4.1");
        long reserved=fromShare?0:Math.max(0,declared);
        FileStreamClient.checkSpace(context.getFilesDir(),reserved);
        JSONObject m=new JSONObject().put("transferId",UUID.randomUUID().toString()).put("name",fileName).put("endpoint",p.getString("endpoint")).put("pin",p.getString("pin")).put("targetBinding",SyncEngine.bindingId(p)).put("pairTag",pairTag(p));
        File file=payload(m,false);long total=0;MessageDigest digest=MessageDigest.getInstance("SHA-256");
        try{
        try(InputStream in=new BufferedInputStream(requireInput(resolver,uri),256*1024);FileOutputStream out=new FileOutputStream(file)){
            if(in==null)throw new IOException("无法打开所选文件");byte[] buffer=new byte[65536];int n;
            long nextCheck=8L*1024*1024,lastUi=0;
            while((n=in.read(buffer))!=-1){checkCancel();total+=n;if(total>MAX_FILE)throw new IOException("单文件上限为 10 GiB");if(total>preflight.maximumFileBytes())throw new IOException("电脑接收端上限较低，请更新至 0.4.1");digest.update(buffer,0,n);out.write(buffer,0,n);
                if(total>=nextCheck){FileStreamClient.checkSpace(context.getFilesDir(),Math.max(0,reserved-total));nextCheck=total+8L*1024*1024;}
                long now=System.nanoTime();if(now-lastUi>500_000_000L){message=declared>0&&!fromShare?"正在准备文件 · "+(total*100/declared)+"%":"正在准备文件 · "+(total/1048576)+" MiB";publish();lastUi=now;}}
            out.getFD().sync();
        }
        // Gallery metadata can describe the original asset while the sharing stream is a rendition.
        if(!fromShare&&declared>=0&&total!=declared)throw new IOException("文件在准备过程中发生变化，请重新选择");
        m.put("size",total).put("sha256",PinnedClient.hex(digest.digest()));write("file-upload-v3.json",m);upload=m;
        }catch(Exception error){file.delete();throw error;}
    }
    private static InputStream requireInput(ContentResolver resolver,Uri uri)throws IOException{
        InputStream stream=resolver.openInputStream(uri);
        if(stream==null)throw new IOException("所选文件无法读取");
        return stream;
    }
    public void retryUpload() {
        task("正在恢复发送任务…", () -> {
            if (sharedBatch != null) sendSharedBatch();
            else if (hasUnfinishedUpload()) sendUpload(true);
            else throw new IOException("没有可继续的发送任务");
        });
    }
    private void sendUpload(boolean recovered) throws Exception {
        if (upload == null) throw new IOException("没有可重试的发送任务");
        JSONObject pair = pair();
        binding(upload, pair);
        File file = payload(upload, false);
        long size = upload.getLong("size");
        String id = upload.getString("transferId"), hash = upload.getString("sha256");
        if(recovered){message="正在校验发送缓存…";publish();}
        if (file.length() != size || (recovered && !FileStreamClient.hashFile(file,new FileStreamClient.Observer(){public boolean cancelled(){return cancel.get();}public void progress(long offset){}public void checkpoint(long offset){}}).equals(hash))) throw new IOException("本地文件缓存校验失败，请重新选择原文件");
        if (!upload.has("pairTag")) {
            // Old pending records only identify the certificate. Prove ownership before adopting one.
            JSONObject known = post(pair, "/v1/files/status", new JSONObject().put("transferId", id));
            if (!id.equals(known.getString("transferId")) || !hash.equals(known.getString("sha256")) || size != known.getLong("size"))
                throw new IOException("旧传输与当前授权不一致，请重新选择文件");
            upload.put("pairTag", pairTag(pair));
            write("file-upload-v3.json", upload);
        }
        FileStreamClient client = streamClient(pair);
        boolean fast = client.negotiate();
        if(size>client.maximumFileBytes())throw new IOException("电脑接收端上限较低，请更新至 0.4.1");
        long offset = client.begin(upload);
        Meter meter = new Meter(fast, "发送", offset, size);
        checkCancel();
        client.upload(fast, upload, file, offset, meter);
        checkCancel();
        client.complete(upload,meter);
        JSONObject completed = new JSONObject(upload.toString()).put("complete",true).put("completedAt",System.currentTimeMillis());
        write("file-upload-v3.json", completed);
        upload = completed;
        history.record(upload,"send");
        result = Result.SENT;
        message = "发送成功 · " + meter.mode + meter.rate(size) + " · " + upload.getString("name");
    }
    public void refreshOffers(){task("正在读取电脑待发送文件…",()->{JSONObject p=pair();offers=post(p,"/v1/files/offers",new JSONObject()).getJSONArray("files");message=offers.length()==0?"电脑暂未提供文件。请先在电脑运行“发送文件”入口。":"找到 "+offers.length()+" 个文件，选择后开始接收。";});}
    public void receive(JSONObject offer){task("正在准备接收…",()->{
        JSONObject p=pair();String id=offer.getString("transferId");UUID.fromString(id);long size=offer.getLong("size");if(size<0||size>MAX_FILE||!offer.getString("sha256").matches("[0-9a-f]{64}"))throw new IOException("文件信息无效");
        boolean same=download!=null&&download.optString("transferId").equals(id)&&download.optString("sha256").equals(offer.getString("sha256"))&&SyncEngine.sameTarget(download,p) && (!download.has("pairTag") || download.getString("pairTag").equals(pairTag(p)));
        if(!same){JSONObject next=new JSONObject(offer.toString()).put("name",name(offer.getString("name"))).put("endpoint",p.getString("endpoint")).put("pin",p.getString("pin")).put("targetBinding",SyncEngine.bindingId(p)).put("pairTag",pairTag(p)).put("received",0).put("complete",false);write("file-download-v3.json",next);download=next;}
        receiveCurrent();
    });}
    public void retryDownload(){task("正在恢复接收任务…",this::receiveCurrent);}
    private void saveReceived(long offset, boolean complete) throws Exception {
        JSONObject next = new JSONObject(download.toString()).put("received", offset).put("complete", complete);
        if(complete)next.put("completedAt",System.currentTimeMillis());
        write("file-download-v3.json", next);
        download = next;
    }
    private void receiveCurrent() throws Exception {
        if (download == null) throw new IOException("没有接收任务");
        JSONObject pair = pair();
        binding(download, pair);
        File file = payload(download, true);
        long size = download.getLong("size"), offset = download.getLong("received");
        if (offset < 0 || offset > size || size > MAX_FILE) throw new IOException("本地接收进度无效");
        FileStreamClient client = streamClient(pair);
        if (!download.has("pairTag")) {
            // Both generations serve an authenticated empty tail for an offered file at EOF.
            PinnedClient.RawResponse proof = client.readChunk(download.getString("transferId"), size);
            if (proof.bytes.length != 0 || !Long.toString(size).equals(proof.offset)) throw new IOException("旧文件授权验证失败");
            download.put("pairTag", pairTag(pair));
            write("file-download-v3.json", download);
        }
        boolean fast = client.negotiate();
        Meter meter = new Meter(fast, "接收", offset, size);
        client.download(fast, download, file, offset, meter);
        checkCancel();
        saveReceived(size, true);
        history.record(download,"receive");
        result = Result.RECEIVED;
        message = "接收完成 · " + meter.mode + meter.rate(size) + " · " + download.getString("name");
    }
    public void saveTo(Uri uri,String expectedId){task("正在保存到所选位置…",()->{
        if(download==null||!download.optBoolean("complete")||!download.getString("transferId").equals(expectedId))throw new IOException("接收任务已变化，请重新选择保存");File file=payload(download,true);
        if(!FileStreamClient.hashFile(file).equals(download.getString("sha256")))throw new IOException("接收缓存校验失败");
        try(InputStream in=new FileInputStream(file);OutputStream out=context.getContentResolver().openOutputStream(uri,"w")){if(out==null)throw new IOException("无法打开保存位置");byte[] buffer=new byte[65536];int n;while((n=in.read(buffer))!=-1)out.write(buffer,0,n);out.flush();}
        MessageDigest digest=MessageDigest.getInstance("SHA-256");long count=0;
        try(InputStream in=context.getContentResolver().openInputStream(uri)){if(in==null)throw new IOException("已写入，但保存位置不允许回读校验");byte[] b=new byte[65536];int n;while((n=in.read(b))!=-1){count+=n;digest.update(b,0,n);}}
        if(count!=download.getLong("size")||!PinnedClient.hex(digest.digest()).equals(download.getString("sha256")))throw new IOException("保存后的文件校验不一致，请更换保存位置");
        result=Result.SAVED;
        message="已保存到手机："+download.getString("name")+"\n回读校验一致。";
    });}
    public void clearCache(){task("正在清理本应用的文件传输缓存…",()->{
        for(String key:new String[]{"file-upload-v3.json","file-download-v3.json"})store.write(key,"null".getBytes(StandardCharsets.UTF_8));
        sharedBatch=null;
        upload=null;download=null;File[] files=context.getFilesDir().listFiles();if(files!=null)for(File f:files)if(f.getName().matches("(?:tx|rx)-[0-9a-f-]{36}\\.bin"))if(!f.delete())throw new IOException("部分缓存未能清理");message="传输缓存已清理，原文件和已经另存的文件不受影响。";
    });}
    private void publish(){
        int remaining=sharedBatch==null?0:sharedBatch.remaining.size();
        boolean received=download!=null&&download.optBoolean("complete");
        State next=new State(busy.get(),message,offers.toString(),download==null?"":download.optString("name"),
            download==null?"":download.optString("transferId"),received,hasUnfinishedUpload()||remaining>0,
            download!=null&&!received,remaining,history.snapshot(),result);
        state=next;
        main.post(()->{for(Listener l:new ArrayList<>(listeners))l.changed(next);});
    }
}
