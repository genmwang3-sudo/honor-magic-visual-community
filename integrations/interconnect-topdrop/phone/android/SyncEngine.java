package lab.magiccalendar;

import android.Manifest;
import android.content.Context;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.os.Build;
import android.os.CancellationSignal;
import android.os.Handler;
import android.os.Looper;
import android.util.Base64;
import org.json.JSONArray;
import org.json.JSONObject;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.time.LocalDate;
import java.time.ZoneId;
import java.time.Instant;
import java.time.format.DateTimeFormatter;
import java.util.*;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.atomic.AtomicBoolean;

/** One app-process worker, independent of Activity recreation. No polling or background service. */
public final class SyncEngine {
    private static SyncEngine instance;
    public static synchronized SyncEngine get(Context context) {
        if(instance==null) instance=new SyncEngine(context.getApplicationContext());
        return instance;
    }
    public interface Listener { void changed(State state); }
    public static final class State {
        public final boolean busy,paired,retryAvailable,topReceive;
        public final String message,endpoint,preview,lastSuccess,calendars,binding;
        public final Set<String> selected;
        State(boolean busy,boolean paired,boolean retry,String message,String endpoint,String preview,String last,String calendars,Set<String> selected,String binding,boolean topReceive) {
            this.busy=busy;this.paired=paired;this.retryAvailable=retry;this.message=message;this.endpoint=endpoint;
            this.preview=preview;this.lastSuccess=last;this.calendars=calendars;this.selected=Collections.unmodifiableSet(selected);this.binding=binding;this.topReceive=topReceive;
        }
    }
    private final Context context;
    private final SharedPreferences prefs;
    private final PrivateStore store;
    private final ComputerShareTarget shareTarget;
    private final ExecutorService worker=Executors.newSingleThreadExecutor();
    private final Handler main=new Handler(Looper.getMainLooper());
    private final Set<Listener> listeners=new HashSet<>(); // main-thread only
    private final AtomicBoolean running=new AtomicBoolean(true);
    private volatile State published;
    // The following mutable data belongs exclusively to the worker.
    private UUID sourceId;
    private JSONObject pair,outbox,receipt;
    private JSONArray calendars=new JSONArray();
    private String message="正在恢复配对和同步记录…";
    private boolean ready;
    private SyncEngine(Context context) {
        this.context=context;this.prefs=context.getSharedPreferences("state",Context.MODE_PRIVATE);this.store=new PrivateStore(context);
        shareTarget=new ComputerShareTarget(context);
        published=new State(true,false,false,message,"","尚无快照","尚无新版同步确认记录","[]",new HashSet<>(),"",false);
        worker.execute(()->{
            try {
                String id=prefs.getString("sourceId",null);
                if(id==null){id=UUID.randomUUID().toString();if(!prefs.edit().putString("sourceId",id).commit())throw new IllegalStateException("无法保存设备标识");}
                sourceId=UUID.fromString(id);ready=true;pair=store.loadPair();
                outbox=readJson("outbox-v2.json");receipt=readJson("receipt-v2.json");
                if(outbox!=null) decodeOutbox(); // Corrupt bytes never become an empty calendar.
                ready=true;message=pair==null?"请先扫描电脑配对码。":"配对与日历选择已保留，可直接一键同步。";
                if(hasReadPermission()) calendars=CalendarSnapshotReader.listCalendars(context,new CancellationSignal());
            } catch(Exception e){outbox=null;message=friendly(e);}
            finally{running.set(false);publish();}
        });
    }
    public void addListener(Listener listener){listeners.add(listener);listener.changed(published);}
    public void removeListener(Listener listener){listeners.remove(listener);}
    public State state(){return published;}
    // A trusted address migration is persisted by PrivateStore CAS. Keep this
    // worker's projection current without changing the stable pairing or UI.
    void refreshTransport(){worker.execute(()->{try{pair=store.loadPair();}catch(Exception e){message=friendly(e);}publish();});}
    public void saveSelection(Set<String> selected) {
        if(!running.get()) {
            prefs.edit().putStringSet("selected",new HashSet<>(selected)).apply();
            worker.execute(this::publish); // Other pages must immediately see the saved selection.
        }
    }
    private boolean hasReadPermission(){return context.checkSelfPermission(Manifest.permission.READ_CALENDAR)==PackageManager.PERMISSION_GRANTED;}
    private void requireRead(){if(!hasReadPermission())throw new SecurityException("请授权读取日历后重试");}
    private JSONObject readJson(String name)throws Exception{byte[] data=store.read(name);return data==null?null:new JSONObject(new String(data,StandardCharsets.UTF_8));}
    private void writeJson(String name,JSONObject value)throws Exception{store.write(name,value.toString().getBytes(StandardCharsets.UTF_8));}
    interface Operation { void run()throws Exception; }
    private void perform(String progress,Operation operation) {
        if(!ready || !running.compareAndSet(false,true))return;
        worker.execute(()->{message=progress;publish();try{pair=store.loadPair();operation.run();}catch(Exception e){message=friendly(e);}finally{running.set(false);publish();}});
    }
    public void listCalendars(){perform("正在读取日历列表…",()->{requireRead();calendars=CalendarSnapshotReader.listCalendars(context,new CancellationSignal());message="请选择要同步的日历；选择会保留到下次打开。";});}
    void readWeek(Set<String> selected,LocalDate monday,ZoneId zone,CancellationSignal cancel,
            java.util.function.BiConsumer<WeekAgenda,String> callback) {
        Set<String> selection=new HashSet<>(selected);
        worker.execute(()->{
            try {
                cancel.throwIfCanceled();
                requireRead();
                Set<Long> ids=new HashSet<>();
                for(String id:selection)ids.add(Long.parseLong(id));
                byte[] raw=CalendarSnapshotReader.capture(context,sourceId,1,ids,monday,monday.plusDays(7),zone,cancel);
                WeekAgenda agenda=WeekAgenda.parse(raw,zone);
                if(!cancel.isCanceled())main.post(()->callback.accept(agenda,null));
            } catch(Exception failure) {
                if(cancel.isCanceled())return;
                String message=failure instanceof SecurityException?"请授权读取日历":"读取失败，请检查日历来源后刷新";
                main.post(()->callback.accept(null,message));
            }
        });
    }
    public void pair(String text){perform("正在验证电脑证书并配对…",()->{
        if(text==null||text.length()>4096)throw new IllegalArgumentException("配对信息无效");
        JSONObject qr=new JSONObject(text);
        if(!qr.getString("kind").equals("magic-calendar-pair")||qr.getInt("version")!=1)throw new IllegalArgumentException("不是日程实验配对码");
        PinnedClient.validateEndpoint(qr.getString("endpoint"),qr.getString("pin"));
        // Legacy receiver uses an explicit allow-list. UI-only 0.3.x keeps the 0.3.0 wire dialect.
        JSONObject request=new JSONObject().put("sourceId",sourceId.toString()).put("model",Build.MANUFACTURER+" "+Build.MODEL)
            .put("androidApi",Build.VERSION.SDK_INT).put("appVersion","0.3.0-lab");
        JSONObject response=PinnedClient.post(qr,"/v1/pair",qr.getString("pairKey"),request.toString().getBytes(StandardCharsets.UTF_8));
        if(!sourceId.toString().equals(response.getString("sourceId"))||!response.getString("token").matches("[0-9a-f]{64}"))throw new IllegalStateException("电脑返回的配对信息无效");
        JSONObject next=new JSONObject().put("endpoint",qr.getString("endpoint")).put("pin",qr.getString("pin")).put("token",response.getString("token"));
        next.put("topReceive",response.optJSONArray("capabilities")!=null&&response.optJSONArray("capabilities").toString().contains("\"topdrop-v1\""));
        store.savePair(next);pair=next;
        message="配对完成。点击一键同步读取最新内容；旧快照只允许发往原来的配对目标。";
    });}
    public void forgetPair(){perform("正在清除手机配对…",()->{
        // This local action does not claim to revoke the credential stored on an offline PC.
        FileEngine.bindingPublished(""); // Stop an in-flight upload before formatting/publishing the new UI state.
        store.clearPair();pair=null;message="已清除手机配对。电脑的已保存日程保留；需要撤销电脑端授权时，请在电脑执行撤销配对。";
    });}
    public void sync(Set<String> selected){capture(selected,true);}
    public void preview(Set<String> selected){capture(selected,false);}
    private void capture(Set<String> selection,boolean send) {
        final Set<String> selected=new HashSet<>(selection);
        perform(send?"正在读取最新日程…":"正在生成预览…",()->{
            requireRead();if(pair==null)throw new IllegalStateException("请先配对电脑");
            if(selected.isEmpty())throw new IllegalArgumentException("请先选择至少一个日历");
            Set<Long> ids=new HashSet<>();for(String id:selected)ids.add(Long.parseLong(id));
            long seq=Math.addExact(prefs.getLong("sequence",0),1);
            if(seq>9007199254740991L || !prefs.edit().putLong("sequence",seq).putStringSet("selected",selected).commit())throw new IllegalStateException("无法保存同步序号");
            LocalDate today=LocalDate.now();
            byte[] raw=CalendarSnapshotReader.capture(context,sourceId,seq,ids,today.minusDays(7),today.plusDays(91),ZoneId.systemDefault(),new CancellationSignal());
            JSONObject next=new JSONObject().put("version",2).put("endpoint",pair.getString("endpoint")).put("pin",pair.getString("pin")).put("targetBinding",bindingId(pair))
                .put("digest",digest(raw)).put("payload",Base64.encodeToString(raw,Base64.NO_WRAP));
            // A single atomic envelope binds the exact payload to its intended PC.
            writeJson("outbox-v2.json",next);outbox=next;
            message="已读取并保存在手机，尚未收到电脑确认。";publish();
            if(send) sendCurrent(selected);else message="预览已保存。核对后点击“发送 / 重试当前快照”。";
        });
    }
    public void retry(Set<String> selection){final Set<String> selected=new HashSet<>(selection);perform("正在重试已保存的快照…",()->sendCurrent(selected));}
    private byte[] decodeOutbox()throws Exception {
        if(outbox.getInt("version")!=2)throw new IllegalStateException("本地快照版本无效");
        byte[] raw=Base64.decode(outbox.getString("payload"),Base64.NO_WRAP);
        if(raw.length>2*1024*1024||!digest(raw).equals(outbox.getString("digest")))throw new IllegalStateException("本地快照校验失败，请重新读取");
        JSONObject snapshot=new JSONObject(new String(raw,StandardCharsets.UTF_8));
        if(!sourceId.toString().equals(snapshot.getString("sourceId"))||!snapshot.getBoolean("complete")||snapshot.getBoolean("truncated"))throw new IllegalStateException("本地快照不完整");
        return raw;
    }
    private void sendCurrent(Set<String> selected)throws Exception {
        requireRead();if(pair==null||outbox==null)throw new IllegalStateException("请先配对并读取日历");
        pair=TrustedPeerDiscovery.resolve(context,bindingId(pair),()->false);
        if(!sameTarget(outbox,pair))throw new IllegalStateException("配对目标已变化，请使用一键同步重新读取，不能向新目标重发旧快照");
        byte[] raw=decodeOutbox();JSONObject snapshot=new JSONObject(new String(raw,StandardCharsets.UTF_8));
        Set<String> scope=new HashSet<>();JSONArray list=snapshot.getJSONArray("calendars");for(int i=0;i<list.length();i++)scope.add(list.getJSONObject(i).getString("id"));
        if(!scope.equals(selected))throw new IllegalStateException("日历选择已变化，请使用一键同步重新读取");
        long age=System.currentTimeMillis()-snapshot.getLong("generatedAtEpochMs");
        if(age>24*60*60*1000L||age< -5*60*1000L)throw new IllegalStateException("快照时间过旧或手机时间变化，请使用一键同步重新读取");
        // Re-check visibility/existence immediately before sending a previously captured snapshot.
        JSONArray current=CalendarSnapshotReader.listCalendars(context,new CancellationSignal());Set<String> visible=new HashSet<>();
        for(int i=0;i<current.length();i++){JSONObject c=current.getJSONObject(i);if(c.getBoolean("visible"))visible.add(c.getString("id"));}
        if(!visible.containsAll(scope))throw new IllegalStateException("所选日历已隐藏或不可访问，请重新选择并读取");
        message="正在发送 "+snapshot.getInt("rowCount")+" 条日程，等待电脑保存确认…";publish();
        JSONObject response=PinnedClient.post(pair,"/v1/calendar-snapshot",pair.getString("token"),raw);
        if(!response.getBoolean("accepted")||!response.getString("digest").equals(outbox.getString("digest"))
            ||response.getLong("sequence")!=snapshot.getLong("sequence")||!response.getString("snapshotId").equals(snapshot.getString("snapshotId"))
            ||response.getInt("rowCount")!=snapshot.getInt("rowCount"))throw new IllegalStateException("电脑确认与发送内容不匹配，待发送快照已保留");
        JSONObject next=new JSONObject().put("confirmedAtEpochMs",System.currentTimeMillis()).put("rowCount",response.getInt("rowCount"))
            .put("sequence",response.getLong("sequence")).put("digest",response.getString("digest")).put("endpoint",pair.getString("endpoint"));
        writeJson("receipt-v2.json",next);receipt=next;
        message="同步成功，电脑已保存 "+response.getInt("rowCount")+" 条日程"+(response.getBoolean("duplicate")?"（重试已去重）。":"。");
    }
    private static String digest(byte[] raw)throws Exception{return PinnedClient.hex(MessageDigest.getInstance("SHA-256").digest(raw));}
    private String previewText(){
        if(outbox==null)return "暂无新版快照。一键同步会读取你选择的日历并发送。";
        try {
            JSONObject s=new JSONObject(new String(decodeOutbox(),StandardCharsets.UTF_8));JSONArray rows=s.getJSONArray("instances");JSONObject w=s.getJSONObject("window");
            boolean confirmed=receipt!=null&&receipt.optString("digest").equals(outbox.getString("digest"));
            StringBuilder text=new StringBuilder(confirmed?"已确认快照":"待发送快照").append(" · ").append(rows.length()).append(" 条\n")
                .append(w.getString("startDate")).append(" 至 ").append(LocalDate.parse(w.getString("endDateExclusive")).minusDays(1)).append("\n");
            DateTimeFormatter format=DateTimeFormatter.ofPattern("MM-dd HH:mm").withZone(ZoneId.of(w.getString("timeZone")));
            for(int i=0;i<Math.min(rows.length(),8);i++){JSONObject e=rows.getJSONObject(i);text.append("\n").append(e.getBoolean("allDay")?e.getString("startDate")+" 全天":format.format(Instant.ofEpochMilli(e.getLong("beginEpochMs")))).append("  ").append(e.getString("title"));}
            if(rows.length()>8)text.append("\n…其余 ").append(rows.length()-8).append(" 条也在快照中。");return text.toString();
        }catch(Exception e){return "快照不可用，请一键同步重新读取。";}
    }
    static String bindingId(JSONObject pair){
        if(pair==null||pair.optString("token").isEmpty()||pair.optString("pin").isEmpty())return "";
        String stable=pair.optString("stableBinding");if(stable.matches("[0-9a-f]{64}"))return stable;
        return legacyBinding(pair.optString("endpoint"),pair.optString("pin"),pair.optString("token"));
    }
    static boolean sameTarget(JSONObject recorded,JSONObject pair){
        String stable=recorded.optString("targetBinding");
        if(!stable.isEmpty())return stable.equals(bindingId(pair));
        // v22 jobs predate stable IDs. They may follow only the original target
        // whose exact endpoint/certificate/token created this stable binding.
        if(!pair.optBoolean("legacyJobsAllowed",false)||!pair.optString("stableBinding").matches("[0-9a-f]{64}"))return false;
        return legacyBinding(recorded.optString("endpoint"),recorded.optString("pin"),pair.optString("token")).equals(pair.optString("stableBinding"));
    }
    private static String legacyBinding(String endpoint,String pin,String token){
        String target=endpoint+"\n"+pin+"\n"+token;
        try{return PinnedClient.hex(MessageDigest.getInstance("SHA-256").digest(target.getBytes(StandardCharsets.US_ASCII)));}
        catch(java.security.NoSuchAlgorithmException impossible){throw new IllegalStateException(impossible);}
    }
    private void publish(){
        String last="尚无新版同步确认记录";
        if(receipt!=null)last="最近成功："+DateTimeFormatter.ofPattern("MM-dd HH:mm:ss").withZone(ZoneId.systemDefault()).format(Instant.ofEpochMilli(receipt.optLong("confirmedAtEpochMs")))+" · "+receipt.optInt("rowCount")+" 条\n目标："+receipt.optString("endpoint");
        State state=new State(running.get(),pair!=null,outbox!=null,message,pair==null?"":pair.optString("endpoint"),previewText(),last,calendars.toString(),new HashSet<>(prefs.getStringSet("selected",Collections.emptySet())),bindingId(pair),pair!=null&&pair.optBoolean("topReceive",false));
        FileEngine.bindingPublished(state.binding);
        published=state;main.post(()->{for(Listener listener:new ArrayList<>(listeners))listener.changed(state);});
        if(!state.busy)shareTarget.update(state.binding);
    }
    static String friendly(Exception e){
        String detail=e.getMessage()==null?e.getClass().getSimpleName():e.getMessage();
        if(e instanceof PinnedClient.HttpFailure){
            PinnedClient.HttpFailure failure=(PinnedClient.HttpFailure)e;
            if(failure.code.equals("calendar_disabled"))return "电脑已暂停日程同步，请在互联设置中重新开启。";
            if(failure.status==401||failure.status==403)return "电脑授权已失效或已撤销。请在电脑刷新配对码，再扫描配对；本地快照已保留。";
            if(failure.status==410)return "配对码已过期。请在电脑刷新配对码后重新扫描。";
            if(failure.code.equals("receiver_already_paired"))return "电脑已配对另一部手机。请先在电脑撤销旧配对。";
            if(failure.code.equals("stale_or_conflicting_sequence"))return "电脑已有更新的结果，请一键同步重新读取，不必反复重发旧快照。";
        }
        if(e instanceof java.net.ConnectException||e instanceof java.net.SocketTimeoutException||e instanceof java.net.NoRouteToHostException||e instanceof java.net.UnknownHostException)
            return "暂时连接不到电脑。请确认热点或 Wi-Fi、接收器和 VPN 的局域网访问。热点地址改变时重新扫码配对。快照已保留，可重试。";
        if(e instanceof javax.net.ssl.SSLException)return "电脑证书验证未通过。请从电脑刷新配对码后重新扫码；日程没有通过不可信连接发送。";
        return "未完成："+detail+"\n电脑上次已保存的日程会保留。";
    }
}
