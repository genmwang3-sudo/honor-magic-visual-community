package lab.magiccalendar;

import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.net.ConnectivityManager;
import android.net.Network;
import java.util.function.BooleanSupplier;

/** Calls the production Service entry points; all platform effects stay in facade.json. */
public final class ReceiveLifecycleChecks {
    private static int checks;
    private static void check(boolean value,String name){checks++;if(!value)throw new AssertionError(name);}
    private static void await(BooleanSupplier condition,String name)throws Exception{
        long end=System.nanoTime()+3_000_000_000L;
        while(!condition.getAsBoolean()&&System.nanoTime()<end)Thread.sleep(5);
        check(condition.getAsBoolean(),name);
    }
    private static SharedPreferences saved(Context c){return c.getSharedPreferences("top-receive",0);}
    private static void requested(Context c,String binding){
        saved(c).edit().putBoolean("requested",true).putString("requestedBinding",binding).remove("pausedBinding").commit();
    }
    private static SyncEngine.State pair(String b){return new SyncEngine.State(false,true,true,b);}
    private static PinnedClient.FakeConnection last(){return PinnedClient.opened.get(PinnedClient.opened.size()-1);}
    private static TopReceiveService begin(Context c,String binding)throws Exception{
        requested(c,binding);
        SyncEngine.get(c).publish(pair(binding));
        TopReceiveService service=new TopReceiveService();service.onCreate();
        check(service.onStartCommand(new Intent(c,TopReceiveService.class).putExtra("binding",binding),0,1)==1,"explicit enable is sticky");
        return service;
    }
    private static void policy(){
        check(ReceiveLifecycle.automaticAllowed("A","",false,false,""),"first paired enable");
        check(!ReceiveLifecycle.automaticAllowed("A","A",false,false,""),"legacy pause survives migration");
        check(!ReceiveLifecycle.automaticAllowed("A","",true,false,"A"),"explicit disable survives reopen");
        check(ReceiveLifecycle.automaticAllowed("B","A",true,false,"A"),"new approved pairing is independent");
        check(!ReceiveLifecycle.automaticAllowed("","",false,false,""),"blank pairing cannot enable");
        check(ReceiveLifecycle.canRestore(true,"A",""),"null Intent can restore prior choice");
        check(!ReceiveLifecycle.canRestore(false,"A",""),"null Intent cannot create choice");
        check(!ReceiveLifecycle.canRestore(true,"A","A"),"null Intent cannot undo pause");
        check(ReceiveLifecycle.initialLoadPending(true,false),"initial asynchronous empty state is not revocation");
        check(!ReceiveLifecycle.initialLoadPending(false,false),"loaded empty state is revocation");
        check(ReceiveLifecycle.revoked(401,"unauthorized"),"401 revokes");
        check(ReceiveLifecycle.revoked(403,"authorization_revoked"),"explicit 403 revokes");
        check(!ReceiveLifecycle.revoked(403,"files_disabled"),"feature policy is not pairing revocation");
        check(!ReceiveLifecycle.revoked(503,"unavailable"),"offline is not revocation");
        ReceiveLifecycle.Retry r=new ReceiveLifecycle.Retry();
        for(int i=0;i<12;i++)check(r.failureDelay()<=30000,"retry is bounded "+i);
        check(r.networkChanged(1000),"network signal wakes retry");
        check(!r.networkChanged(1200),"duplicate network callbacks coalesce");
        check(r.failureDelay()==1000,"network recovery resets backoff");
        check(r.networkChanged(1700),"later independent event accepted");
        check(r.version()==2,"accepted network generations counted");
        r.connected();check(r.failureDelay()==1000,"successful connection resets backoff");
    }
    private static void entries()throws Exception{
        Context c=new Context();
        SyncEngine engine=SyncEngine.get(c);
        Context.preferences.clear();
        engine.publish(new SyncEngine.State(true,false,false,""));
        TopReceiveService empty=new TopReceiveService();empty.onCreate();
        check(empty.onStartCommand(null,0,1)==2,"fresh null Intent never enables");
        check(empty.foregroundCount==0,"fresh null Intent has no foreground service");
        empty.onDestroy();

        requested(c,"A");int before=PinnedClient.opened.size();
        TopReceiveService restored=new TopReceiveService();restored.onCreate();
        check(restored.onStartCommand(null,0,2)==1,"sticky null Intent accepted");
        check(restored.foregroundCount>0,"foreground deadline met before async pair load");
        check(PinnedClient.opened.size()==before,"async initial load makes no network request");
        engine.publish(pair("A"));
        await(()->PinnedClient.opened.size()>before,"loaded valid pair starts actual reader");
        PinnedClient.FakeConnection first=last();
        check(TrustedPeerDiscovery.resolves>0,"control connection uses bounded trusted resolver");
        await(()->first.request.size()>0,"actual link request written");
        check(first.request.toString(java.nio.charset.StandardCharsets.UTF_8).equals("{\"heartbeat\":1,\"clipboard\":1}"),"new link negotiates heartbeat and optional clipboard capability");
        first.event("{\"type\":\"ready\",\"linkId\":\"L1\",\"nonce\":\"N1\"}");
        await(()->TopReceiveService.status().contains("已连接"),"legacy transport reader consumes ready");
        await(()->PinnedClient.report!=null&&PinnedClient.report.optString("heartbeat").equals("N1"),"ready generates real feature-state ACK");
        check(PinnedClient.report.optString("linkId").equals("L1"),"ACK belongs to current link");
        check(TrustedPeerDiscovery.learns>0,"authenticated ready learns stable trust");
        int resolvedBeforePing=TrustedPeerDiscovery.resolves;
        first.event("{\"type\":\"ping\",\"linkId\":\"L1\",\"nonce\":\"N2\"}");
        await(()->PinnedClient.report.optString("heartbeat").equals("N2"),"heartbeat nonce advances without Activity");
        check(TrustedPeerDiscovery.resolves==resolvedBeforePing,"feature heartbeat does not trigger discovery");

        int previous=PinnedClient.opened.size();
        engine.publish(pair("B"));
        await(()->PinnedClient.opened.size()>previous&&last().token.equals("B"),"active old binding cannot block new pair");
        check(saved(c).getString("requestedBinding","").equals("B"),"new approved binding persisted");
        TrustedPeerDiscovery.failLearning=true;
        last().event("{\"type\":\"ready\"}");
        await(()->PinnedClient.report.optString("linkId").isEmpty(),"legacy r5 ready needs no new fields");
        check(TopReceiveService.active(),"learning failure never stops authenticated legacy PC");
        TrustedPeerDiscovery.failLearning=false;
        engine.publish(new SyncEngine.State(false,false,false,""));
        await(()->!TopReceiveService.active(),"forget pair stops actual service immediately");
        check(!saved(c).getBoolean("requested",true),"forget pair clears durable receive intent");
        restored.onDestroy();

        TopReceiveService manual=begin(c,"A");
        await(()->last().token.equals("A"),"manual test reader connected");
        manual.onStartCommand(new Intent().setAction("lab.magiccalendar.STOP_TOP_RECEIVE"),0,3);
        check(!saved(c).getBoolean("requested",true),"notification pause disables durable intent");
        check(saved(c).getString("pausedBinding","").equals("A"),"pause keeps legacy binding marker");
        manual.onDestroy();
        int starts=Context.starts;
        TopReceiveService.ensureAutomatic(new HomeActivity(),pair("A"));
        check(Context.starts==starts,"reopen does not override manual pause");

        TopReceiveService live=begin(c,"A");
        await(()->TopReceiveService.active(),"service active before simulated reclaim");
        live.onDestroy();
        check(live.stopCount==0,"system onDestroy does not cancel sticky restart via stopSelf");
        check(saved(c).getBoolean("requested",false),"system teardown preserves user receive choice");
        engine.publish(new SyncEngine.State(true,false,false,""));
        int opens=PinnedClient.opened.size();
        TopReceiveService again=new TopReceiveService();again.onCreate();
        check(again.onStartCommand(null,0,4)==1,"new service restores without Activity");
        check(PinnedClient.opened.size()==opens,"recreated service waits for pair load");
        engine.publish(pair("A"));
        await(()->PinnedClient.opened.size()>opens,"reclaimed process can reconnect after pair load");
        again.onStartCommand(new Intent().setAction("lab.magiccalendar.STOP_TOP_RECEIVE"),0,5);again.onDestroy();

        CompanionClient.permission=false;
        TopReceiveService permission=beginPermission(c);
        check(saved(c).getBoolean("requested",false),"temporary permission loss does not revoke intent");
        check(!TopReceiveService.active(),"missing permission avoids background retry storm");
        permission.onDestroy();CompanionClient.permission=true;
        starts=Context.starts;
        TopReceiveService.ensureAutomatic(new HomeActivity(),pair("A"));
        check(Context.starts==starts+1,"grant return retries without old ten second throttle");
        // Consume the pending explicit start so subsequent scenarios have no fake start in flight.
        TopReceiveService consume=new TopReceiveService();consume.onCreate();consume.onStartCommand(Context.lastStart,0,6);
        consume.onStartCommand(new Intent().setAction("lab.magiccalendar.STOP_TOP_RECEIVE"),0,7);consume.onDestroy();

        PinnedClient.offline=true;
        requested(c,"A");engine.publish(pair("A"));
        TopReceiveService network=new TopReceiveService();network.onCreate();
        java.lang.reflect.Field retryField=TopReceiveService.class.getDeclaredField("retry");retryField.setAccessible(true);
        ReceiveLifecycle.Retry backoff=(ReceiveLifecycle.Retry)retryField.get(network);
        for(int i=0;i<6;i++)backoff.failureDelay();
        network.onStartCommand(new Intent(c,TopReceiveService.class).putExtra("binding","A"),0,8);
        await(()->TopReceiveService.status().contains("连接中断"),"offline retains background service");
        Thread.sleep(20);final int initialNetworkOpens=PinnedClient.opened.size();
        PinnedClient.offline=false;int networkEpoch=TrustedPeerDiscovery.networks;
        ConnectivityManager.callback.onAvailable(new Network());
        check(TrustedPeerDiscovery.networks>networkEpoch,"valid network event resets discovery cooldown");
        await(()->PinnedClient.opened.size()>initialNetworkOpens,"network callback interrupts thirty second retry wait");
        PinnedClient.FakeConnection old=last();old.event("{\"type\":\"ready\",\"linkId\":\"N\",\"nonce\":\"1\"}");
        await(()->TopReceiveService.status().contains("已连接"),"network callback restores connected state");
        Thread.sleep(510);int networkOpens=PinnedClient.opened.size();
        ConnectivityManager.callback.onAvailable(new Network());
        final int expected=networkOpens;
        await(()->PinnedClient.opened.size()>expected,"new network wakes blocked old control read");
        network.onStartCommand(new Intent().setAction("lab.magiccalendar.STOP_TOP_RECEIVE"),0,9);network.onDestroy();
        check(ConnectivityManager.registerCount==ConnectivityManager.unregisterCount,"service releases network callbacks");
    }
    private static TopReceiveService beginPermission(Context c){
        requested(c,"A");SyncEngine.get(c).publish(pair("A"));
        TopReceiveService s=new TopReceiveService();s.onCreate();check(s.onStartCommand(null,0,6)==2,"permission denial is not sticky restart loop");return s;
    }
    private static void terminalErrors()throws Exception{
        Context c=new Context();requested(c,"A");SyncEngine.get(c).publish(pair("A"));
        PinnedClient.failStatus=401;PinnedClient.failCode="unauthorized";
        TopReceiveService denied=new TopReceiveService();denied.onCreate();denied.onStartCommand(null,0,20);
        await(()->!saved(c).getBoolean("requested",true),"real service clears intent after explicit authorization rejection");
        check(!TopReceiveService.active(),"authorization rejection stops service");denied.onDestroy();
        PinnedClient.failStatus=503;PinnedClient.failCode="unavailable";
        TopReceiveService offline=begin(c,"A");
        await(()->TopReceiveService.status().contains("连接中断"),"transient server error enters retry");
        check(saved(c).getBoolean("requested",false)&&TopReceiveService.active(),"503 never becomes pairing revocation");
        int before=PinnedClient.opened.size();ConnectivityManager.callback.onAvailable(new Network());
        await(()->PinnedClient.opened.size()>before,"transient endpoint can recover");
        offline.onStartCommand(new Intent().setAction("lab.magiccalendar.STOP_TOP_RECEIVE"),0,21);offline.onDestroy();
    }
    private static void terminalRace()throws Exception{
        Context c=new Context();requested(c,"A");SyncEngine engine=SyncEngine.get(c);engine.publish(pair("A"));
        android.os.Handler.hold=true;PinnedClient.failStatus=401;PinnedClient.failCode="unauthorized";
        TopReceiveService service=new TopReceiveService();service.onCreate();service.onStartCommand(null,0,30);
        await(android.os.Handler::pending,"old authorization reply reaches delayed UI queue");
        int before=PinnedClient.opened.size();engine.publish(pair("B"));
        await(()->PinnedClient.opened.size()>before&&last().token.equals("B"),"binding switch keeps reader alive after stale terminal reply");
        android.os.Handler.drain();check(TopReceiveService.active(),"stale authorization reply cannot stop new approved binding");
        check(saved(c).getBoolean("requested",false),"stale reply cannot clear new binding intent");
        service.onStartCommand(new Intent().setAction("lab.magiccalendar.STOP_TOP_RECEIVE"),0,31);
        int starts=Context.starts;TopReceiveService.toggle(new HomeActivity());
        check(Context.starts==starts,"quick resume waits for old service destruction");
        service.onDestroy();
        check(Context.starts==starts+1,"quick explicit resume is issued exactly once after cleanup");
        TopReceiveService resumed=new TopReceiveService();resumed.onCreate();resumed.onStartCommand(Context.lastStart,0,32);
        resumed.onStartCommand(new Intent().setAction("lab.magiccalendar.STOP_TOP_RECEIVE"),0,33);resumed.onDestroy();
    }
    private static void discoveryCancellation()throws Exception{
        Context c=new Context();requested(c,"A");SyncEngine engine=SyncEngine.get(c);engine.publish(pair("A"));
        int before=PinnedClient.opened.size();TrustedPeerDiscovery.gateBinding="A";TrustedPeerDiscovery.enteredBinding="";
        int cancelled=TrustedPeerDiscovery.cancelled;
        TopReceiveService service=new TopReceiveService();service.onCreate();service.onStartCommand(null,0,50);
        await(()->TrustedPeerDiscovery.enteredBinding.equals("A"),"old binding enters resolver");
        engine.publish(pair("B"));
        await(()->PinnedClient.opened.size()>before&&last().token.equals("B"),"binding change cancels old discovery and connects new binding");
        check(TrustedPeerDiscovery.cancelled>cancelled,"old discovery observes its cancellation supplier");
        check(PinnedClient.opened.subList(before,PinnedClient.opened.size()).stream().noneMatch(v->v.token.equals("A")),"cancelled discovery cannot open old control connection");
        TrustedPeerDiscovery.gateBinding="";
        service.onStartCommand(new Intent().setAction("lab.magiccalendar.STOP_TOP_RECEIVE"),0,51);service.onDestroy();
    }
    private static void committedNetworkEvent()throws Exception{
        Context c=new Context();int before=PinnedClient.opened.size();TopReceiveService service=begin(c,"A");
        await(()->PinnedClient.opened.size()>before,"committed network fixture opens control connection");
        PinnedClient.FakeConnection control=last();control.event("{\"type\":\"ready\",\"linkId\":\"C\",\"nonce\":\"1\"}");
        await(()->TopReceiveService.status().contains("已连接"),"committed network fixture authenticates");
        // Supply only the already-committed Job boundary; no file worker or save
        // is invoked. The network callback itself is the production callback.
        Class<?> type=Class.forName("lab.magiccalendar.TopReceiveService$Job");
        var create=type.getDeclaredConstructors()[0];create.setAccessible(true);
        Object job=create.newInstance(service,new org.json.JSONObject().put("id","01234567-89ab-cdef-0123-456789abcdef")
            .put("files",new org.json.JSONArray().put(new org.json.JSONObject())),new org.json.JSONObject().put("token","A"));
        var commit=type.getDeclaredMethod("commit");commit.setAccessible(true);commit.invoke(job);
        var active=TopReceiveService.class.getDeclaredField("active");active.setAccessible(true);active.set(service,job);
        int resolves=TrustedPeerDiscovery.resolves,opens=PinnedClient.opened.size();
        ConnectivityManager.callback.onAvailable(new Network());
        check(!control.disconnected,"unrelated network does not replace committed control link");
        check(TrustedPeerDiscovery.resolves==resolves&&PinnedClient.opened.size()==opens,"committed batch is not reoffered through discovery reconnect");
        control.event("{\"type\":\"ping\",\"linkId\":\"C\",\"nonce\":\"2\"}");
        await(()->PinnedClient.report.optString("heartbeat").equals("2"),"committed connection keeps heartbeat after network epoch invalidation");
        service.onStartCommand(new Intent().setAction("lab.magiccalendar.STOP_TOP_RECEIVE"),0,61);service.onDestroy();
    }
    private static Object field(TopReceiveService service,String name){
        try{var f=TopReceiveService.class.getDeclaredField(name);f.setAccessible(true);return f.get(service);}
        catch(Exception invalid){throw new AssertionError(invalid);}
    }
    private static void backgroundHandoff()throws Exception{
        // No resumed Activity or focus callback participates after this point.
        Context c=new Context();Context.preferences.clear();SyncEngine engine=SyncEngine.get(c);
        String owner="a1".repeat(32);int starts=Context.starts,opens=PinnedClient.opened.size();
        java.util.List<String> gaps=new java.util.ArrayList<>();
        engine.publish(new SyncEngine.State(true,false,false,""));
        HomeActivity host=new HomeActivity();
        TopReceiveService.ensureAutomatic(host,engine.state());
        check(Context.starts==starts,"loading a pair cannot create a new choice");
        requested(c,owner);saved(c).edit().putString("pausedBinding",owner).commit();
        TopReceiveService.ensureAutomatic(host,engine.state());
        check(Context.starts==starts,"cold launch respects pause");
        requested(c,owner);CompanionClient.permission=false;
        TopReceiveService.ensureAutomatic(host,engine.state());
        check(Context.starts==starts,"cold launch respects network permission");
        CompanionClient.permission=true;
        TopReceiveService.ensureAutomatic(host,engine.state());
        TopReceiveService.ensureAutomatic(host,engine.state());
        if(Context.starts!=starts+1)gaps.add("cold handoff missed before Activity stopped");
        TopReceiveService service=new TopReceiveService();service.onCreate();
        try{
            check(service.onStartCommand(Context.lastStart,0,80)==1,"restored service waits independently");
            check(PinnedClient.opened.size()==opens,"no I/O until original pair checked");
            engine.publish(pair(owner));
            await(()->PinnedClient.opened.size()>opens,"service resumes on pair publication after UI left");
            PinnedClient.FakeConnection channel=last();
            android.app.NotificationManager.denyUpdates=true;
            NoticeMirrorService.denied=true;
            channel.event("{\"type\":\"ready\",\"linkId\":\"BG\",\"nonce\":\"b1\"}");
            await(()->NoticeMirrorService.deniedReads>0&&!(Boolean)field(service,"featureSending"),"background optional state read finishes");
            if(PinnedClient.report==null||!"b1".equals(PinnedClient.report.optString("heartbeat"))
                    ||!"false".equals(PinnedClient.report.optString("notificationsAuthorized")))gaps.add("optional status rejection suppressed file ACK");
            NoticeMirrorService.denied=false;android.app.NotificationManager.denyUpdates=false;
            PinnedClient.holdReports=true;PinnedClient.failReports=1;
            channel.event("{\"type\":\"ping\",\"linkId\":\"BG\",\"nonce\":\"b2\"}");
            await(()->PinnedClient.reportActive.get()==1,"older report is in flight");
            channel.event("{\"type\":\"ping\",\"linkId\":\"BG\",\"nonce\":\"b3\"}");
            await(()->(Boolean)field(service,"featureDirty"),"new heartbeat queued during older report");
            PinnedClient.holdReports=false;
            await(()->!(Boolean)field(service,"featureSending"),"reporter settles");
            if(PinnedClient.report==null||!"b3".equals(PinnedClient.report.optString("heartbeat")))gaps.add("failed ACK discarded a newer nonce");
            if(service.foregroundCount!=1)gaps.add("background update attempted a second foreground promotion");
            // Loss and recovery can happen within the same debounce window.
            PinnedClient.offline=true;
            ConnectivityManager.callback.onLost(new Network());
            await(()->channel.disconnected&&TopReceiveService.status().contains("连接中断"),"background socket loss detected");
            ReceiveLifecycle.Retry backoff=(ReceiveLifecycle.Retry)field(service,"retry");
            for(int i=0;i<6;i++)backoff.failureDelay();
            int previous=TrustedPeerDiscovery.networks;
            PinnedClient.offline=false;
            ConnectivityManager.callback.onAvailable(new Network());
            ConnectivityManager.callback.onAvailable(new Network());
            android.os.Handler.flushDelayed();
            if(TrustedPeerDiscovery.networks!=previous+1)gaps.add("fast network return swallowed by leading edge");
            else {
                await(()->last()!=channel,"reconnect does not require an Activity");
                last().event("{\"type\":\"ready\",\"linkId\":\"BG2\",\"nonce\":\"b4\"}");
                await(()->"b4".equals(PinnedClient.report.optString("heartbeat")),"restored link acknowledged by background service");
            }
            service.onStartCommand(new Intent().setAction("lab.magiccalendar.STOP_TOP_RECEIVE"),0,81);
            int signals=TrustedPeerDiscovery.networks;
            android.os.Handler.flushDelayed();
            check(signals==TrustedPeerDiscovery.networks&&!TopReceiveService.active(),"manual pause invalidates pending signals");
        }finally{NoticeMirrorService.denied=false;android.app.NotificationManager.denyUpdates=false;PinnedClient.holdReports=false;PinnedClient.offline=false;service.onDestroy();}
        check(gaps.isEmpty(),"background regressions: "+gaps);
    }
    private static void recoveredBeforeDelayedNetworkEvent()throws Exception{
        Context c=new Context();int opens=PinnedClient.opened.size();TopReceiveService service=begin(c,"A");
        try{
            await(()->PinnedClient.opened.size()>opens,"owned link opened");
            PinnedClient.FakeConnection original=last();
            // Hold discovery after loss so the return is queued before the next connection.
            TrustedPeerDiscovery.enteredBinding="";TrustedPeerDiscovery.gateBinding="A";
            ConnectivityManager.callback.onLost(new Network());
            ConnectivityManager.callback.onAvailable(new Network());
            await(()->original.disconnected&&"A".equals(TrustedPeerDiscovery.enteredBinding),"lost socket leaves reader");
            TrustedPeerDiscovery.gateBinding="";
            await(()->last()!=original,"new socket acquired before trailing callback");
            PinnedClient.FakeConnection replacement=last();
            replacement.event("{\"type\":\"ready\",\"linkId\":\"renewed\",\"nonce\":\"renewed-ack\"}");
            await(()->"renewed-ack".equals(PinnedClient.report.optString("heartbeat")),"new socket has acknowledged");
            int resets=TrustedPeerDiscovery.networks;
            android.os.Handler.flushDelayed();
            check(!replacement.disconnected&&resets==TrustedPeerDiscovery.networks,"late callback cannot tear down a recovered link");
            ConnectivityManager.callback.onAvailable(new Network());
            service.onStartCommand(new Intent().setAction("lab.magiccalendar.STOP_TOP_RECEIVE"),0,82);
            resets=TrustedPeerDiscovery.networks;
            android.os.Handler.flushDelayed();
            check(resets==TrustedPeerDiscovery.networks,"shutdown cancels queued network wake");
        }finally{TrustedPeerDiscovery.gateBinding="";service.onDestroy();}
    }
    private static void featureQueueBoundaries()throws Exception{
        Context c=new Context();int opens=PinnedClient.opened.size();TopReceiveService service=begin(c,"A");
        await(()->PinnedClient.opened.size()>opens,"feature queue fixture opens control");
        PinnedClient.holdReports=true;int started=PinnedClient.reportStarted.get();
        PinnedClient.FakeConnection first=last();first.event("{\"type\":\"ready\",\"linkId\":\"F1\",\"nonce\":\"n1\"}");
        await(()->PinnedClient.reportActive.get()==1,"one slow feature request in flight");
        for(int i=0;i<2000;i++)TopReceiveService.reportFeatures();
        check(PinnedClient.reportStarted.get()==started+1,"two thousand state events do not enqueue requests");
        check((Boolean)field(service,"featureSending")&&(Boolean)field(service,"featureDirty"),"in flight reporter keeps just dirty bit");
        first.event("{\"type\":\"ping\",\"linkId\":\"F1\",\"nonce\":\"n2\"}");
        await(()->field(service,"heartbeatNonce").equals("n2"),"reader processes latest nonce while post is slow");
        NoticeMirrorService.mirror=true;TopReceiveService.reportFeatures();PinnedClient.holdReports=false;
        final int followUp=started+2;
        await(()->PinnedClient.reportStarted.get()==followUp&&!(Boolean)field(service,"featureSending"),"exactly one latest follow-up report drains dirty bit");
        check(PinnedClient.report.optString("heartbeat").equals("n2")&&PinnedClient.report.optString("notificationsEnabled").equals("true"),"follow-up constructs latest nonce and flags");
        check(PinnedClient.reportMaximum.get()==1,"feature HTTP request concurrency stays one");
        PinnedClient.holdReports=true;PinnedClient.failReports=1;started=PinnedClient.reportStarted.get();
        TopReceiveService.reportFeatures();await(()->PinnedClient.reportActive.get()==1,"failing request starts");
        for(int i=0;i<500;i++)TopReceiveService.reportFeatures();
        PinnedClient.holdReports=false;
        await(()->!(Boolean)field(service,"featureSending"),"failure releases reporter");
        check(PinnedClient.reportStarted.get()==started+1,"failure does not replay queued dirty marker");
        started=PinnedClient.reportStarted.get();TopReceiveService.reportFeatures();
        final int expected=started+1;
        await(()->PinnedClient.reportStarted.get()==expected&&!(Boolean)field(service,"featureSending"),"next real event retries fresh state after failure");
        service.onStartCommand(new Intent().setAction("lab.magiccalendar.STOP_TOP_RECEIVE"),0,70);service.onDestroy();NoticeMirrorService.mirror=false;
    }
    private static void featureStaleSnapshots()throws Exception{
        Context c=new Context();int opens=PinnedClient.opened.size();TopReceiveService service=begin(c,"A");
        final int initialOpen=opens;
        await(()->PinnedClient.opened.size()>initialOpen,"stale feature fixture opens control");
        int started=PinnedClient.reportStarted.get();CompanionClient.targetEntered=false;CompanionClient.holdTarget=true;
        last().event("{\"type\":\"ready\",\"linkId\":\"OLD\",\"nonce\":\"old\"}");
        await(()->CompanionClient.targetEntered,"feature preparation delayed before HTTP");
        opens=PinnedClient.opened.size();SyncEngine.get(c).publish(pair("B"));final int boundOpen=opens;
        await(()->PinnedClient.opened.size()>boundOpen&&last().token.equals("B"),"new binding connects despite old report preparation");
        last().event("{\"type\":\"ready\",\"linkId\":\"NEW\",\"nonce\":\"new\"}");
        await(()->field(service,"heartbeatNonce").equals("new"),"new link nonce supersedes queued old report");
        CompanionClient.holdTarget=false;
        final int newBindingPost=started+1;
        await(()->PinnedClient.reportStarted.get()==newBindingPost&&!(Boolean)field(service,"featureSending"),"only new binding snapshot is posted");
        check(PinnedClient.reportTargets.get(PinnedClient.reportTargets.size()-1).equals("B")&&PinnedClient.report.optString("linkId").equals("NEW"),"old binding does not emit stale feature snapshot");
        // Reconnect the same stable binding: its connection identity, not only
        // the binding hash, must invalidate the pending feature preparation.
        CompanionClient.targetEntered=false;CompanionClient.holdTarget=true;TopReceiveService.reportFeatures();
        await(()->CompanionClient.targetEntered,"same-binding old connection report delayed");
        opens=PinnedClient.opened.size();final int reconnectOpen=opens;
        ConnectivityManager.callback.onAvailable(new Network());
        await(()->PinnedClient.opened.size()>reconnectOpen,"same binding establishes replacement control connection");
        last().event("{\"type\":\"ready\",\"linkId\":\"NEW2\",\"nonce\":\"new2\"}");
        await(()->field(service,"heartbeatNonce").equals("new2"),"replacement connection ready parsed");
        started=PinnedClient.reportStarted.get();CompanionClient.holdTarget=false;final int posts=started+1;
        await(()->PinnedClient.reportStarted.get()==posts&&!(Boolean)field(service,"featureSending"),"only replacement connection snapshot posted");
        check(PinnedClient.report.optString("linkId").equals("NEW2"),"same binding cannot preserve old linkId snapshot");
        service.onStartCommand(new Intent().setAction("lab.magiccalendar.STOP_TOP_RECEIVE"),0,71);service.onDestroy();
    }
    private static void delivered(ReceiveRestoreReceiver receiver,Context c,String action)throws Exception{
        int finished=android.content.BroadcastReceiver.finishes;
        receiver.onReceive(c,new Intent().setAction(action));
        await(()->android.content.BroadcastReceiver.finishes>finished,"system event async work finishes");
    }
    private static void systemEvents()throws Exception{
        Context c=new Context();Context.preferences.clear();
        String target="ab".repeat(32);SyncEngine.get(c).publish(pair(target));
        org.json.JSONObject valid=new org.json.JSONObject().put("endpoint","https://192.168.1.8:18451")
            .put("pin","cd".repeat(32)).put("token",target).put("topReceive",true);
        PrivateStore.pair=valid;ReceiveRestoreReceiver receiver=new ReceiveRestoreReceiver();
        int starts=Context.starts,loads=PrivateStore.loads,resolves=TrustedPeerDiscovery.resolves;
        requested(c,target);android.os.UserManager.unlocked=false;
        receiver.onReceive(c,new Intent().setAction(Intent.ACTION_BOOT_COMPLETED));
        check(Context.starts==starts&&PrivateStore.loads==loads,"locked boot never reads credential store or starts receiver");
        int engineReads=SyncEngine.getCalls;
        TopReceiveService locked=new TopReceiveService();locked.onCreate();
        check(locked.onStartCommand(null,0,40)==2,"locked service entry is not restorable");locked.onDestroy();
        check(SyncEngine.getCalls==engineReads,"locked service entry never starts credential restoration worker");
        android.os.UserManager.unlocked=true;
        receiver.onReceive(c,new Intent().setAction("android.intent.action.USER_PRESENT"));
        check(Context.starts==starts&&PrivateStore.loads==loads,"ordinary unlock never becomes periodic restart trigger");
        saved(c).edit().putBoolean("requested",false).commit();
        delivered(receiver,c,Intent.ACTION_BOOT_COMPLETED);
        check(Context.starts==starts&&PrivateStore.loads==loads,"boot before first enable does nothing");
        requested(c,target);saved(c).edit().putString("pausedBinding",target).commit();
        delivered(receiver,c,Intent.ACTION_BOOT_COMPLETED);
        check(Context.starts==starts&&PrivateStore.loads==loads,"boot respects explicit manual pause before decrypting");
        requested(c,target);PrivateStore.pair=null;
        delivered(receiver,c,Intent.ACTION_BOOT_COMPLETED);
        check(Context.starts==starts,"forgotten pairing cannot restart at boot");
        PrivateStore.pair=new org.json.JSONObject().put("endpoint","https://192.168.1.8:18451")
            .put("pin","cd".repeat(32)).put("token","ef".repeat(32)).put("topReceive",true);
        delivered(receiver,c,Intent.ACTION_BOOT_COMPLETED);
        check(Context.starts==starts,"unapproved different binding cannot restart at boot");
        PrivateStore.pair=valid;Context.denyStart=true;
        delivered(receiver,c,Intent.ACTION_MY_PACKAGE_REPLACED);
        check(Context.starts==starts&&saved(c).getBoolean("requested",false),"system start denial retains intent and schedules no retry storm");
        check(TopReceiveService.status().contains("系统暂不允许"),"start denial gives actionable state");
        Context.denyStart=false;
        delivered(receiver,c,Intent.ACTION_BOOT_COMPLETED);
        check(Context.starts==starts+1,"first unlocked boot restores prior valid enabled pair");
        delivered(receiver,c,Intent.ACTION_MY_PACKAGE_REPLACED);
        check(Context.starts==starts+1,"second system event coalesces pending start");
        check(TrustedPeerDiscovery.resolves==resolves,"boot receiver does not discover before service startup");
        TopReceiveService service=new TopReceiveService();service.onCreate();service.onStartCommand(Context.lastStart,0,22);
        check(TopReceiveService.active(),"boot intent enters actual foreground service path");
        service.onStartCommand(new Intent().setAction("lab.magiccalendar.STOP_TOP_RECEIVE"),0,23);service.onDestroy();
    }
    private static void legacyUpgrade()throws Exception{
        Context c=new Context();ReceiveRestoreReceiver receiver=new ReceiveRestoreReceiver();
        Context.preferences.clear();
        String target="ab".repeat(32),other="cd".repeat(32);
        org.json.JSONObject oldPair=new org.json.JSONObject().put("endpoint","https://192.168.1.8:18451")
            .put("pin",other).put("token","ef".repeat(32)).put("stableBinding",target).put("topReceive",true);
        SyncEngine.get(c).publish(pair(target));
        int starts=Context.starts,loads=PrivateStore.loads;
        PrivateStore.pair=oldPair;android.os.UserManager.unlocked=false;
        receiver.onReceive(c,new Intent().setAction(Intent.ACTION_MY_PACKAGE_REPLACED));
        check(Context.starts==starts&&PrivateStore.loads==loads,"locked update leaves the credential store untouched");
        android.os.UserManager.unlocked=true;
        PrivateStore.pair=null;
        delivered(receiver,c,Intent.ACTION_MY_PACKAGE_REPLACED);
        check(Context.starts==starts&&!saved(c).contains("requested"),"clean or forgotten installation does not create receive intent");
        PrivateStore.pair=oldPair.put("topReceive",false);
        delivered(receiver,c,Intent.ACTION_MY_PACKAGE_REPLACED);
        check(Context.starts==starts&&!saved(c).contains("requested"),"v22 pair never authorized for top reception stays off");
        PrivateStore.pair=oldPair.put("topReceive",true);
        saved(c).edit().putString("pausedBinding",target).commit();
        delivered(receiver,c,Intent.ACTION_MY_PACKAGE_REPLACED);
        delivered(receiver,c,Intent.ACTION_BOOT_COMPLETED);
        check(Context.starts==starts&&target.equals(saved(c).getString("pausedBinding","")),"v22 manual pause survives replacement and reboot");
        Context.preferences.clear();CompanionClient.permission=false;
        delivered(receiver,c,Intent.ACTION_MY_PACKAGE_REPLACED);
        check(Context.starts==starts&&!saved(c).contains("requested"),"revoked LAN permission prevents migration");
        CompanionClient.permission=true;oldPair.put("token","invalid");
        delivered(receiver,c,Intent.ACTION_MY_PACKAGE_REPLACED);
        check(Context.starts==starts&&!saved(c).contains("requested"),"damaged credential cannot become an enabled binding");
        oldPair.put("token","ef".repeat(32));
        PrivateStore.pair=new org.json.JSONObject().put("endpoint",oldPair.getString("endpoint")).put("pin",other)
            .put("token",oldPair.getString("token")).put("stableBinding",target).put("topReceive",true).put("transportRevision",1);
        delivered(receiver,c,Intent.ACTION_MY_PACKAGE_REPLACED);
        check(Context.starts==starts&&!saved(c).contains("requested"),"new-format pairing cannot impersonate a legacy opt-in");
        PrivateStore.pair=oldPair;
        saved(c).edit().putBoolean("requested",false).putString("requestedBinding",target).commit();
        delivered(receiver,c,Intent.ACTION_MY_PACKAGE_REPLACED);
        check(Context.starts==starts&&!saved(c).getBoolean("requested",true),"a previously revoked or disabled modern choice stays off");
        Context.preferences.clear();saved(c).edit().putString("requestedBinding",target).commit();
        delivered(receiver,c,Intent.ACTION_MY_PACKAGE_REPLACED);
        check(Context.starts==starts&&!saved(c).contains("requested"),"incomplete modern policy is never treated as v22");
        Context.preferences.clear();
        delivered(receiver,c,Intent.ACTION_MY_PACKAGE_REPLACED);
        check(Context.starts==starts+1&&target.equals(Context.lastStart.getStringExtra("binding")),"v22 active paired receiver restarts directly on same-signer update");
        check(saved(c).getBoolean("requested",false)&&target.equals(saved(c).getString("requestedBinding","")),"upgrade persists the original binding before starting the service");
        delivered(receiver,c,Intent.ACTION_BOOT_COMPLETED);
        check(Context.starts==starts+1,"nearby boot and upgrade events do not duplicate startup");
        // A local re-pair between the broadcast and service initialization may not inherit this request.
        SyncEngine.get(c).publish(pair(other));
        TopReceiveService stale=new TopReceiveService();stale.onCreate();stale.onStartCommand(Context.lastStart,0,45);
        check(!TopReceiveService.active()&&target.equals(saved(c).getString("requestedBinding","")),"changed binding cannot absorb an in-flight migration");
        stale.onDestroy();SyncEngine.get(c).publish(pair(target));Context.preferences.clear();
        delivered(receiver,c,Intent.ACTION_BOOT_COMPLETED);
        check(Context.starts==starts+2,"first unlocked boot can migrate an update delivered while locked");
        int opened=PinnedClient.opened.size();TopReceiveService service=new TopReceiveService();service.onCreate();
        check(service.onStartCommand(Context.lastStart,0,46)==1,"migrated binding reaches the foreground service");
        await(()->PinnedClient.opened.size()>opened&&last().token.equals(target),"legacy upgrade opens the ordinary authenticated receiver path without an Activity");
        service.onStartCommand(new Intent().setAction("lab.magiccalendar.STOP_TOP_RECEIVE"),0,47);service.onDestroy();
        delivered(receiver,c,Intent.ACTION_MY_PACKAGE_REPLACED);
        check(Context.starts==starts+2&&!saved(c).getBoolean("requested",true),"pausing after upgrade is durable across later updates");
    }
    public static void main(String[] args){
        try{policy();entries();terminalErrors();terminalRace();discoveryCancellation();committedNetworkEvent();featureQueueBoundaries();featureStaleSnapshots();systemEvents();legacyUpgrade();backgroundHandoff();recoveredBeforeDelayedNetworkEvent();System.out.println("{\"allPass\":true,\"checks\":"+checks+",\"realAndroidAccessed\":false,\"networkSocketsOpened\":false,\"apkBuilt\":false}");System.exit(0);}
        catch(Throwable failure){failure.printStackTrace();System.exit(1);}
    }
}
