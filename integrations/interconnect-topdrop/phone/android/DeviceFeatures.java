package lab.magiccalendar;

import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.Switch;
import android.widget.TextView;
import android.view.View;
import java.util.function.BooleanSupplier;
import java.util.function.IntConsumer;
import java.util.function.Consumer;
import java.util.EnumMap;

final class DeviceFeatures {
    enum Page {
        CAST("cast", "投屏", "cast"),
        INPUT("input", "键鼠共享", "keyboard"),
        NOTICES("notices", "消息通知", "bell"),
        PHONE("phone", "电话", "phone"),
        CLIPBOARD("clipboard", "剪贴板", "copy");

        final String route, title, icon;
        Page(String route, String title, String icon) {
            this.route = route;
            this.title = title;
            this.icon = icon;
        }

        static Page find(String route) {
            for (Page page : values()) if (page.route.equals(route)) return page;
            return null;
        }
    }

    private final MagicUi ui;
    private final SharedPreferences profile;
    private final Runnable enableMirror, startCast, openNotices;
    private final Consumer<Boolean> setControl;
    private final BooleanSupplier pendingControl;
    private final EnumMap<Page,Button> tiles=new EnumMap<>(Page.class);
    private Button mirrorButton, mirrorRefresh, castButton;
    private TextView mirrorStatus, castStatus, controlStatus;
    private Switch mirrorContent, controlSwitch;
    private Button clipToggle,clipSend,clipTake;
    private TextView clipState;
    private PhoneClipboard clip(){return ((HomeActivity)ui.a).clipboardSync;}
    void clipboardUpdate(){
        if(clipState==null)return;
        boolean paired=SyncEngine.get(ui.a).state().paired;
        PhoneClipboard bridge=clip();
        clipState.setText(paired?bridge.status():"请先配对电脑");
        clipToggle.setEnabled(paired);
        clipToggle.setText(bridge.allowed()?"关闭此电脑的同步":"为此电脑开启同步");
        clipSend.setEnabled(bridge.available());
        clipTake.setEnabled(bridge.pending());
    }
    private boolean painting;
    private String mirrorMessage="",castMessage="等待开始";
    private final Consumer<String> onMirror=value->{mirrorMessage=value;update();};
    private final Consumer<String> onCast=value->{castMessage=value;update();};
    private final Runnable onControl=this::update;

    DeviceFeatures(MagicUi ui,Runnable enableMirror,Runnable startCast,Consumer<Boolean> setControl,BooleanSupplier pendingControl,Runnable openNotices) {
        this.ui = ui;
        this.enableMirror=enableMirror;this.startCast=startCast;this.setControl=setControl;this.pendingControl=pendingControl;this.openNotices=openNotices;
        profile = ui.a.getSharedPreferences("cast-profile", Context.MODE_PRIVATE);
    }
    void start(){NoticeMirrorService.listen(onMirror);ScreenPreviewService.listen(onCast);CastAccessibilityService.listen(onControl);}
    void stop(){NoticeMirrorService.unlisten(onMirror);ScreenPreviewService.unlisten(onCast);CastAccessibilityService.unlisten(onControl);}
    void leave(){clipState=null;clipToggle=clipSend=clipTake=null;tiles.clear();mirrorButton=mirrorRefresh=castButton=null;mirrorStatus=castStatus=controlStatus=null;mirrorContent=controlSwitch=null;}
    int castSize(){return profile.getInt("preview-size",960);}
    int castFps(){return profile.getInt("preview-fps-video",ScreenPreviewService.DEFAULT_FPS);}
    void update(){
        SyncEngine.State pair=SyncEngine.get(ui.a).state();
        if(mirrorButton!=null){
            boolean authorized=NoticeMirrorService.authorized(ui.a);
            boolean enabled=authorized&&NoticeMirrorService.enabled(ui.a,pair.binding);
            mirrorButton.setText(!authorized?"授权通知":enabled?"关闭镜像":"开启镜像");
            mirrorButton.setEnabled(!pair.busy&&(!authorized||pair.paired));
            mirrorStatus.setText(!pair.paired?"等待配对":!authorized?"等待系统授权":enabled?
                (mirrorMessage.isEmpty()?"等待手机通知…":mirrorMessage):"镜像未开启");
            mirrorRefresh.setEnabled(enabled);
            painting=true;
            mirrorContent.setEnabled(enabled);
            mirrorContent.setChecked(enabled&&NoticeMirrorService.options(ui.a).getBoolean("content",false));
            painting=false;
        }
        if(castButton!=null){
            boolean active=ScreenPreviewService.active();
            castButton.setText(active?"停止投屏":"开始投屏");
            castButton.setEnabled(active||(pair.paired&&!pair.busy));
            castStatus.setText(pair.paired?castMessage:"等待配对");
        }
        if(controlSwitch!=null){
            boolean pending=pendingControl.getAsBoolean();
            painting=true;
            controlSwitch.setChecked(pair.paired&&(pending||ScreenPreviewService.controlRequested()));
            controlSwitch.setEnabled(pair.paired&&!pair.busy&&!pending);
            painting=false;
            String status=!pair.paired?"等待配对":pending?"等待系统授权":ScreenPreviewService.controlStatus();
            if(!status.contentEquals(controlStatus.getText()))controlStatus.setText(status);
            controlStatus.setVisibility(status.isEmpty()?View.GONE:View.VISIBLE);
        }
        clipboardUpdate();
        if(!tiles.isEmpty()){
            boolean mirror=pair.paired&&NoticeMirrorService.authorized(ui.a)&&NoticeMirrorService.enabled(ui.a,pair.binding);
            for(Page feature:Page.values()){
                String detail=!pair.paired?"需先连接":switch(feature){
                    case CAST -> ScreenPreviewService.active()?"投屏中":"未开始";
                    case INPUT -> ScreenPreviewService.controlRequested()?"共享已开启":CastAccessibilityService.available()?"已授权":"待授权";
                    case CLIPBOARD -> clip().allowed()?"已开启":"未开启";
                    case NOTICES,PHONE -> mirror?"已开启":"未开启";
                };
                if(detail.equals(tiles.get(feature).getTag()))continue;
                ui.setTileLabel(tiles.get(feature),feature.title,detail,false);
                tiles.get(feature).setTag(detail);
            }
        }
    }

