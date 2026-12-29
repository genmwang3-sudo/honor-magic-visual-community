package lab.magiccalendar;
import android.content.Context;
import android.content.ContentResolver;
import java.lang.reflect.*;
import java.nio.file.*;
import java.util.*;
import org.json.*;

/** Executes the real receive/download/MediaStore publication path against owned storage and fake HTTPS. */
public final class SavedAckChecks{
 static int checks,sequence;static final List<String> cases=new ArrayList<>();static String base;
 static void check(boolean condition,String label){if(!condition)throw new AssertionError(label);checks++;}
 static final class Fixture{
  final TopReceiveService service=new TopReceiveService();final Object job;final Class<?> type;
  Fixture(int count,PinnedClient.Mode mode)throws Exception{
   System.setProperty("fixture.root",Path.of(base,"case-"+(++sequence)).toString());
   Files.createDirectories(Path.of(System.getProperty("fixture.root")));
   Context.preferences.clear();ContentResolver.reset();FileEngine.records.clear();PinnedClient.reset(count,mode);
   SyncEngine.get(service).publish(new SyncEngine.State(false,true,true,"owned"));
   field("binding").set(service,"owned");
   JSONArray entries=new JSONArray();
   for(int i=0;i<count;i++)entries.put(new JSONObject().put("name","owned-"+i+".txt").put("transferId",UUID.randomUUID().toString()).put("index",i)
     .put("pre",PinnedClient.pres[i]).put("size",(long)PinnedClient.payloads[i].length));
   JSONObject packet=new JSONObject().put("id",UUID.randomUUID().toString()).put("files",entries);
   JSONObject target=new JSONObject().put("token","owned").put("endpoint","memory:pc");
   type=Class.forName("lab.magiccalendar.TopReceiveService$Job");
   Constructor<?> constructor=type.getDeclaredConstructor(TopReceiveService.class,JSONObject.class,JSONObject.class);constructor.setAccessible(true);
   job=constructor.newInstance(service,packet,target);Method commit=type.getDeclaredMethod("commit");commit.setAccessible(true);commit.invoke(job);
   field("active").set(service,job);
  }
  static Field field(String name)throws Exception{Field f=TopReceiveService.class.getDeclaredField(name);f.setAccessible(true);return f;}
  void receive()throws Exception{
   Method receive=TopReceiveService.class.getDeclaredMethod("receive",type);receive.setAccessible(true);
   try{receive.invoke(service,job);}catch(InvocationTargetException error){throw new RuntimeException(error.getCause());}
  }
  void cancel()throws Exception{Method method=type.getDeclaredMethod("cancel");method.setAccessible(true);method.invoke(job);}
  void bytesMatchPublished(){
   for(ContentResolver.Row row:ContentResolver.rows)if(row.published)check(Arrays.equals(row.bytes.toByteArray(),PinnedClient.payloads[row.index]),"published owned bytes match full source");
   check(ContentResolver.deletedPublished==0,"published file is never deleted");
  }
  int attempts(){return Arrays.stream(PinnedClient.savedCalls).sum();}
  void cleanup(){service.onDestroy();}
 }
 static void run(String name,RunnableChecked test)throws Exception{test.run();cases.add(name);}
 interface RunnableChecked{void run()throws Exception;}
 static void healthy()throws Exception{
  Fixture f=new Fixture(3,PinnedClient.Mode.HEALTHY);
  try{
   f.receive();check(ContentResolver.publications==3,"all files actually published");check(f.attempts()==3,"one saved ACK per healthy file");
   check(PinnedClient.failed.isEmpty(),"healthy receive never fails");check(FileEngine.records.size()==3,"published files recorded once");
   check(TopReceiveService.status().contains("接收完成"),"all saved and confirmed completion displayed");f.bytesMatchPublished();
   f.receive();check(ContentResolver.publications==3&&f.attempts()==3,"same Job invocation cannot publish or ACK again");
  }finally{f.cleanup();}
 }
 static void onceLost()throws Exception{
  Fixture f=new Fixture(1,PinnedClient.Mode.LOSE_ONCE);
  try{
   f.receive();check(ContentResolver.publications==1,"lost final response does not save a second copy");
   check(f.attempts()==2&&PinnedClient.accepted.size()==1,"only saved metadata retried idempotently twice");
   check(PinnedClient.failed.isEmpty(),"recovered saved receipt never sends failed");check(TopReceiveService.status().contains("接收完成"),"receipt recovery completes known save");
   f.bytesMatchPublished();
  }finally{f.cleanup();}
 }
 static void unknown(int count)throws Exception{
  Fixture f=new Fixture(count,PinnedClient.Mode.LOSE_ALWAYS);
  try{
   f.receive();check(ContentResolver.publications==1,"unconfirmed saved file remains visible exactly once");
   check(f.attempts()==2,"saved receipt retry count bounded at two");
   check(PinnedClient.failed.isEmpty(),"lost ACK never emits false failed");
   check(TopReceiveService.status().contains("电脑确认未知")&&!TopReceiveService.status().contains("接收未完成"),"published file displays confirmation unknown");
   check(TopReceiveService.status().contains("勿重"),"unknown warns against duplicate resend");
   if(count>1){check(ContentResolver.rows.size()==1,"later entries are not silently published");check(TopReceiveService.status().contains("1/"+count)&&TopReceiveService.status().contains("其余未保存"),"remaining unsaved batch state stays explicit");}
   check(FileEngine.records.size()==1,"actual published history retained");f.bytesMatchPublished();
   f.receive();check(ContentResolver.publications==1&&f.attempts()==2,"same unknown Job cannot repeat save or reset receipt budget");
  }finally{f.cleanup();}
 }
 static void laterUnknown()throws Exception{
  Fixture f=new Fixture(3,PinnedClient.Mode.LOSE_ALWAYS);
  try{
   PinnedClient.failIndex=1;f.receive();
   check(ContentResolver.publications==2,"earlier confirmed and later unconfirmed files both stay published");
   check(Arrays.equals(PinnedClient.savedCalls,new int[]{1,2,0}),"receipt retry affects only unknown second file");
   check(PinnedClient.failed.isEmpty(),"mixed confirmed/unknown batch never emits false save failure");
   check(FileEngine.records.size()==2,"both actual saves retained in phone history");
   check(TopReceiveService.status().contains("已保存 2/3")&&TopReceiveService.status().contains("电脑确认未知")&&TopReceiveService.status().contains("其余未保存"),"known local saves and untouched tail stay explicit");
   f.bytesMatchPublished();
  }finally{f.cleanup();}
 }
 static void prePublicationFailures()throws Exception{
  for(int kind=0;kind<3;kind++){
   Fixture f=new Fixture(1,PinnedClient.Mode.HEALTHY);
   try{
    if(kind==0)PinnedClient.dataFail=0;else if(kind==1)PinnedClient.verifyFail=0;else ContentResolver.failPublish=0;
    f.receive();check(ContentResolver.publications==0,"failure before actual publication is not unknown success");
    check(f.attempts()==0&&FileEngine.records.isEmpty(),"unpublished file never gets saved receipt/history");
    check(PinnedClient.failed.equals(List.of(0)),"unpublished failure reports its actual index");
    check(PinnedClient.failureProof.equals(List.of(true)),"new failure declares pre-publication boundary");
    check(TopReceiveService.status().contains("尚未保存")&&!TopReceiveService.status().contains("确认未知"),"no saved content uses genuine unsaved status");
    check(ContentResolver.rows.stream().allMatch(row->row.deleted),"only pending rows are rolled back");
   }finally{f.cleanup();}
  }
 }
 static void partialFailure()throws Exception{
  Fixture f=new Fixture(3,PinnedClient.Mode.HEALTHY);
  try{
   PinnedClient.dataFail=1;f.receive();check(ContentResolver.publications==1,"first file stays published after next content fails");
   check(PinnedClient.failed.equals(List.of(1)),"second failure never misreports index zero");
   check(PinnedClient.failureProof.equals(List.of(true)),"partial real failure reports unpublished index");
   check(PinnedClient.savedCalls[0]==1&&PinnedClient.savedCalls[1]==0&&PinnedClient.savedCalls[2]==0,"remaining entries never receive false saved ACKs");
   check(TopReceiveService.status().contains("已保存 1/3")&&TopReceiveService.status().contains("其余未保存")&&!TopReceiveService.status().contains("确认未知"),"partial success and later unsaved content are distinct");
   check(ContentResolver.rows.size()==2&&ContentResolver.rows.get(1).deleted,"second pending row removed, third never created");f.bytesMatchPublished();
  }finally{f.cleanup();}
 }
 static void rejectedAndMalformedReceipt()throws Exception{
  for(PinnedClient.Mode mode:List.of(PinnedClient.Mode.REJECT,PinnedClient.Mode.INVALID_ACK)){
   Fixture f=new Fixture(1,mode);
   try{
    f.receive();check(ContentResolver.publications==1,"already published file retained after terminal receipt rejection");
    check(f.attempts()==1,"401 or malformed ACK never retries indefinitely");
    check(PinnedClient.failed.isEmpty()&&TopReceiveService.status().contains("确认未知"),"rejected confirmation never claims save failed");f.bytesMatchPublished();
   }finally{f.cleanup();}
  }
 }
 static void cancelAndRebind()throws Exception{
  Fixture cancelled=new Fixture(2,PinnedClient.Mode.HEALTHY);
  try{
   ContentResolver.afterPublish=()->{try{cancelled.cancel();}catch(Exception error){throw new RuntimeException(error);}};
   cancelled.receive();check(ContentResolver.publications==1&&cancelled.attempts()==0,"cancel after publication sends no new receipt or content");
   check(PinnedClient.failed.isEmpty()&&TopReceiveService.status().contains("确认未知"),"cancel preserves published versus unconfirmed distinction");
   check(TopReceiveService.status().contains("其余未保存"),"cancel retains later unsaved entries");cancelled.bytesMatchPublished();
  }finally{cancelled.cleanup();}
  Fixture rebound=new Fixture(2,PinnedClient.Mode.LOSE_ALWAYS);
  try{
   PinnedClient.afterLost=()->SyncEngine.get(rebound.service).publish(new SyncEngine.State(false,true,true,"new-pair"));
   rebound.receive();check(ContentResolver.publications==1&&rebound.attempts()==1,"binding change cuts off second receipt retry");
   check(PinnedClient.receiptTargets.equals(List.of("owned")),"old receipt never uses replacement credential");
   check(PinnedClient.failed.isEmpty()&&ContentResolver.rows.size()==1,"re-pair cannot publish or fail remaining old batch");rebound.bytesMatchPublished();
  }finally{rebound.cleanup();}
 }
 public static void main(String[] args)throws Exception{
  base=System.getProperty("fixture.root");
  if(args.length>0&&args[0].equals("--observe-lost")){
   Fixture f=new Fixture(1,PinnedClient.Mode.LOSE_ALWAYS);f.receive();
   System.out.println("{\"published\":"+ContentResolver.publications+",\"savedRequests\":"+f.attempts()+",\"failedRequests\":"+PinnedClient.failed.size()+",\"phoneStatus\":\""+TopReceiveService.status()+"\"}");f.cleanup();return;
  }
  run("all-success-once-only",SavedAckChecks::healthy);run("one-lost-final-response",SavedAckChecks::onceLost);
  run("all-receipt-responses-lost",()->unknown(1));run("unknown-stops-rest-of-batch",()->unknown(3));run("later-ack-unknown-preserves-earlier-success",SavedAckChecks::laterUnknown);
  run("three-pre-publication-failures",SavedAckChecks::prePublicationFailures);run("partial-real-content-failure",SavedAckChecks::partialFailure);
  run("terminal-or-invalid-receipt",SavedAckChecks::rejectedAndMalformedReceipt);run("cancel-or-repair-after-publication",SavedAckChecks::cancelAndRebind);
  System.out.println("{\"allPass\":true,\"checks\":"+checks+",\"cases\":[\""+String.join("\",\"",cases)+"\"],\"actualReceive\":true,\"networkSocketsOpened\":false,\"realAndroidAccessed\":false,\"apkBuilt\":false}");
 }
}
