package lab.magiccalendar;

import android.app.*;
import android.content.*;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.net.Uri;
import android.os.*;
import android.view.View;
import android.widget.*;
import org.json.*;
import java.util.*;

final class FilePanel extends PageController implements FileEngine.Listener {
    private FileEngine engine;private TextView status,title;
    private LinearLayout offers,historyRows,historyFilters,task;private ProgressBar progress;
    private final List<Button> actions=new ArrayList<>();
    private Button retryUpload,retryDownload,save,pause,choose,shareSend,discardBatch;
    private TextView shareStatus;
    private ArrayList<Uri> sharedFiles=new ArrayList<>();
    private String confirmedShareBinding,shareShortcutId;
    private boolean tryDirectShare;
    private String shareError;
    private int renderedShareCount=-1;
    private boolean shownPaired;
    void refreshPairing(){if(shownPaired!=SyncEngine.get(this).state().paired)show();else updateShareControls(engine.state());tryAutomaticShare();}
    private String shownOffers="",shownHistory,pendingAction,exportId;
    private boolean computerFiles,renderedComputer;
    private int historyFilter;
    @SuppressWarnings("deprecation")
    FilePanel(HomeActivity host,Bundle state) {
        super(host,HomeActivity.FILES);
        engine=FileEngine.get(this);
        ui=new MagicUi(host);
        if(state!=null) {
            pendingAction=state.getString("action");
            exportId=state.getString("exportId");
            computerFiles=state.getBoolean("computerFiles");
            historyFilter=Math.max(0,Math.min(2,state.getInt("historyFilter")));
            confirmedShareBinding=state.getString("shareBinding");
            shareShortcutId=state.getString("shareShortcutId");
            shareError=state.getString("shareError");
            ArrayList<Uri> staged=state.getParcelableArrayList("sharedFiles");
            if(staged!=null)sharedFiles=staged;
        }
        show();
        restoreScroll(state);
    }

    void receiveShare(SharedFiles selection) {
        if(sharedFiles.isEmpty()){
            sharedFiles=new ArrayList<>(selection.uris);
            shareShortcutId=selection.shortcutId;
            tryDirectShare=true;
            shareError=null;
        }
        else Toast.makeText(this,"请先发送或取消上一组分享文件",Toast.LENGTH_LONG).show();
        computerFiles=false;
        show();
        tryAutomaticShare();
    }
    void shareFailed(String error){
        shareError=error;
        computerFiles=false;
        renderedShareCount=-1;
        show();
    }
    private void nav(String page){host.navigate(page);}
    private Button actionButton(LinearLayout p,String text,boolean primary,Runnable click){Button b=ui.button(p,text,primary,()->{if(!engine.state().busy)click.run();});actions.add(b);return b;}
    @Override boolean back(){
        if(!computerFiles)return false;
        computerFiles=false;
        show();
        return true;
    }
    private void openComputerFiles(){
        if(!SyncEngine.get(this).state().paired){nav("device");return;}
        computerFiles=true;
        show();
        if(!engine.state().busy)action("list");
    }
    private void show(){
        boolean paired=SyncEngine.get(this).state().paired;
        if(computerFiles==renderedComputer&&renderedShareCount==sharedFiles.size()&&shownPaired==paired){changed(engine.state());return;}
        int direction=computerFiles==renderedComputer?0:computerFiles?1:-1;
        renderedComputer=computerFiles;
        actions.clear();shownOffers="";shownHistory=null;offers=historyRows=historyFilters=null;
        choose=shareSend=null;shareStatus=null;renderedShareCount=sharedFiles.size();
        LinearLayout root=ui.screen(computerFiles?"电脑文件":"文件",computerFiles?this::back:null);
        shownPaired=paired;
        if(computerFiles){
            ui.headerAction("sync","刷新电脑文件",()->{if(!engine.state().busy&&shownPaired)action("list");});
            LinearLayout list=ui.card(root,false);
            ui.title(list,"monitor","电脑共享文件");
            if(paired){offers=ui.column();list.addView(offers);}
            else ui.button(list,"连接电脑",true,()->nav("device"));
        }else{
            ui.headerAction("sliders_horizontal","传输设置",()->ui.sheet("传输设置",new String[]{"相册分享设置",TopReceiveService.active()?"关闭顶部接收":"开启顶部接收","顶部接收状态","传输帮助"},new Runnable[]{()->shareSettings(false),()->TopReceiveService.toggle(host),()->Toast.makeText(host,TopReceiveService.status(),Toast.LENGTH_LONG).show(),this::help}));
            choose=ui.tile("up","发送文件","≤ 10 GiB",true,98,()->{
                if(!SyncEngine.get(this).state().paired)nav("device");
                else if(!engine.state().busy)action("choose");
            });
            Button browse=ui.tile("monitor","电脑文件","浏览与接收",false,98,this::openComputerFiles);
            browse.setBackground(ui.material(ui.surface,24,.68f,0));
            ui.pair(root,choose,browse);ui.space(root,MagicUi.PANEL_GAP);
            if(shareError!=null){
                LinearLayout error=ui.compactCard(root);
                ui.text(error,shareError,15,false,ui.ink);
                ui.actionRow(error,null,"知道了","",()->{shareError=null;renderedShareCount=-1;show();});
            }
            if(!sharedFiles.isEmpty())showSharedFiles(root,paired);
        }
        task=ui.card(root,false);ui.title(task,"sync","传输状态");title=ui.text(task,"准备就绪",19,true,ui.ink);status=ui.status(task,"正在恢复状态…");progress=ui.progress(task);
        pause=ui.button(task,"暂停传输",false,engine::cancel);
        retryUpload=actionButton(task,"继续发送",false,()->action("upload"));retryDownload=actionButton(task,"继续接收",false,()->action("download"));
        discardBatch=actionButton(task,"取消剩余分享",false,engine::cancelRemainingSharedFiles);
        save=actionButton(task,"另存到手机",true,()->saveReceived(engine.state()));
        if(!computerFiles){
            LinearLayout history=ui.compactCard(root);ui.title(history,"clock","传输记录");
            historyFilters=ui.column();history.addView(historyFilters);
            renderFilters();
            historyRows=ui.column();history.addView(historyRows);
        }
        mount(direction);changed(engine.state());
    }
    private void renderFilters(){
        historyFilters.removeAllViews();
        ui.segments(historyFilters,"筛选传输记录",new String[]{"全部","已接收","已发送"},historyFilter,index->{
            if(index==historyFilter)return;
            historyFilter=index;renderFilters();renderHistory(engine.state().history);host.refreshGlass();
        });
    }

