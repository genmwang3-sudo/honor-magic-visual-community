package lab.magiccalendar;
import android.content.Context;
import android.content.SharedPreferences;
import android.os.Handler;
import android.os.Looper;
import org.json.JSONObject;
import org.json.JSONArray;
import java.util.*;
import java.util.concurrent.*;
import java.util.concurrent.atomic.AtomicBoolean;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.time.*;
import java.time.format.DateTimeFormatter;
/** Only constructor/UI/calendar formatting are facades. Authorization and notifications below are verbatim. */
final class SyncEngine {
@@SYNC_STATE@@
    final PrivateStore store;
    final ComputerShareTarget shareTarget;
    static SyncEngine get(ShareTargetChecks panel){return panel.sync;}
    State state(){return published;}
    final ExecutorService worker=Executors.newSingleThreadExecutor();
    final Handler main=new Handler(Looper.getMainLooper());
    final AtomicBoolean running=new AtomicBoolean();
    final Set<Listener> listeners=new HashSet<>();
    final SharedPreferences prefs;
    boolean ready=true;
    JSONObject pair,outbox,receipt;
    JSONArray calendars=new JSONArray();
    String message="";
    volatile State published;
    SyncEngine(Context context)throws Exception{store=new PrivateStore(context);shareTarget=new ComputerShareTarget(context);prefs=context.getSharedPreferences("state",0);fixturePublish();}
    void fixturePublish()throws Exception{pair=store.loadPair();publish();}
    void fixtureClose()throws Exception{worker.shutdown();if(!worker.awaitTermination(5,TimeUnit.SECONDS))throw new AssertionError("sync worker did not stop");}
    String previewText(){return "";}
    static String friendly(Exception error){return error.toString();}
@@SYNC_PERFORM@@
@@SYNC_FORGET@@
@@SYNC_TARGET@@
@@SYNC_PUBLISH@@
}
