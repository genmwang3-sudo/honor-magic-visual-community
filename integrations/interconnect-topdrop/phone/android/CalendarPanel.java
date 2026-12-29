package lab.magiccalendar;

import android.Manifest;
import android.app.*;
import android.content.*;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.*;
import android.provider.Settings;
import android.view.*;
import android.widget.*;
import org.json.*;
import java.nio.charset.StandardCharsets;
import java.util.*;

final class CalendarPanel extends PageController implements SyncEngine.Listener {
    private SyncEngine engine;private LinearLayout content,calendarList;
    private TextView status,pairInfo,receipt,preview,selection;
    private ProgressBar progress;private Button primary,retry,copyPair,unpair;
    private TextView hostLabel,pairBadge,eventCount;
    private WeekPanel week;
    private final DeviceFeatures features;
    void clipboardUpdated(){if(features!=null)features.clipboardUpdate();}
    private final DirectNetwork direct;
    private LinearLayout directDetails;
    private Button directAction;
    private TextView directStatus;
    private final java.util.function.Consumer<DirectNetwork.State> directChanged=this::updateDirect;
    private int phoneLog;
    private String captureBinding, controlPermissionBinding;
    private boolean captureControl, permissionDuringCast;
    private final List<Button> actions=new ArrayList<>();
    private final Map<String,Switch> choices=new LinkedHashMap<>();
    private Set<String> selectedIds=new HashSet<>();
    private String page="home",calendarReturn="home",pendingAction,pairText,renderedCalendars="";
    private boolean rendering;
    CalendarPanel(HomeActivity host,int index,Bundle saved){
        super(host,index);engine=SyncEngine.get(this);ui=new MagicUi(host);
        features=index==HomeActivity.HUB?new DeviceFeatures(ui,()->action("mirror"),()->action("cast"),this::setCastControl,
            ()->controlPermissionBinding!=null||captureControl||"cast-control".equals(pendingAction),()->show("notices")):null;
        direct=index==HomeActivity.DEVICES?DirectNetwork.get(host):null;
        page=index==HomeActivity.DEVICES?"device":"home";
        if(saved!=null){
            page=saved.getString("page",page);
            calendarReturn="week".equals(saved.getString("calendarReturn"))?"week":"home";
            phoneLog=saved.getInt("phoneLog")==1?1:0;
            pendingAction=saved.getString("action");
            pairText=saved.getString("pairText");
            captureBinding=saved.getString("castBinding");
            captureControl=saved.getBoolean("castControl");
            controlPermissionBinding=saved.getString("controlPermissionBinding");
            permissionDuringCast=saved.getBoolean("permissionDuringCast");
        }
        if(index==HomeActivity.DEVICES){
            if(!page.equals("device")&&!page.equals("direct"))page="device";
        }else if(!Arrays.asList("home","calendars","preview","week").contains(page)&&DeviceFeatures.Page.find(page)==null)page="home";
        show(page);restoreScroll(saved);
    }