    private void showSharedFiles(LinearLayout root,boolean paired) {
        LinearLayout card=ui.card(root,true);
        ui.title(card,"up","待发送文件");
        ui.text(card,sharedFiles.size()+" 个文件",23,true,ui.ink);
        shareStatus=ui.status(card,"");
        shareSend=ui.button(card,paired?"发送到电脑":"连接电脑",true,this::confirmSharedFiles);
        if(paired&&!autoBinding().equals(SyncEngine.get(this).state().binding))
            ui.button(card,"发送并记住此电脑",false,()->shareSettings(true));
        ui.button(card,"取消",false,()->{clearSharedSelection();show();});
    }

    private void clearSharedSelection(){
        sharedFiles.clear();
        shareShortcutId=null;
        confirmedShareBinding=null;
        tryDirectShare=false;
        if("share".equals(pendingAction))pendingAction=null;
    }

    // Cold launches may still be restoring trust. Never retarget a stale system suggestion.
    private boolean currentTarget(SyncEngine.State receiver){
        if(shareShortcutId==null)return true;
        if(receiver.busy)return false;
        if(ComputerShareTarget.matches(shareShortcutId,receiver.binding))return true;
        clearSharedSelection();
        shareFailed("配对电脑已更改或已解绑，文件未发送。请从原应用重新分享。");
        return false;
    }

