package lab.magiccalendar;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.os.Build;
import android.os.UserManager;

/** One system event, one recovery attempt; no direct-boot credentials or periodic wakeup. */
public final class ReceiveRestoreReceiver extends BroadcastReceiver {
    @Override public void onReceive(Context context,Intent intent){
        if(intent==null||Build.VERSION.SDK_INT<29)return;
        String action=intent.getAction();
        if(!Intent.ACTION_BOOT_COMPLETED.equals(action)&&!Intent.ACTION_MY_PACKAGE_REPLACED.equals(action))return;
        UserManager users=context.getSystemService(UserManager.class);
        if(users==null||!users.isUserUnlocked())return;
        PendingResult pending=goAsync();
        new Thread(()->{
            try{TopReceiveService.restoreAfterSystemEvent(context.getApplicationContext());}
            finally{pending.finish();}
        },"interconnect-receive-restore").start();
    }
}