    private void show(String next){
        if(next.equals("device")&&index!=HomeActivity.DEVICES){host.navigate("device");return;}
        if(next.equals("home")&&index==HomeActivity.DEVICES){host.navigate("home");return;}
        int direction=next.equals(page)?0:next.equals(parentPage())?-1:1;
        show(next,direction);
    }
    void open(String destination){if(!page.equals(destination))show(destination);}
    private void show(String next,int direction){
        if(week!=null){week.stop();week=null;}
        if(features!=null)features.leave();
        directDetails=null;directAction=null;directStatus=null;
        page=next;actions.clear();choices.clear();renderedCalendars="";status=pairInfo=receipt=preview=selection=hostLabel=pairBadge=eventCount=null;primary=retry=copyPair=unpair=null;progress=null;calendarList=null;
        DeviceFeatures.Page feature=DeviceFeatures.Page.find(page);
        String title;
        switch(page){
            case "device":title="设备";break;
            case "direct":title="Wi‑Fi 直连";break;
            case "calendars":title="同步哪些日历";break;
            case "preview":title="快照与重试";break;
            case "week":title="周视图";break;
            default:title=feature==null?MagicUi.appName(host):feature.title;
        }
        String parent=parentPage();
        content=ui.screen(title,parent==null?null:()->show(parent));
        switch(page){
            case "device":device();break;
            case "direct":directNetwork();break;
            case "calendars":calendars();break;
            case "preview":previewPage();break;
            case "week":
                week=new WeekPanel(host,ui,engine,content,()->action("week"),()->manageCalendars("week"));
                break;
            default:
                if(feature==null)home();
                else features.build(content,feature,phoneLog,selected->{
                    if(selected==phoneLog)return;
                    int slide=selected>phoneLog?1:-1;
                    phoneLog=selected;
                    show(feature.route,slide);
                });
        }
        mount(direction);changed(engine.state());
    }
    private String parentPage(){
        if(page.equals("home")||page.equals("device"))return null;
        if(page.equals("calendars"))return calendarReturn;
        return index==HomeActivity.DEVICES?"device":"home";
    }
    private void manageCalendars(String returnPage){
        calendarReturn=returnPage;
        show("calendars");
    }
    private Button actionButton(LinearLayout p,String text,boolean main,Runnable run){Button b=ui.button(p,text,main,()->{if(!engine.state().busy)run.run();});actions.add(b);return b;}
    private void home(){
        ui.headerAction("edit","快捷操作",()->ui.sheet("快捷操作",new String[]{"管理日历","周视图","快照与重试","连接电脑"},new Runnable[]{()->manageCalendars("home"),()->show("week"),()->show("preview"),()->show("device")}));
        LinearLayout connection=ui.compactCard(content);
        LinearLayout center=new SurfaceLayout(this);center.setGravity(Gravity.CENTER_VERTICAL);
        LinearLayout device=ui.column();
        hostLabel=ui.text(device,"连接电脑",17,true,ui.ink);hostLabel.setMaxLines(1);hostLabel.setEllipsize(android.text.TextUtils.TruncateAt.END);
        hostLabel.setCompoundDrawablesRelativeWithIntrinsicBounds(ui.icon("monitor",ui.muted,18),null,null,null);
        hostLabel.setCompoundDrawablePadding(ui.dp(7));
        pairBadge=ui.text(null,"未配对 · 连接电脑",13,false,ui.muted);
        pairBadge.setCompoundDrawablesRelativeWithIntrinsicBounds(null,null,ui.icon("chevron_right",ui.muted,13),null);
        pairBadge.setCompoundDrawablePadding(ui.dp(4));
        device.addView(pairBadge,new LinearLayout.LayoutParams(-2,-2));
        ui.click(device,()->host.navigate("device"));device.setFocusable(true);
        center.addView(device,new LinearLayout.LayoutParams(0,-2,1));
        primary=ui.roundAction("连接电脑",()->{SyncEngine.State st=engine.state();if(st.busy)return;if(!st.paired)show("device");else if(selectedIds.isEmpty())manageCalendars("home");else action("sync");});
        actions.add(primary);LinearLayout.LayoutParams circle=new LinearLayout.LayoutParams(ui.dp(52),ui.dp(52));circle.setMarginStart(ui.dp(10));center.addView(primary,circle);connection.addView(center);
        status=ui.status(connection,"");progress=ui.progress(connection);
        LinearLayout capabilities=ui.card(content,false);ui.title(capabilities,"grid","互联功能");
        features.overview(capabilities,item->show(item.route));
        LinearLayout metrics=ui.card(content,false);ui.title(metrics,"calendar","日程同步");
        receipt=ui.status(metrics,"");
        LinearLayout source=ui.inset(),count=ui.inset();ui.text(source,"日历来源",14,false,ui.muted);selection=ui.text(source,"0",32,true,ui.ink);ui.text(count,"已同步",14,false,ui.muted);eventCount=ui.text(count,"—",32,true,ui.ink);
        ui.click(source,()->manageCalendars("home"));source.setFocusable(true);
        ui.click(count,()->show("week"));count.setFocusable(true);
        ui.pair(metrics,source,count);ui.space(metrics,8);
        ui.actionRow(metrics,"calendar_days","周视图","",()->show("week"));
        ui.divider(metrics);
        ui.actionRow(metrics,"calendar","管理日历","",()->manageCalendars("home"));
        ui.divider(metrics);
        ui.actionRow(metrics,"clock","快照与重试","",()->show("preview"));
    }
    private void calendars(){
        LinearLayout info=ui.card(content,true);selection=ui.text(info,"日历来源",22,true,ui.ink);
        actionButton(info,"刷新日历",false,()->action("list"));status=ui.status(info,"");
        LinearLayout list=ui.card(content,false);calendarList=ui.column();list.addView(calendarList);
        ui.button(content,"完成选择",true,()->show(calendarReturn));
    }
    private void previewPage(){
        LinearLayout c=ui.card(content,true);ui.text(c,"快照",22,true,ui.ink);
        actionButton(c,"读取预览",false,()->action("preview"));retry=actionButton(c,"发送 / 重试",true,()->action("retry"));progress=ui.progress(c);status=ui.status(c,"");
        LinearLayout data=ui.card(content,false);preview=ui.text(data,"暂无快照",15,false,ui.ink);preview.setTextIsSelectable(true);
    }
    private void device(){
        LinearLayout c=ui.card(content,true);ui.title(c,"monitor","电脑连接");
        LinearLayout address=new LinearLayout(this);address.setGravity(Gravity.CENTER_VERTICAL);
        pairInfo=ui.text(null,"未配对",19,true,ui.ink);
        pairInfo.setMaxLines(2);pairInfo.setEllipsize(android.text.TextUtils.TruncateAt.END);
        address.addView(pairInfo,new LinearLayout.LayoutParams(0,-2,1));
        copyPair=ui.button(null,"复制",false,this::copyPairAddress);address.addView(copyPair,new LinearLayout.LayoutParams(-2,-2));
        c.addView(address,new LinearLayout.LayoutParams(-1,-2));
        status=ui.status(c,"");
        ui.pair(c,actionButton(null,"扫描配对码",true,()->action("scan")),actionButton(null,"手动配对",false,this::pastePair));
        LinearLayout settings=ui.compactCard(content);ui.title(settings,"sliders_horizontal","连接与存储");
        ui.actionRow(settings,"link","连接方式","Wi-Fi / 热点",()->ui.dialog().setTitle("连接电脑")
            .setMessage("手机与电脑连接同一 Wi-Fi，也可以由手机提供热点。打开电脑接收器的配对页面，在手机上扫码。热点地址变化后请重新扫码。")
            .setPositiveButton("关闭",null).show());
        ui.divider(settings);
        ui.actionRow(settings,"wifi","Wi‑Fi 直连","",()->show("direct"));
        ui.divider(settings);
        ui.actionRow(settings,"folder_open","接收位置","",()->ui.dialog().setTitle("接收位置")
            .setMessage("电脑接收的文件默认放入系统的“下载”。手机接收完成后，点“另存到手机”选择位置。")
            .setPositiveButton("关闭",null).show());
        LinearLayout system=ui.compactCard(content);ui.title(system,"device","系统与关于");
        ui.actionRow(system,null,"系统权限","",()->startActivity(new Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS,Uri.parse("package:"+getPackageName()))));
        ui.divider(system);
        ui.actionRow(system,null,"版本与开源说明",MagicUi.version(host),this::about);
        unpair=ui.actionRow(ui.compactCard(content),null,"清除本机配对","",()->{
            if(engine.state().busy||!engine.state().paired)return;
            ui.dialog().setTitle("清除手机上的配对？").setMessage("手机会停止使用当前电脑凭据。已同步的日程保留在电脑上。")
                .setNegativeButton("取消",null).setPositiveButton("清除",(d,w)->engine.forgetPair()).show();
        });
    }
    private void copyPairAddress(){
        SyncEngine.State receiver=engine.state();
        if(!receiver.paired)return;
        getSystemService(ClipboardManager.class).setPrimaryClip(ClipData.newPlainText("电脑地址",receiver.endpoint.replace("https://","")));
        if(Build.VERSION.SDK_INT<33)Toast.makeText(host,"已复制电脑地址",Toast.LENGTH_SHORT).show();
    }
    private void directNetwork(){
        LinearLayout card=ui.card(content,true);
        ui.title(card,"wifi","手机直连网络");
        directStatus=ui.status(card,"");
        directDetails=ui.column();
        card.addView(directDetails);
        directAction=ui.button(card,"创建直连",true,()->{
            DirectNetwork.State current=direct.state();
            if(current.active){
                if(FileEngine.get(host).state().busy)return;
                direct.stop();
            }else action("direct");
        });
        direct.refresh();
        updateDirect(direct.state());
    }
    private void updateDirect(DirectNetwork.State state){
        if(directDetails==null)return;
        directStatus.setText(state.status);
        directAction.setText(state.active?"关闭直连":"创建直连");
        directAction.setEnabled(!state.busy&&state.supported);
        directDetails.removeAllViews();
        if(state.active){
            ui.text(directDetails,state.ssid,18,true,ui.ink).setTextIsSelectable(true);
            if(!state.password.isEmpty())ui.text(directDetails,"密码  "+state.password,15,false,ui.ink).setTextIsSelectable(true);
            if(state.frequency>0)ui.text(directDetails,"频率  "+state.frequency+" MHz",14,false,ui.muted);
            ui.actionRow(directDetails,"link","连接步骤","",()->ui.dialog().setTitle("连接直连网络")
                .setMessage("在电脑的 Wi‑Fi 列表选择上面的网络，输入密码。连接后启动电脑接收端，再用手机扫描电脑面板的配对码。")
                .setPositiveButton("关闭",null).show());
        }
        host.refreshGlass();
    }
    private void pastePair(){
        EditText input=new EditText(this);input.setTextColor(ui.ink);input.setHintTextColor(ui.muted);input.setHint("粘贴电脑配对页面中的完整信息");input.setMaxLines(6);input.setPadding(ui.dp(20),ui.dp(16),ui.dp(20),ui.dp(16));input.setImportantForAutofill(View.IMPORTANT_FOR_AUTOFILL_NO);
        ui.dialog().setTitle("配对电脑").setView(input).setNegativeButton("取消",null).setPositiveButton("连接",(d,w)->{pairText=input.getText().toString();action("pair");}).show();
    }
    @Override void start(){engine.addListener(this);if(features!=null)features.start();if(direct!=null){direct.listen(directChanged);if("direct".equals(page))direct.refresh();}}
    @Override void stop(){engine.removeListener(this);if(week!=null)week.stop();if(features!=null)features.stop();if(direct!=null)direct.unlisten(directChanged);}
    @Override void resume(){if(features!=null)features.update();}
    @Override void save(Bundle saved){super.save(saved);saved.putString("page",page);saved.putString("calendarReturn",calendarReturn);saved.putInt("phoneLog",phoneLog);saved.putString("action",pendingAction);saved.putString("pairText",pairText);saved.putString("castBinding",captureBinding);saved.putBoolean("castControl",captureControl);
        saved.putString("controlPermissionBinding",controlPermissionBinding);saved.putBoolean("permissionDuringCast",permissionDuringCast);}
    @Override boolean back(){String parent=parentPage();if(parent==null)return false;show(parent);return true;}
    @Override public void changed(SyncEngine.State s){
        rendering=true;try{
            selectedIds=new HashSet<>(s.selected);
            if(features!=null)features.update();
            if(week!=null)week.bind(s.selected);
            if(calendarList!=null&&!s.calendars.equals(renderedCalendars)){
                choices.clear();calendarList.removeAllViews();JSONArray list=new JSONArray(s.calendars);
                if(list.length()==0)ui.text(calendarList,"暂无日历",15,false,ui.muted);
                for(int i=0;i<list.length();i++){
                    JSONObject c=list.getJSONObject(i);String id=c.getString("id");boolean visible=c.getBoolean("visible");
                    Switch box=ui.toggle();box.setText(c.getString("displayName")+(visible?"":"（系统已隐藏）"));box.setTextColor(ui.ink);box.setTextSize(16);box.setMinHeight(ui.dp(56));box.setPadding(ui.dp(4),ui.dp(10),ui.dp(4),ui.dp(10));box.setTag(visible);
                    box.setOnCheckedChangeListener((b,checked)->{if(!rendering){if(checked)selectedIds.add(id);else selectedIds.remove(id);engine.saveSelection(selectedIds);updateSelection();}});
                    calendarList.addView(box);choices.put(id,box);
                }renderedCalendars=s.calendars;
            }
            choices.forEach((id,box)->{boolean visible=Boolean.TRUE.equals(box.getTag());box.setChecked(visible&&s.selected.contains(id));box.setEnabled(!s.busy&&visible);box.setAlpha(visible?1f:.5f);});
            actions.forEach(b->b.setEnabled(!s.busy));
            if(retry!=null)retry.setEnabled(!s.busy&&s.retryAvailable&&s.paired);
            if(primary!=null)primary.setText(s.busy?"正在处理…":!s.paired?"连接电脑":selectedIds.isEmpty()?"选择同步日历":"一键同步");
            if(pairBadge!=null)pairBadge.setText(s.paired?"已配对 · 管理设备":"未配对 · 连接电脑");
            if(hostLabel!=null)hostLabel.setText(s.paired?s.endpoint.replace("https://","").replaceAll(":\\d+$",""):"连接电脑");
            if(eventCount!=null){java.util.regex.Matcher count=java.util.regex.Pattern.compile("· (\\d+) 条").matcher(s.lastSuccess);eventCount.setText(count.find()?count.group(1):"—");}
            if(primary!=null){primary.setContentDescription(primary.getText());primary.setAlpha(s.busy?.55f:1f);}
            if(pairInfo!=null)pairInfo.setText(s.paired?s.endpoint.replace("https://",""):"未配对");
            if(copyPair!=null)copyPair.setVisibility(s.paired?View.VISIBLE:View.GONE);
            if(unpair!=null)unpair.setEnabled(s.paired&&!s.busy);
            if(status!=null){
                String summary=compactStatus(s);
                status.setText(summary);
                status.setVisibility(hostLabel!=null&&!s.busy&&(summary.equals("已配对")||summary.equals("未配对"))?View.GONE:View.VISIBLE);
                ui.click(status,()->ui.dialog().setTitle("状态详情").setMessage(s.message).setPositiveButton("关闭",null).show());
            }
            if(receipt!=null){
                boolean available=!s.lastSuccess.isEmpty()&&!s.lastSuccess.contains("尚无");
                receipt.setVisibility(available?View.VISIBLE:View.GONE);
                if(available)receipt.setText(s.lastSuccess.split("\\n")[0].replace("最近成功：","最近同步 · "));
            }
            if(preview!=null)preview.setText(s.preview.startsWith("暂无")||s.preview.equals("尚无快照")?"暂无快照":s.preview);if(progress!=null)progress.setVisibility(s.busy?View.VISIBLE:View.GONE);updateSelection();
        }catch(Exception e){if(status!=null)status.setText("日历列表无法显示，请刷新。");}finally{rendering=false;host.refreshGlass();}
    }
    private String compactStatus(SyncEngine.State s){
        if(s.busy)return s.message;
        if(s.message.startsWith("请先扫描")||s.message.startsWith("配对与日历")||s.message.startsWith("配对完成")||s.message.startsWith("已配对电脑"))return s.paired?"已配对":"未配对";
        if(s.message.startsWith("请选择要同步"))return "选择已保存";
        return s.message.split("[。\\n]")[0];
    }
    private void updateSelection(){if(selection!=null){selection.setText(page.equals("home")?String.valueOf(selectedIds.size()):selectedIds.isEmpty()?"尚未选择日历":"已选择 "+selectedIds.size()+" 个日历");selection.setContentDescription("已选择 "+selectedIds.size()+" 个日历");}}
    private void action(String name){
        pendingAction=name;List<String> missing=new ArrayList<>();
        boolean calendar=Arrays.asList("sync","list","preview","retry","week").contains(name),network=Arrays.asList("sync","retry","pair","cast","cast-control","mirror").contains(name);
        if(calendar&&checkSelfPermission(Manifest.permission.READ_CALENDAR)!=PackageManager.PERMISSION_GRANTED)missing.add(Manifest.permission.READ_CALENDAR);
        if(network&&Build.VERSION.SDK_INT>=37&&checkSelfPermission("android.permission.ACCESS_LOCAL_NETWORK")!=PackageManager.PERMISSION_GRANTED)missing.add("android.permission.ACCESS_LOCAL_NETWORK");
        if(name.equals("scan")&&checkSelfPermission(Manifest.permission.CAMERA)!=PackageManager.PERMISSION_GRANTED)missing.add(Manifest.permission.CAMERA);
        if(name.equals("direct")){
            if(Build.VERSION.SDK_INT>=33){
                if(checkSelfPermission(Manifest.permission.NEARBY_WIFI_DEVICES)!=PackageManager.PERMISSION_GRANTED)missing.add(Manifest.permission.NEARBY_WIFI_DEVICES);
            }else if(checkSelfPermission(Manifest.permission.ACCESS_FINE_LOCATION)!=PackageManager.PERMISSION_GRANTED){
                missing.add(Manifest.permission.ACCESS_COARSE_LOCATION);missing.add(Manifest.permission.ACCESS_FINE_LOCATION);
            }
        }
        if(!missing.isEmpty()){requestPermissions(missing.toArray(new String[0]),20);if(features!=null)features.update();return;}pendingAction=null;
        switch(name){case "sync":engine.sync(selectedIds);break;case "list":engine.listCalendars();break;case "preview":engine.preview(selectedIds);break;case "retry":engine.retry(selectedIds);break;case "week":if(week!=null)week.reload();break;case "scan":startActivityForResult(new Intent(this,ScanActivity.class),11);break;case "pair":engine.pair(pairText);pairText=null;break;case "direct":if(direct!=null&&"direct".equals(page))direct.create();break;
            case "mirror":
                if("notices".equals(page)&&NoticeMirrorService.authorized(host))NoticeMirrorService.change(host,engine.state().binding,true,false);
                break;
            case "cast":requestCast(false);break;
            case "cast-control":requestCast(true);break;
        }
    }
    @Override public void onRequestPermissionsResult(int code,String[] permissions,int[] results){
        if(code!=20)return;boolean granted=results.length>0;for(int r:results)granted&=r==PackageManager.PERMISSION_GRANTED;
        if(!granted){pendingAction=null;if(features!=null)features.update();if(week!=null)week.reload();if(directStatus!=null)directStatus.setText("请允许附近设备权限后再开启直连");if(status!=null)status.setText("权限未授予，操作尚未执行。可到“设备 → 系统权限”中开启。");return;}if(pendingAction!=null)action(pendingAction);
    }
    @Override void onActivityResult(int request,int result,Intent data){
        if(request==13){
            String binding=controlPermissionBinding;controlPermissionBinding=null;
            boolean duringCast=permissionDuringCast;permissionDuringCast=false;
            if(binding!=null&&binding.equals(engine.state().binding)){
                boolean allowed=CastAccessibilityService.enabled(host);
                if(duringCast&&!allowed)ScreenPreviewService.setControl(false);
                if(!duringCast&&allowed)action("cast-control");
            }
            if(features!=null)features.update();
            return;
        }
        if(request==12){
            String binding=captureBinding;captureBinding=null;
            boolean control=captureControl;captureControl=false;
            if(features!=null&&result==Activity.RESULT_OK&&data!=null&&binding!=null&&binding.equals(engine.state().binding)){
                Intent service=new Intent(this,ScreenPreviewService.class).putExtra("binding",binding)
                    .putExtra("result",result).putExtra("consent",data).putExtra("size",features.castSize()).putExtra("fps",features.castFps())
                    .putExtra("control",control);
                try{host.startForegroundService(service);}
                catch(RuntimeException unavailable){Toast.makeText(host,"系统暂不允许启动投屏",Toast.LENGTH_SHORT).show();}
            }
            if(features!=null)features.update();
            return;
        }
        if(request==11&&result==Activity.RESULT_OK&&data!=null){pairText=data.getStringExtra("pair");action("pair");}
        else if(request==11&&data!=null&&data.hasExtra("error")&&status!=null)status.setText(data.getStringExtra("error"));
    }
    void remoteFeature(String feature){
        String route=feature.equals("screen-cast")?"cast":feature.equals("km-share")?"input":"notices";
        host.navigate(route);
        if(feature.equals("screen-cast"))action("cast");
        else if(feature.equals("km-share"))setCastControl(true);
        else if(NoticeMirrorService.authorized(host))action("mirror");
        else host.startActivity(new Intent(Settings.ACTION_NOTIFICATION_LISTENER_SETTINGS));
    }
    private void setCastControl(boolean enabled){
        if(!enabled){
            ScreenPreviewService.setControl(false);
            features.update();
            return;
        }
        SyncEngine.State pair=engine.state();
        if(!pair.paired||pair.binding.isEmpty()||pair.busy){features.update();return;}
        boolean active=ScreenPreviewService.active();
        if(active)ScreenPreviewService.setControl(true);
        if(CastAccessibilityService.enabled(host)){
            if(!active)action("cast-control");
            return;
        }
        controlPermissionBinding=pair.binding;
        permissionDuringCast=active;
        features.update();
        try{
            startActivityForResult(CastAccessibilityService.settingsIntent(host),13);
        }catch(ActivityNotFoundException|SecurityException unavailable){
            try{startActivityForResult(new Intent(Settings.ACTION_ACCESSIBILITY_SETTINGS),13);}
            catch(ActivityNotFoundException|SecurityException noSettings){
                host.resultOwner=-1;
                controlPermissionBinding=null;permissionDuringCast=false;
                ScreenPreviewService.setControl(false);
                features.update();
                Toast.makeText(host,"无法打开无障碍设置",Toast.LENGTH_SHORT).show();
            }
        }
    }
    private void requestCast(boolean control){
        SyncEngine.State active=engine.state();
        if(!("cast".equals(page)||control&&"input".equals(page))||active.binding.isEmpty()||active.busy
            ||ScreenPreviewService.active()||captureBinding!=null)return;
        android.media.projection.MediaProjectionManager manager=getSystemService(android.media.projection.MediaProjectionManager.class);
        if(manager==null)return;
        captureBinding=active.binding;
        captureControl=control;
        features.update();
        Intent consent=control&&Build.VERSION.SDK_INT>=34
            ?manager.createScreenCaptureIntent(android.media.projection.MediaProjectionConfig.createConfigForDefaultDisplay())
            :manager.createScreenCaptureIntent();
        try{startActivityForResult(consent,12);}
        catch(ActivityNotFoundException|SecurityException unavailable){
            host.resultOwner=-1;captureBinding=null;captureControl=false;
            features.update();
            Toast.makeText(host,"无法打开屏幕共享授权",Toast.LENGTH_SHORT).show();
        }
    }
    private void about(){
        ui.dialog().setTitle(MagicUi.appName(host)+" · "+MagicUi.version(host)).setMessage("搭配 Magic 视界社区版使用\n"+Build.MANUFACTURER+" "+Build.MODEL+" · Android API "+Build.VERSION.SDK_INT+"\n\n高帧率投屏使用 0.4.8 电脑接收端。").setPositiveButton("知道了",null).setNeutralButton("开源许可证",(d,w)->licenses()).show();
    }
    private void licenses(){
        ui.dialog().setTitle("开源许可证")
            .item("ZXing · Apache-2.0",(d,w)->showLicense("ZXing core 3.5.4","ZXING-LICENSE.txt"),0)
            .item("Lucide · ISC / MIT",(d,w)->showLicense("Lucide","LUCIDE-LICENSE.txt"),1)
            .item("Backdrop · Apache-2.0",(d,w)->showLicense("Backdrop","BACKDROP-LICENSE.txt"),2)
            .item("玻璃效果来源与修改",(d,w)->showLicense("Backdrop 适配说明","BACKDROP-NOTICE.txt"),3)
            .setPositiveButton("关闭",null).show();
    }
    private void showLicense(String title,String path){
        try(java.io.InputStream in=getAssets().open(path)){
            java.io.ByteArrayOutputStream out=new java.io.ByteArrayOutputStream();
            byte[] buffer=new byte[4096];int n;
            while((n=in.read(buffer))!=-1)out.write(buffer,0,n);
            ui.dialog().setTitle(title).setMessage(new String(out.toByteArray(),StandardCharsets.UTF_8)).setPositiveButton("关闭",null).show();
        }catch(java.io.IOException e){
            Toast.makeText(host,"开源说明读取失败",Toast.LENGTH_SHORT).show();
        }
    }
}