    private void confirmSharedFiles() {
        SyncEngine.State receiver=SyncEngine.get(this).state();
        if(sharedFiles.isEmpty()||receiver.busy||!currentTarget(receiver))return;
        if(!receiver.paired){nav("device");return;}
        FileEngine.State transfer=engine.state();
        if(transfer.busy||transfer.canRetryUpload)return;
        confirmedShareBinding=receiver.binding;
        action("share");
    }
    private String autoBinding(){
        return host.getSharedPreferences("share-target",Context.MODE_PRIVATE).getString("automaticBinding","");
    }
    private void shareSettings(boolean send){
        SyncEngine.State receiver=SyncEngine.get(this).state();
        if(send&&(sharedFiles.isEmpty()||!currentTarget(receiver)))return;
        String tip=send?"":"\n\n要把「互联」放到分享首页，可在分享面板打开「更多」或「全部应用」。若支持编辑或置顶，将「互联」移到前面。";
        if(!receiver.paired||receiver.binding.isEmpty()||receiver.busy){
            ui.dialog().setTitle("相册分享").setMessage("请先配对电脑。"+tip).setPositiveButton("关闭",null).show();
            return;
        }
        if(autoBinding().equals(receiver.binding)&&!send){
            ui.dialog().setTitle("相册直发已开启").setMessage(receiver.endpoint+tip)
                .setNegativeButton("关闭",null).setPositiveButton("停用",(d,w)->{
                    host.getSharedPreferences("share-target",Context.MODE_PRIVATE).edit().remove("automaticBinding").apply();
                }).show();
            return;
        }
        ui.dialog().setTitle("允许分享后直接发送？")
            .setMessage("相册或文件管理器将文件分享给「互联」时，已授权的文件会直接发送到这台电脑。更换配对电脑后需要重新允许。\n\n"+receiver.endpoint+tip)
            .setNegativeButton("取消",null).setPositiveButton(send?"允许并发送":"允许",(d,w)->{
                if(!receiver.binding.equals(SyncEngine.get(this).state().binding))return;
                host.getSharedPreferences("share-target",Context.MODE_PRIVATE).edit().putString("automaticBinding",receiver.binding).apply();
                if(send)confirmSharedFiles();
                else{renderedShareCount=-1;show();}
            }).show();
    }
    private void tryAutomaticShare(){
        if(sharedFiles.isEmpty())return;
        SyncEngine.State receiver=SyncEngine.get(this).state();
        if(!currentTarget(receiver)||!tryDirectShare)return;
        FileEngine.State transfer=engine.state();
        if(receiver.message.equals("正在恢复配对和同步记录…")||transfer.message.equals("正在恢复传输状态…"))return;
        tryDirectShare=false;
        if(!receiver.paired||receiver.busy||transfer.busy||transfer.canRetryUpload||receiver.binding.isEmpty()
            ||!receiver.binding.equals(autoBinding())||!SharedFiles.allGranted(host,sharedFiles))return;
        if(Build.VERSION.SDK_INT>=37&&checkSelfPermission("android.permission.ACCESS_LOCAL_NETWORK")!=PackageManager.PERMISSION_GRANTED)return;
        sendShared(receiver.binding,true);
    }

