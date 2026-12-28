package lab.magiccalendar;

import android.content.*;
import android.content.pm.*;
import android.net.Uri;
import android.os.Build;
import java.io.IOException;
import java.util.*;
import static lab.magiccalendar.FileAuthorizationChecks.*;

/** Verbatim FilePanel decision points. Only view updates and the OS permission prompt are stubs. */
final class ShareTargetChecks {
    final SyncEngine sync;
    final FileEngine engine;
    final Context host;
    private ArrayList<Uri> sharedFiles=new ArrayList<>();
    private String confirmedShareBinding,shareShortcutId,shareError,pendingAction,automatic="";
    private boolean tryDirectShare,computerFiles;
    ShareTargetChecks(Fixture f){host=f.context;engine=f.files;sync=f.sync;}
    private String autoBinding(){return automatic;}
    private void shareFailed(String error){shareError=error;}
    private void show(){}
    private void nav(String page){throw new AssertionError("unexpected navigation");}
    private void action(String action){pendingAction=action;}
    private int checkSelfPermission(String name){return PackageManager.PERMISSION_GRANTED;}
    private static final class Toast {
        static final int LENGTH_LONG=1;
        static Toast makeText(Object panel,String message,int time){throw new AssertionError(message);}
        void show(){}
    }

@@SHARE_RECEIVE@@
@@SHARE_GUARDS@@
@@SHARE_AUTO@@
@@SHARE_SEND@@