    void overview(LinearLayout parent, Consumer<Page> open) {
        for(Page feature:Page.values()){
            Button tile=ui.tile(feature.icon,feature.title,"需先连接",false,74,()->open.accept(feature));
            tiles.put(feature,tile);
        }
        ui.pair(parent,tiles.get(Page.CAST),tiles.get(Page.INPUT));
        ui.space(parent,8);
        ui.pair(parent,tiles.get(Page.NOTICES),tiles.get(Page.PHONE));
        ui.space(parent,8);
        parent.addView(tiles.get(Page.CLIPBOARD),new LinearLayout.LayoutParams(-1,ui.dp(74)));
        update();
    }

    void build(LinearLayout content, Page page, int logTab, IntConsumer selectLog) {
        switch (page) {
            case CLIPBOARD:
                LinearLayout card=ui.card(content,true);
                ui.title(card,"copy","与配对电脑同步纯文本");
                clipState=ui.status(card,"");
                clipToggle=ui.button(card,"为此电脑开启同步",true,()->{
                    SyncEngine.State peer=SyncEngine.get(ui.a).state();
                    if(!peer.paired)return;
                    if(clip().allowed()){clip().select(peer.binding,false);return;}
                    ui.dialog().setTitle("为这台电脑开启剪贴板？")
                        .setMessage(peer.endpoint+"\n双方开启后，同步新复制的纯文本。手机在后台时，可回到这里手动收发最近一分钟的文本。\n\n仅对信任的设备开启。未标记的密码、验证码也可能同步。")
                        .setNegativeButton("取消",null).setPositiveButton("开启",(d,w)->clip().select(peer.binding,true)).show();
                });
                clipSend=ui.button(card,"发送刚复制的文本",false,()->clip().send(true));
                clipTake=ui.button(card,"接收并复制电脑文本",false,()->clip().receive(true));
                clipboardUpdate();
                break;
            case NOTICES:
                LinearLayout mirror = ui.card(content, false);
                ui.title(mirror, "bell", "通知镜像");
                mirrorStatus=ui.status(mirror,"");
                mirrorButton=ui.button(mirror,"授权通知",true,this::mirrorAction);
                mirrorContent=switchControl(mirror,"同时同步标题和摘要",false);
                mirrorContent.setOnCheckedChangeListener((button,checked)->{
                    if(painting)return;
                    SyncEngine.State pair=SyncEngine.get(ui.a).state();
                    if(NoticeMirrorService.enabled(ui.a,pair.binding))NoticeMirrorService.change(ui.a,pair.binding,true,checked);
                });
                mirrorRefresh=ui.actionRow(ui.compactCard(content),"sync","刷新通知","",NoticeMirrorService::refresh);
                update();
                break;
            case PHONE:
                ui.segments(content, "电话提醒", new String[]{"来电", "短信"}, logTab, selectLog);
                emptyList(content, logTab == 0 ? "phone" : "message_square_text",
                    logTab == 0 ? "来电提醒" : "短信提醒", "提醒显示在电脑面板");
                ui.actionRow(ui.compactCard(content),"bell","通知镜像","",openNotices);
                break;
            case INPUT:
                LinearLayout input=ui.card(content,true);
                ui.title(input,"keyboard","电脑控制手机");
                controlSetting(input);
                ui.actionRow(ui.compactCard(content),"settings","无障碍设置","",()->
                    ui.a.startActivity(new Intent(android.provider.Settings.ACTION_ACCESSIBILITY_SETTINGS)));
                update();
                break;
            case CAST:
                LinearLayout preview=ui.card(content,true);
                ui.title(preview,"cast","无线投屏");
                ui.text(preview,"手机屏幕",22,true,ui.ink);
                castStatus=ui.status(preview,castMessage);
                castButton=ui.button(preview,"开始投屏",true,()->toggleCast(startCast));
                LinearLayout settings = ui.card(content, false);
                castSettings(settings);
                controlSetting(ui.compactCard(content));
                update();
                break;
        }
    }
    private void mirrorAction(){
        if(!NoticeMirrorService.authorized(ui.a)){
            ui.a.startActivity(new Intent(android.provider.Settings.ACTION_NOTIFICATION_LISTENER_SETTINGS));
            return;
        }
        SyncEngine.State pair=SyncEngine.get(ui.a).state();
        if(NoticeMirrorService.enabled(ui.a,pair.binding)){
            NoticeMirrorService.change(ui.a,pair.binding,false,false);
        }else if(pair.paired&&!pair.binding.isEmpty()){
            ui.dialog().setTitle("开启通知镜像？")
                .setMessage("当前通知会同步到这台配对电脑。默认同步应用名、通知类型和时间。")
                .setNegativeButton("取消",null).setPositiveButton("开启",(d,w)->enableMirror.run()).show();
        }
        update();
    }