    private void updateShareControls(FileEngine.State transfer) {
        if(choose!=null)choose.setEnabled(!transfer.busy&&transfer.sharedRemaining==0);
        if(shareSend==null)return;
        SyncEngine.State receiver=SyncEngine.get(this).state();
        boolean occupied=transfer.busy||transfer.canRetryUpload;
        shareSend.setEnabled(!receiver.busy&&(!receiver.paired||!occupied));
        if(receiver.busy)shareStatus.setText("正在读取电脑状态");
        else if(!receiver.paired)shareStatus.setText("未配对电脑");
        else if(transfer.busy)shareStatus.setText("当前正在传输");
        else if(transfer.canRetryUpload)shareStatus.setText("请先处理未完成的发送");
        else shareStatus.setText(receiver.endpoint);
    }
    @Override void start(){engine.addListener(this);}
    @Override void stop(){engine.removeListener(this);}
    @Override void save(Bundle out) {
        super.save(out);
        out.putString("action",pendingAction);
        out.putString("exportId",exportId);
        out.putBoolean("computerFiles",computerFiles);
        out.putInt("historyFilter",historyFilter);
        out.putString("shareBinding",confirmedShareBinding);
        out.putString("shareShortcutId",shareShortcutId);
        out.putString("shareError",shareError);
        out.putParcelableArrayList("sharedFiles",new ArrayList<>(sharedFiles));
    }
    @Override public void changed(FileEngine.State s){
        status.setText(s.message.startsWith("选择一个文件")?"暂无传输":s.message.split("\\n")[0]);
        title.setText(s.busy?"正在传输":switch(s.result){
            case READY -> "准备就绪";
            case SENT -> "发送完成";
            case RECEIVED -> "接收完成";
            case SAVED -> "保存完成";
            case INTERRUPTED -> "待处理";
        });
        actions.forEach(b->b.setEnabled(!s.busy));pause.setVisibility(s.busy?View.VISIBLE:View.GONE);
        retryUpload.setVisibility(!s.busy&&s.canRetryUpload?View.VISIBLE:View.GONE);retryDownload.setVisibility(!s.busy&&s.canRetryDownload?View.VISIBLE:View.GONE);save.setVisibility(s.canSaveCurrentTransfer()?View.VISIBLE:View.GONE);
        discardBatch.setVisibility(!s.busy&&s.sharedRemaining>0?View.VISIBLE:View.GONE);
        boolean idle=s.result==FileEngine.Result.READY&&(s.message.equals("就绪")||s.message.startsWith("选择一个文件")
            ||s.message.startsWith("找到 ")||s.message.startsWith("电脑暂未提供"));
        task.setVisibility(!idle||s.busy||s.canRetryUpload||s.canRetryDownload||s.sharedRemaining>0?View.VISIBLE:View.GONE);
        updateShareControls(s);
        progress.setVisibility(s.busy?View.VISIBLE:View.GONE);
        java.util.regex.Matcher m=java.util.regex.Pattern.compile("(\\d+)%").matcher(s.message);
        if(s.busy&&m.find()){progress.setIndeterminate(false);progress.setProgress(Integer.parseInt(m.group(1)));}else progress.setIndeterminate(true);
        if(offers!=null&&!shownOffers.equals(s.offers)){
            shownOffers=s.offers;offers.removeAllViews();try{JSONArray list=new JSONArray(s.offers);if(list.length()==0)ui.text(offers,"暂无文件",14,false,ui.muted);
                for(int i=0;i<list.length();i++){final JSONObject file=list.getJSONObject(i);ui.actionRow(offers,"file",file.getString("name"),size(file.getLong("size"))+" · 接收",()->{if(!engine.state().busy)engine.receive(file);});}
            }catch(Exception e){ui.text(offers,"文件列表无法显示，请重新刷新。",14,false,ui.muted);}
        }
        if(offers!=null)for(int i=0;i<offers.getChildCount();i++)offers.getChildAt(i).setEnabled(!s.busy);
        if(historyRows!=null&&!s.history.equals(shownHistory)){shownHistory=s.history;renderHistory(s.history);}
        host.refreshGlass();
        tryAutomaticShare();
    }
    private void saveReceived(FileEngine.State current){
        if(current.busy||!current.canSave)return;
        exportId=current.receivedId;
        Intent intent=new Intent(Intent.ACTION_CREATE_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE)
            .setType("application/octet-stream").putExtra(Intent.EXTRA_TITLE,current.name);
        startActivityForResult(intent,32);
    }
    private void renderHistory(String raw){
        historyRows.removeAllViews();
        ArrayList<JSONObject> records=new ArrayList<>();
        try{
            JSONArray list=new JSONArray(raw);
            for(int i=0;i<list.length();i++){
                JSONObject row=list.getJSONObject(i);
                if(historyFilter==0||(historyFilter==1?"receive":"send").equals(row.optString("direction")))records.add(row);
            }
        }catch(JSONException ignored){}
        if(records.isEmpty())ui.status(historyRows,"暂无记录");
        for(int i=0;i<Math.min(3,records.size());i++){
            JSONObject row=records.get(i);
            if(i>0)ui.divider(historyRows);
            ui.actionRow(historyRows,"file",row.optString("name"),(row.optString("direction").equals("receive")?"接收 · ":"发送 · ")+historyLabel(row),()->showRecord(row));
        }
        if(!records.isEmpty()){
            ui.divider(historyRows);
            ui.actionRow(historyRows,null,"查看全部记录","",()->{
                LinearLayout all=ui.column();
                all.setPadding(ui.dp(10),ui.dp(4),ui.dp(10),ui.dp(4));
                for(JSONObject row:records){
                    ui.text(all,row.optString("name"),15,true,ui.ink);
                    ui.status(all,historyLabel(row));
                }
                ui.dialog().setTitle("传输记录")
                    .setView(all).setPositiveButton("关闭",null).show();
            });
        }
    }
    private String historyLabel(JSONObject row){
        String summary=size(row.optLong("size"));
        long when=row.optLong("completedAt");
        if(when>0)summary+=" · "+java.text.DateFormat.getDateTimeInstance(java.text.DateFormat.SHORT,java.text.DateFormat.SHORT)
            .format(new Date(when));
        return summary;
    }
    private void showRecord(JSONObject row){
        boolean receive=row.optString("direction").equals("receive");
        GlassDialog detail=ui.dialog().setTitle(row.optString("name"))
            .setMessage((receive?"接收完成":"发送完成")+" · "+historyLabel(row));
        FileEngine.State current=engine.state();
        String id=row.optString("id");
        if(receive&&current.canSave&&!current.busy&&id.equals(current.receivedId)){
            detail.setPositiveButton("另存到手机",(d,w)->{
                FileEngine.State latest=engine.state();
                if(id.equals(latest.receivedId))saveReceived(latest);
            }).setNegativeButton("关闭",null);
        }else detail.setPositiveButton("关闭",null);
        detail.show();
    }
    private static String size(long n){if(n<1024)return n+" B";if(n<1024*1024)return String.format(java.util.Locale.ROOT,"%.1f KiB",n/1024.0);if(n<1024L*1024*1024)return String.format(java.util.Locale.ROOT,"%.1f MiB",n/1048576.0);return String.format(java.util.Locale.ROOT,"%.2f GiB",n/1073741824.0);}
    private void help(){ui.dialog().setTitle("传输帮助").setMessage("接收完成后，请点“另存到手机”选择保存位置。未另存的文件仍在应用缓存中。\n\n中断后使用“继续发送 / 继续接收”。暂停在当前分块结束后生效。\n\n文件逐块校验，完成后再次校验整个文件。锁屏后可能受系统限制，建议测试时保持应用在前台。").setPositiveButton("知道了",null).setNeutralButton("清理缓存",(d,w)->{
        if(engine.state().busy){ui.dialog().setMessage("请先暂停传输，再清理缓存。").setPositiveButton("知道了",null).show();return;}
        ui.dialog().setTitle("清理本应用传输缓存？").setMessage("尚未完成的传输需要重新开始，尚未另存的接收文件也会清除。\n\n手机原文件、电脑原文件和已另存文件不会改变。").setNegativeButton("取消",null).setPositiveButton("清理",(dialog,which)->engine.clearCache()).show();
    }).show();}
    private void action(String name){
        pendingAction=name;if(Build.VERSION.SDK_INT>=37&&checkSelfPermission("android.permission.ACCESS_LOCAL_NETWORK")!=PackageManager.PERMISSION_GRANTED){requestPermissions(new String[]{"android.permission.ACCESS_LOCAL_NETWORK"},30);return;}pendingAction=null;
        switch(name){case "choose":startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*"),31);break;case "share":startSharedSend();break;case "upload":engine.retryUpload();break;case "list":engine.refreshOffers();break;case "download":engine.retryDownload();break;}
    }

    private void startSharedSend() {
        String binding=confirmedShareBinding;
        confirmedShareBinding=null;
        if(binding==null||sharedFiles.isEmpty())return;
        SyncEngine.State receiver=SyncEngine.get(this).state();
        if(!currentTarget(receiver))return;
        if(!receiver.paired||!binding.equals(receiver.binding)){
            Toast.makeText(this,"目标电脑已变化，请重新确认分享",Toast.LENGTH_LONG).show();
            return;
        }
        sendShared(binding,false);
    }
    private void sendShared(String binding,boolean automatic){
        if(engine.sendSharedFiles(sharedFiles,binding,automatic)){
            clearSharedSelection();
            show();
        }else Toast.makeText(this,"请等待当前传输结束后再发送",Toast.LENGTH_LONG).show();
    }
    @Override public void onRequestPermissionsResult(int code,String[] permissions,int[] results){if(code!=30)return;if(results.length>0&&results[0]==PackageManager.PERMISSION_GRANTED&&pendingAction!=null)action(pendingAction);else{pendingAction=null;status.setText("未授予局域网权限，传输未开始。");}}
    @Override void onActivityResult(int request,int result,Intent data){if(result!=Activity.RESULT_OK||data==null||data.getData()==null)return;Uri uri=data.getData();if(request==31)engine.chooseAndSend(uri);else if(request==32)engine.saveTo(uri,exportId);}
}
