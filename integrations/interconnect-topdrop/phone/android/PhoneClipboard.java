package lab.magiccalendar;

import android.content.ClipboardManager;
import android.content.Context;
import android.content.SharedPreferences;
import java.nio.charset.StandardCharsets;
import java.util.Collections;
import java.util.UUID;
import java.util.concurrent.ArrayBlockingQueue;
import java.util.concurrent.ThreadPoolExecutor;
import java.util.concurrent.TimeUnit;
import javax.net.ssl.HttpsURLConnection;
import org.json.JSONObject;

final class PhoneClipboard {
    private static final ClipboardLease lease=new ClipboardLease();
    private static volatile PhoneClipboard foreground;
    private static SharedPreferences options(Context c) { return c.getSharedPreferences("paired-clipboard",Context.MODE_PRIVATE); }
    static boolean enabled(Context c,String binding) {
        return binding!=null && !binding.isEmpty() && binding.equals(options(c).getString("binding",""));
    }
    static String consent(Context c,String binding) { return enabled(c,binding)?options(c).getString("consent",""):""; }
    static void link(String binding,String link) { lease.connect(binding,link); notifyUi(false); }
    static void hint(String binding,String link,JSONObject event) {
        if (lease.update(binding,link,event.optBoolean("pcOn"),event.optString("epoch"),event.optString("pending"),System.currentTimeMillis()))
            notifyUi(true);
    }
    static void offline(String binding,String link) { if (lease.disconnect(binding,link)) notifyUi(false); }
    private static void notifyUi(boolean incoming) {
        PhoneClipboard ui=foreground;
        if (ui!=null) ui.host.runOnUiThread(()->{if (foreground==ui) ui.refresh(incoming);});
    }

    private final HomeActivity host;
    private final ThreadPoolExecutor worker=new ThreadPoolExecutor(0,1,10,TimeUnit.SECONDS,
        new ArrayBlockingQueue<>(1),new ThreadPoolExecutor.DiscardOldestPolicy());
    private final ClipboardManager.OnPrimaryClipChangedListener listener=()->send(false);
    private volatile ClipboardLease.Active watching;
    private volatile long generation;
    private HttpsURLConnection request;
    private boolean resumed, busy, localChanged, remoteChanged;
    private long focusFloor;
    private String message="", lastTake="";
    private PairedClipAccess clipboard;

