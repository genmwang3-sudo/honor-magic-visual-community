package lab.magiccalendar;

import android.app.Notification;
import android.app.NotificationManager;
import android.content.ComponentName;
import android.content.Context;
import android.content.SharedPreferences;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.provider.Settings;
import android.provider.Telephony;
import android.service.notification.NotificationListenerService;
import android.service.notification.StatusBarNotification;
import android.telecom.TelecomManager;
import org.json.JSONArray;
import org.json.JSONObject;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.Arrays;
import java.util.Comparator;
import java.util.HashSet;
import java.util.Set;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.function.Consumer;

/** Event-driven, opt-in mirroring scoped to the currently authorized PC. */
public final class NoticeMirrorService extends NotificationListenerService {
    private static final Handler main=new Handler(Looper.getMainLooper());
    private static final ExecutorService network=Executors.newSingleThreadExecutor();
    private static final Set<Consumer<String>> listeners=new HashSet<>();
    private static NoticeMirrorService current;
    private static String message="";
    private final Runnable pending=this::sendSnapshot;
    private boolean sending,rescheduled;

    static SharedPreferences options(Context context) {
        return context.getSharedPreferences("notice-mirror",MODE_PRIVATE);
    }
    static boolean enabled(Context context,String binding){
        return !binding.isEmpty()&&binding.equals(options(context).getString("device",""))&&options(context).getBoolean("enabled",false);
    }
    static boolean authorized(Context app){
        ComponentName name=new ComponentName(app,NoticeMirrorService.class);
        if(Build.VERSION.SDK_INT>=27)return app.getSystemService(NotificationManager.class).isNotificationListenerAccessGranted(name);
        String access=Settings.Secure.getString(app.getContentResolver(),"enabled_notification_listeners");
        if(access==null)return false;
        for(String entry:access.split(":"))if(name.equals(ComponentName.unflattenFromString(entry)))return true;
        return false;
    }
    static void listen(Consumer<String> listener){listeners.add(listener);listener.accept(message);}
    static void unlisten(Consumer<String> listener){listeners.remove(listener);}
    private static void status(String text){
        message=text;
        for(Consumer<String> listener:new HashSet<>(listeners))listener.accept(text);
    }

    static void change(Context context,String binding,boolean enabled,boolean includeContent){
        options(context).edit().putString("device",binding).putBoolean("enabled",enabled).putBoolean("content",includeContent).apply();
        if(enabled){
            status("等待手机通知…");
            if(current!=null)current.schedule();
            else requestRebind(new ComponentName(context,NoticeMirrorService.class));
        }else{
            status("通知镜像已关闭");
            publishOff(context,binding);
        }
    }
    private static void publishOff(Context context,String binding){
        if(binding.isEmpty())return;
        Context app=context.getApplicationContext();
        network.execute(()->{
            if(enabled(app,binding))return;
            try{
                JSONObject pair=CompanionClient.currentTarget(app,binding);
                CompanionClient.send(pair,"notifications",new JSONObject().put("enabled",false).put("entries",new JSONArray()));
            }catch(Exception ignored){/* no notification data is sent on failure */}
        });
    }
    static void refresh(){
        if(current!=null)current.schedule();
        else status("等待系统连接通知服务");
    }
    @Override public void onListenerConnected(){current=this;schedule();}
    @Override public void onNotificationPosted(StatusBarNotification notification){schedule();}
    @Override public void onNotificationRemoved(StatusBarNotification notification){schedule();}
    @Override public void onListenerDisconnected(){
        if(current!=this)return;
        current=null;main.removeCallbacks(pending);
        String device=options(this).getString("device","");
        if(!authorized(this)){
            options(this).edit().putBoolean("enabled",false).apply();
            publishOff(this,device);
            status("通知访问已关闭");
        }else status("等待系统连接通知服务");
    }
    @Override public void onDestroy(){
        if(current==this)current=null;
        main.removeCallbacks(pending);
        super.onDestroy();
    }
    private void schedule(){
        if(current!=this||!options(this).getBoolean("enabled",false))return;
        main.removeCallbacks(pending);
        main.postDelayed(pending,450);
    }
    private void sendSnapshot(){
        if(current!=this)return;
        if(sending){rescheduled=true;return;}
        String binding=options(this).getString("device","");
        if(!enabled(this,binding)||!authorized(this))return;
        JSONArray entries;
        try{entries=capture(options(this).getBoolean("content",false));}
        catch(Exception failure){status("无法读取当前通知");return;}
        sending=true;
        network.execute(()->{
            String result;
            try{
                JSONObject pair=CompanionClient.currentTarget(this,binding);
                if(enabled(this,binding)&&authorized(this)){
                    CompanionClient.send(pair,"notifications",new JSONObject().put("enabled",true).put("entries",entries));
                    result="已同步 "+entries.length()+" 条通知";
                }else result="通知镜像已关闭";
            }catch(Exception failure){result=CompanionClient.describe(failure);}
            String next=result;
            main.post(()->{
                sending=false;
                if(current==this&&enabled(this,binding))status(next);
                if(rescheduled){rescheduled=false;schedule();}
            });
        });
    }
    private JSONArray capture(boolean contents)throws Exception{
        StatusBarNotification[] active=getActiveNotifications();
        JSONArray entries=new JSONArray();
        if(active==null)return entries;
        Arrays.sort(active,Comparator.comparingLong(StatusBarNotification::getPostTime).reversed());
        String dialer="";
        TelecomManager telecom=getSystemService(TelecomManager.class);
        if(telecom!=null)dialer=telecom.getDefaultDialerPackage();
        String sms=Telephony.Sms.getDefaultSmsPackage(this);
        for(StatusBarNotification item:active){
            if(entries.length()>=24)break;
            Notification notification=item.getNotification();
            String app=item.getPackageName();
            if(app.equals(getPackageName())||notification.visibility==Notification.VISIBILITY_SECRET||
                (notification.flags&Notification.FLAG_GROUP_SUMMARY)!=0)continue;
            String kind=app.equals(sms)?"sms":app.equals(dialer)||Notification.CATEGORY_CALL.equals(notification.category)
                ||"missed_call".equals(notification.category)?"call":"notification";
            String label=app;
            try{label=getPackageManager().getApplicationLabel(getPackageManager().getApplicationInfo(app,0)).toString();}
            catch(android.content.pm.PackageManager.NameNotFoundException ignored){}
            Bundle extras=notification.extras;
            String title=contents&&extras!=null?bounded(extras.getCharSequence(Notification.EXTRA_TITLE),112):"";
            String summary=contents&&extras!=null?bounded(extras.getCharSequence(Notification.EXTRA_TEXT),240):"";
            String id=PinnedClient.hex(MessageDigest.getInstance("SHA-256").digest(item.getKey().getBytes(StandardCharsets.UTF_8))).substring(0,24);
            entries.put(new JSONObject().put("id",id).put("kind",kind).put("app",bounded(label,80))
                .put("title",title).put("summary",summary).put("at",item.getPostTime()));
        }
        return entries;
    }
    private static String bounded(CharSequence value,int limit){
        if(value==null)return "";
        String text=value.toString();
        int end=Math.min(limit,text.length());
        if(end>0&&Character.isHighSurrogate(text.charAt(end-1)))end--;
        return text.substring(0,end);
    }
}