    private static Intent photo(Context c,Uri uri,String shortcut){
        Intent i=new Intent(c,HomeActivity.class).setAction(Intent.ACTION_SEND);
        i.mime="image/jpeg";i.extras.put(Intent.EXTRA_STREAM,uri);
        if(shortcut!=null)i.putExtra(Intent.EXTRA_SHORTCUT_ID,shortcut);
        return i;
    }
    static void run()throws Exception{
        try(Fixture f=new Fixture()){
            var system=f.context.shortcuts;
            check("restore publishes one target without usage",system.writes==1&&system.used.isEmpty());
            ShortcutInfo s=system.getDynamicShortcuts().get(0);
            String id=s.getId();
            check("category matches the resource",s.categories.equals(Set.of("@@SHARE_CATEGORY@@")));
            check("visible label, app icon, rank within app",s.label.toString().contains("互联")&&s.icon!=null&&s.rank==0&&s.longLived);
            check("no raw binding, name, file, address or token in ID",id.matches("computer-files-[0-9a-f]{32}")&&!id.contains(f.stable));
            check("launcher entry just opens files",s.intent.component==HomeActivity.class&&Intent.ACTION_MAIN.equals(s.intent.getAction())
                    &&s.intent.extras.equals(Map.of("page","files"))&&!SharedFiles.supports(s.intent));
            int reads=system.reads;
            f.sync.fixturePublish();f.migrate();
            check("unchanged state and trusted IP move do not republish",system.writes==1&&system.reads==reads&&system.used.isEmpty());
            new ComputerShareTarget(f.context).update(f.stable);
            check("process restart keeps the same target",system.writes==1&&system.targets.containsKey(id));

            Uri a=new Uri(f.bytes,true),b=new Uri(f.bytes,true);
            var plain=SharedFiles.read(f.context,photo(f.context,a,null));
            check("ordinary app tile still accepts one image",plain.shortcutId==null&&plain.uris.equals(List.of(a)));
            boolean invalid=false;
            try{SharedFiles.read(f.context,photo(f.context,a,"invalid"));}catch(IOException expected){invalid=true;}
            check("malformed target cannot become ordinary share",invalid);
            var pending=SharedFiles.read(f.context,photo(f.context,a,id));
            f.files.retryUpload();f.idle();
            check("real completed upload signals one usage",system.used.equals(List.of(id)));
            f.files.refreshOffers();f.idle();
            check("refresh and status do not count",system.used.size()==1);
            ShareTargetChecks panel=new ShareTargetChecks(f);
            panel.receiveShare(pending);
            check("valid target still requires opt-in or confirmation",panel.sharedFiles.size()==1&&system.used.size()==1);
            panel.clearSharedSelection();
            panel.automatic=f.stable;
            panel.receiveShare(SharedFiles.read(f.context,photo(f.context,new Uri(f.bytes,false),id)));
            check("shortcut cannot override missing gallery grant",panel.sharedFiles.size()==1&&system.used.size()==1);
            panel.clearSharedSelection();

            Intent multi=new Intent(f.context,HomeActivity.class).setAction(Intent.ACTION_SEND_MULTIPLE).putExtra(Intent.EXTRA_SHORTCUT_ID,id);
            multi.mime="video/mp4";multi.clip=new ClipData(a,b,a);
            SharedFiles batch=SharedFiles.read(f.context,multi);
            check("video ClipData preserves target and deduplicates",batch.uris.equals(List.of(a,b))&&id.equals(batch.shortcutId));
            f.server.gallery=true;
            panel.receiveShare(batch);f.idle();
            check("batch has two verified receipts",f.files.state().result==FileEngine.Result.SENT&&f.server.calls("/v1/files/complete")==3);
            check("one usage per batch, no residual selection",system.used.equals(List.of(id,id))&&panel.sharedFiles.isEmpty()&&panel.shareShortcutId==null);

            panel.automatic="";
            panel.receiveShare(pending);
            panel.confirmSharedFiles();
            check("waiting for permission retains the original target",f.stable.equals(panel.confirmedShareBinding)
                    &&panel.sharedFiles.size()==1&&"share".equals(panel.pendingAction));
            s.pinned=true;
            system.addDynamicShortcuts(List.of(new ShortcutInfo.Builder(f.context,"unrelated").build()));
            f.replaceAuthorization();
            String next=f.sync.state().binding;
            check("replaced target disabled, other actions preserved",!s.isEnabled()&&!s.isDynamic()&&system.targets.get("unrelated").isDynamic());
            check("new pairing has new ID",system.getDynamicShortcuts().stream().anyMatch(i->ComputerShareTarget.matches(i.getId(),next)));
            panel.automatic=next;
            int before=f.server.connections.size();
            panel.startSharedSend();f.idle();
            check("permission arriving after re-pair cannot forward old files",panel.sharedFiles.isEmpty()
                    &&panel.shareError!=null&&panel.pendingAction==null&&f.server.connections.size()==before);
            panel.receiveShare(SharedFiles.read(f.context,photo(f.context,a,id)));f.idle();
            check("stale suggestion cannot send to replacement even with new auto opt-in",panel.sharedFiles.isEmpty()
                    &&panel.shareError!=null&&panel.pendingAction==null&&f.server.connections.size()==before);
            ComputerShareTarget.sent(f.context,f.stable);
            check("late receipt cannot revive old shortcut",system.used.size()==2&&!s.isEnabled());
            f.sync.forgetPair();f.sync.worker.submit(()->{}).get(5,java.util.concurrent.TimeUnit.SECONDS);
            check("unpair removes our dynamic target only",system.getDynamicShortcuts().size()==1&&system.getDynamicShortcuts().get(0).getId().equals("unrelated"));
        }
        caseDone("share-target-binding-grants-gallery-batch-and-usage");
        try(Fixture f=new Fixture()){
            var system=f.context.shortcuts;
            system.locked=true;
            f.files.retryUpload();f.idle();
            check("unavailable shortcut service cannot break verified transfer",f.files.state().result==FileEngine.Result.SENT&&system.used.isEmpty());
            system.locked=false;
        }
        try{
            Build.VERSION.SDK_INT=28;
            try(Fixture f=new Fixture()){
                var system=f.context.shortcuts;
                check("pre-Q ordinary sharing only",system.reads==0&&system.writes==0);
                Build.VERSION.SDK_INT=29;
                system.limited=true;f.sync.fixturePublish();
                check("quota refusal does not affect pairing",system.writes==0&&f.sync.state().paired);
                system.limited=false;f.sync.fixturePublish();
                check("next settled event recovers on Android 10",system.writes==1&&!system.getDynamicShortcuts().get(0).longLived);
                f.replaceAuthorization();
                check("Android 10 removes replaced target",system.getDynamicShortcuts().size()==1&&system.writes==2);
            }
        }finally{Build.VERSION.SDK_INT=35;}
        caseDone("share-target-legacy-quota-and-locked-service");
    }
}