    private void emptyList(LinearLayout content, String icon, String title, String status) {
        LinearLayout list = ui.card(content, false);
        ui.title(list, icon, title);
        ui.status(list, status);
    }

    private void toggleCast(Runnable start) {
        if(ScreenPreviewService.active())ui.a.startService(new Intent(ui.a,ScreenPreviewService.class).setAction(ScreenPreviewService.STOP));
        else start.run();
    }

    private void castSettings(LinearLayout settings) {
        settings.removeAllViews();
        ui.title(settings, "sliders_horizontal", "投屏设置");
        castOption(settings, "monitor", "最大分辨率（长边）", "preview-size", " px", 960, new int[]{720,960,1280});
        ui.divider(settings);
        castOption(settings, "clock", "帧率", "preview-fps-video", " fps", ScreenPreviewService.DEFAULT_FPS, new int[]{30,60,120});
        ((HomeActivity)ui.a).refreshGlass();
    }

    private void controlSetting(LinearLayout content) {
        controlSwitch=switchControl(content,"键鼠共享",false);
        controlSwitch.setOnCheckedChangeListener((button,enabled)->{if(!painting)setControl.accept(enabled);});
        controlStatus=ui.status(content,"");
    }

    private void castOption(LinearLayout settings, String icon, String title, String key, String suffix, int fallback, int[] values) {
        int current = profile.getInt(key, fallback);
        ui.actionRow(settings, icon, title, current + suffix, () -> {
            GlassDialog options = ui.dialog().setTitle(title);
            for (int value : values) {
                options.item((current == value ? "✓  " : "") + value + suffix, (d, w) -> {
                    profile.edit().putInt(key, value).apply();
                    castSettings(settings);
                }, value);
            }
            options.show();
        });
    }

    private Switch switchControl(LinearLayout parent, String title, boolean checked) {
        Switch button = ui.toggle();
        button.setText(title);
        button.setTextSize(15);
        button.setTextColor(ui.ink);
        button.setMinHeight(ui.dp(48));
        button.setPaddingRelative(ui.dp(4), ui.dp(8), ui.dp(4), ui.dp(8));
        button.setChecked(checked);
        parent.addView(button, new LinearLayout.LayoutParams(-1, -2));
        return button;
    }
}