    PhoneClipboard(HomeActivity host) { this.host=host; }
    private String binding() { return SyncEngine.get(host).state().binding; }
    void resume(boolean value) {
        resumed=value;
        if (value) foreground=this;
        else if (foreground==this) foreground=null;
        refresh(false);
    }
    void dispose() { resume(false); worker.shutdownNow(); }
    private boolean interactive() {
        if (!resumed || !host.hasWindowFocus()) return false;
        android.app.KeyguardManager lock=host.getSystemService(android.app.KeyguardManager.class);
        android.os.PowerManager power=host.getSystemService(android.os.PowerManager.class);
        return lock!=null && power!=null && !lock.isDeviceLocked() && power.isInteractive();
    }
    void refresh(boolean incoming) {
        String b=binding();
        ClipboardLease.Active next=enabled(host,b)?lease.active(b):null;
        if (next!=null && !interactive()) next=null;
        if (watching!=next) {
            stopWatching(); message="";
            if (next!=null) try {
                clipboard=new PairedClipAccess(host.getSystemService(ClipboardManager.class));
                watching=next; focusFloor=System.currentTimeMillis();
                clipboard.listen(listener);
            } catch (RuntimeException unavailable) { stopWatching(); message="系统剪贴板暂不可用"; }
            incoming=false; // Returning to the app never imports an earlier item by itself.
        }
        String id=lease.pending(watching);
        if (incoming && !id.isEmpty() && !id.equals(lastTake)) {
            if (busy) remoteChanged=true; else receive(false);
        }
        host.clipboardUpdated();
    }
    private void stopWatching() {
        ++generation; watching=null; worker.getQueue().clear(); busy=false; localChanged=remoteChanged=false; lastTake="";
        synchronized(this) { if (request!=null) { request.disconnect(); request=null; } }
        if (clipboard!=null) { try { clipboard.stop(listener); } catch (RuntimeException ignored) {} clipboard=null; }
    }
    boolean allowed() { return enabled(host,binding()); }
    boolean available() { return watching!=null && watching==lease.active(binding()); }
    boolean pending() { return available() && !lease.pending(watching).isEmpty(); }
    String status() {
        return !allowed()?"未开启":!message.isEmpty()?message:lease.status(binding());
    }
    void select(String expected,boolean allow) {
        if (expected==null || expected.isEmpty() || !expected.equals(binding())) return;
        SharedPreferences.Editor e=options(host).edit();
        if (allow) e.putString("binding",expected).putString("consent",UUID.randomUUID().toString());
        else e.clear();
        if (!e.commit()) { show("未能保存剪贴板设置"); return; }
        lease.disable(expected); message=""; refresh(false); TopReceiveService.reportFeatures();
    }
    private void show(String status) { message=status; host.clipboardUpdated(); }
    void send(boolean manual) {
        ClipboardLease.Active session=watching;
        if (!available() || !interactive()) return;
        if (busy) { localChanged=true; return; }
        try {
            long floor=Math.max(session.copiedAt(),manual?session.since:Math.max(session.since,focusFloor));
            PairedClipAccess.Copy copy=clipboard.readAfter(floor,System.currentTimeMillis());
            if (copy==null) { if (manual) show("请重新复制 4 KiB 以内的非敏感纯文本"); return; }
            session.sent(copy.stamp);
            exchange(session,"publish",UUID.randomUUID().toString(),copy.text,0);
        } catch (RuntimeException unavailable) { if (manual) show("无法读取，请在互联位于前台时重试"); }
    }
    void receive(boolean manual) {
        ClipboardLease.Active session=watching;
        if (!available() || !interactive()) return;
        String id=lease.pending(session);
        if (busy || id.isEmpty()) { if (manual) show(id.isEmpty()?"没有待接收文本":"正在处理上一条文本"); return; }
        lastTake=id;
        try {
            long before=clipboard.replaceableStamp();
            if (before<0) { show("当前剪贴板含受保护内容，已保留"); return; }
            exchange(session,"take",id,null,before);
        } catch (RuntimeException unavailable) { if (manual) show("系统暂不允许写入剪贴板"); }
    }
    private boolean current(ClipboardLease.Active s,long token) {
        return generation==token && watching==s && lease.active(s.binding)==s && enabled(host,s.binding);
    }
    private void exchange(ClipboardLease.Active session,String op,String id,String text,long before) {
        long token=generation;
        long seq=text==null?0:session.next();
        busy=true;
        worker.execute(()->{
            HttpsURLConnection conn=null;
            JSONObject response=null;
            try {
                if (!current(session,token)) return;
                JSONObject pair=CompanionClient.currentTarget(host,session.binding);
                JSONObject body=new JSONObject().put("linkId",session.link).put("epoch",session.epoch).put("id",id);
                if (text!=null) body.put("seq",seq).put("text",text);
                conn=PinnedClient.open(pair,"/v3/topdrop/clipboard/"+op,pair.getString("token"));
                conn.setConnectTimeout(3000); conn.setReadTimeout(4500);
                synchronized(this) { if (!current(session,token)) return; request=conn; }
                byte[] data=PinnedClient.exchange(conn,body.toString().getBytes(StandardCharsets.UTF_8),
                    "application/json",Collections.emptyMap(),32768).bytes;
                response=new JSONObject(new String(data,StandardCharsets.UTF_8));
            } catch (Exception unavailable) { /* Error bodies and clipboard text never enter logs. */ }
            finally {
                synchronized(this) { if (request==conn) request=null; }
                if (conn!=null) conn.disconnect();
                JSONObject result=response;
                host.runOnUiThread(()->complete(session,token,id,op,before,result));
            }
        });
    }
    private void complete(ClipboardLease.Active session,long token,String id,String op,long before,JSONObject result) {
        if (!current(session,token)) return;
        if (!interactive()) { refresh(false); return; }
        busy=false;
        if (result==null) show("文本未确认或已过期，请重新复制");
        else if ("publish".equals(op)) show(result.optBoolean("accepted")?"已送达电脑接收端":"相同文本已处理");
        else try {
            boolean valid=id.equals(result.optString("id")) && session.epoch.equals(result.optString("epoch"));
            String newer=lease.pending(session);
            if (!newer.isEmpty() && !newer.equals(id)) show("电脑已有更新的文本");
            else {
                boolean applied=valid && !localChanged && clipboard.apply(result.optString("text"),before);
                show(applied?"已复制电脑文本":"本机剪贴板已变化，保留本机内容");
            }
        } catch (RuntimeException unavailable) { show("系统暂不允许写入剪贴板"); }
        boolean local=localChanged,remote=remoteChanged;
        localChanged=remoteChanged=false;
        if (local) send(false);
        if (remote) refresh(true);
    }
}
