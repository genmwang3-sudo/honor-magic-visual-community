package lab.magiccalendar;

import android.app.*;
import android.content.*;
import android.os.*;
import org.json.JSONObject;
import java.lang.ref.WeakReference;
import java.util.*;

/** Only commands arriving over the pinned, paired receiver link enter this queue. */
final class FeatureRequests {
    private static final Handler main=new Handler(Looper.getMainLooper());
    private static WeakReference<HomeActivity> foreground=new WeakReference<>(null);
    private static final LinkedHashMap<String,JSONObject> pending=new LinkedHashMap<>();
    private static final LinkedHashSet<String> seen=new LinkedHashSet<>();
    private static String noticeBinding="";
    static void accept(Context context,JSONObject command){main.post(()->{
        String feature=command.optString("feature"),id=command.optString("id");
        if(!Arrays.asList("notifications-sync","phone-call","screen-cast","km-share").contains(feature)||!id.matches("[0-9a-f-]{36}")||seen.contains(id))return;
        seen.add(id);while(seen.size()>128)seen.remove(seen.iterator().next());
        boolean enabled=command.optBoolean("enabled");
        String binding=SyncEngine.get(context).state().binding;
        if(binding.isEmpty())return;
        if(!enabled){
            pending.remove(feature);
            if(feature.equals("screen-cast")&&ScreenPreviewService.active())context.startService(new Intent(context,ScreenPreviewService.class).setAction(ScreenPreviewService.STOP));
            if(feature.equals("km-share"))ScreenPreviewService.setControl(false);
            if((feature.equals("notifications-sync")||feature.equals("phone-call"))&&!command.optBoolean("mirror")){
                pending.remove("notifications-sync");pending.remove("phone-call");
                noticeBinding="";NoticeMirrorService.change(context,binding,false,false);
            }
            TopReceiveService.reportFeatures();return;
        }
        if((feature.equals("notifications-sync")||feature.equals("phone-call"))&&NoticeMirrorService.authorized(context)){
            NoticeMirrorService.change(context,binding,true,NoticeMirrorService.options(context).getBoolean("content",false));TopReceiveService.reportFeatures();return;
        }
        if(feature.equals("screen-cast")&&ScreenPreviewService.active()||feature.equals("km-share")&&ScreenPreviewService.active()&&CastAccessibilityService.enabled(context)){
            if(feature.equals("km-share"))ScreenPreviewService.setControl(true);TopReceiveService.reportFeatures();return;
        }
        try{command.put("_binding",binding);}catch(Exception invalid){return;}
        pending.put(feature,command);
        HomeActivity host=foreground.get();
        if(host!=null){resume(host);return;}
        NotificationManager manager=context.getSystemService(NotificationManager.class);
        manager.createNotificationChannel(new NotificationChannel("interconnect-authorize","互联授权请求",NotificationManager.IMPORTANCE_DEFAULT));
        PendingIntent open=PendingIntent.getActivity(context,7047,new Intent(context,HomeActivity.class).putExtra("page","home").addFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP),PendingIntent.FLAG_IMMUTABLE|PendingIntent.FLAG_UPDATE_CURRENT);
        int icon=context.getResources().getIdentifier("ic_down","drawable",context.getPackageName());
        String title=feature.equals("screen-cast")?"投屏":feature.equals("km-share")?"键鼠共享":"通知访问";
        manager.notify(7047,new Notification.Builder(context,"interconnect-authorize").setSmallIcon(icon).setContentTitle("互联 · "+title+"需要授权")
            .setContentText("点击继续，系统授权仅在手机确认后生效").setContentIntent(open).setAutoCancel(true).build());
        TopReceiveService.reportFeatures();
    });}
    static void resume(HomeActivity host){
        foreground=new WeakReference<>(host);
        String binding=SyncEngine.get(host).state().binding;
        if(!noticeBinding.isEmpty()&&noticeBinding.equals(binding)&&NoticeMirrorService.authorized(host)){
            NoticeMirrorService.change(host,binding,true,NoticeMirrorService.options(host).getBoolean("content",false));noticeBinding="";
        }
        if(host.permissionOwner<0&&host.resultOwner<0&&!pending.isEmpty()){
            String feature=pending.keySet().iterator().next();JSONObject command=pending.remove(feature);
            if(!binding.equals(command.optString("_binding"))){pending.clear();return;}
            if(feature.equals("phone-call")||feature.equals("notifications-sync"))noticeBinding=binding;
            ((CalendarPanel)host.ensure(HomeActivity.HUB)).remoteFeature(feature);
        }
        TopReceiveService.reportFeatures();
    }
    static void pause(HomeActivity host){if(foreground.get()==host)foreground.clear();}
}
