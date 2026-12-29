package lab.magiccalendar;

import android.content.*;
import android.os.PersistableBundle;
import java.util.UUID;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import org.json.JSONObject;

final class ClipboardChecks {
    static int checks;
    static void check(boolean ok,String message){if(!ok)throw new AssertionError(message);checks++;}
    static String id(){return UUID.randomUUID().toString();}
    static void hint(String link,String epoch,String item){
        PhoneClipboard.hint("peerA",link,new JSONObject().put("pcOn",true).put("epoch",epoch).put("pending",item));
    }
    static void complete(HomeActivity h)throws Exception{
        Runnable action=h.ui.poll(2,TimeUnit.SECONDS);check(action!=null,"bounded in-memory result");action.run();
    }
    static void freshTick()throws Exception{long now=System.currentTimeMillis();while(System.currentTimeMillis()<=now)Thread.sleep(1);}
    static ClipData sample(String text){return ClipData.newPlainText("fixture",text);}
    public static void main(String[] args)throws Exception{
        ClipboardLease state=new ClipboardLease();String l=id(),e=id(),x=id();
        state.connect("A",l);
        check(!state.update("B",l,true,e,x,900),"wrong binding");
        check(!state.update("A",id(),true,e,x,900),"wrong link");
        check(state.update("A",l,true,e,x,900),"exact binding");
        var old=state.active("A");check(state.pending(old).equals(x)&&old.next()==1,"hint only");
        state.update("A",l,false,e,x,901);check(state.active("A")==null&&state.pending(old).isEmpty(),"revoke");
        check(!ClipboardLease.fresh(900,900,901)&&!ClipboardLease.fresh(901,900,60901)&&!ClipboardLease.fresh(1000,900,950),"age and baseline");
        check(ClipboardLease.plain("🎈".repeat(1024))&&!ClipboardLease.plain("🎈".repeat(1025))&&!ClipboardLease.plain("\ud800")&&!ClipboardLease.plain("a\0"),"text shape");
        HomeActivity h=new HomeActivity();ClipboardManager os=h.clip;PhoneClipboard app=new PhoneClipboard(h);
        try{
            os.put(sample("preexisting"));app.resume(true);
            PhoneClipboard.link("peerA",l);
            check(os.adds==0&&os.reads==0&&os.descriptions==0,"default off, no listener or inspection");
            app.select("other",true);check(!app.allowed(),"only chosen peer");
            app.select("peerA",true);check(os.adds==0,"phone opt-in alone has no listener");
            hint(l,e,"");check(os.adds==1&&os.descriptions==0&&os.reads==0,"enable does not inspect clipboard");
            app.send(true);check(os.reads==0&&PinnedClient.sends==0,"manual never exports pre-enable item");
            freshTick();ClipData hidden=sample("protected");PersistableBundle flags=new PersistableBundle();
            flags.putBoolean("android.content.extra.IS_SENSITIVE",true);hidden.desc.setExtras(flags);os.put(hidden);
            check(os.reads==0&&PinnedClient.sends==0,"sensitive metadata blocks body read");
            ClipData rich=sample("rich");rich.desc.mime="text/html";os.put(rich);
            check(os.reads==0&&PinnedClient.sends==0,"rich format skipped");
            ClipData uri=sample("uri");uri.item.uri=new Object();os.put(uri);
            check(PinnedClient.sends==0,"URI not coerced");
            freshTick();os.put(sample("foreground new"));complete(h);
            check(PinnedClient.sends==1&&PinnedClient.outbound.equals("foreground new"),"foreground auto send");
            h.focus=false;app.resume(false);int reads=os.reads,descriptions=os.descriptions;
            freshTick();os.put(sample("background new"));String waitId=id();hint(l,e,waitId);
            check(os.listener==null&&os.reads==reads&&os.descriptions==descriptions&&PinnedClient.takes==0,"background untouched");
            h.focus=true;app.resume(true);check(PinnedClient.sends==1&&PinnedClient.takes==0,"resume does not auto-import or export");
            app.send(true);complete(h);check(PinnedClient.sends==2&&PinnedClient.outbound.equals("background new"),"manual send after background copy");
            app.receive(true);complete(h);check(os.writes==1&&os.data.item.text.equals("fixture received"),"manual receive");
            check(os.data.desc.flags.getBoolean("android.content.extra.IS_SENSITIVE",false)&&PinnedClient.sends==2,"received marked, no echo");
            PinnedClient.hold=new CountDownLatch(1);
            hint(l,e,id());hint(l,e,id());
            PinnedClient.hold.countDown();PinnedClient.hold=null;
            complete(h);complete(h);
            check(os.writes==2,"older in-flight text never overwrites newly announced text");
            hint(l,e,"");String raced=id();
            PinnedClient.hold=new CountDownLatch(1);hint(l,e,raced);
            freshTick();os.put(sample("copy during receive"));PinnedClient.hold.countDown();PinnedClient.hold=null;
            complete(h);complete(h);
            check(os.writes==2&&PinnedClient.outbound.equals("copy during receive"),"new local copy wins race");
            h.lock.locked=true;app.refresh(false);check(os.listener==null,"locked device removes listener");
            h.lock.locked=false;app.refresh(false);app.send(true);
            check(PinnedClient.sends==3,"same copy after refocus still deduplicated");
            PinnedClient.hold=new CountDownLatch(1);PinnedClient.entered=new CountDownLatch(1);
            hint(l,e,id());check(PinnedClient.entered.await(2,TimeUnit.SECONDS),"take reached owned transport before disconnect");
            PhoneClipboard.offline("peerA",l);
            PinnedClient.hold.countDown();PinnedClient.hold=null;complete(h);
            check(os.writes==2&&!app.available()&&os.listener==null,"late result after disconnect ignored");
            PhoneClipboard.link("peerA",id());hint(l,e,id());check(!app.available(),"old stream rejected");
            app.select("peerA",false);check(!app.allowed(),"explicit disable");
        }finally{app.dispose();}
        System.out.println("{\"passed\":"+checks+",\"actualSystemClipboard\":false,\"sockets\":0}");
    }
}
