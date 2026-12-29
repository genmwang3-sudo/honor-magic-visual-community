package lab.magiccalendar;

import android.content.Context;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.net.wifi.p2p.WifiP2pConfig;
import android.net.wifi.p2p.WifiP2pGroup;
import android.net.wifi.p2p.WifiP2pManager;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import java.security.SecureRandom;
import java.util.HashSet;
import java.util.Set;
import java.util.function.Consumer;

/** The phone hosts an Android Wi-Fi Direct group. The PC joins it using its normal Wi-Fi menu. */
final class DirectNetwork {
    static final class State {
        final boolean busy, active, supported;
        final String status, ssid, password;
        final int frequency;
        State(boolean busy, boolean active, boolean supported, String status, String ssid, String password, int frequency) {
            this.busy=busy;
            this.active=active;
            this.supported=supported;
            this.status=status;
            this.ssid=ssid;
            this.password=password;
            this.frequency=frequency;
        }
    }

    private static DirectNetwork instance;
    static synchronized DirectNetwork get(Context context) {
        if(instance==null)instance=new DirectNetwork(context.getApplicationContext());
        return instance;
    }

    private final Context context;
    private final Handler main = new Handler(Looper.getMainLooper());
    private final Set<Consumer<State>> listeners = new HashSet<>();
    private final SecureRandom random = new SecureRandom();
    private final WifiP2pManager manager;
    private final boolean supported;
    private final SharedPreferences saved;
    private WifiP2pManager.Channel channel;
    private State state;
    private String networkName;
    private long generation;

    private DirectNetwork(Context context) {
        this.context=context;
        manager=context.getSystemService(WifiP2pManager.class);
        saved=context.getSharedPreferences("direct-network",Context.MODE_PRIVATE);
        networkName=saved.getString("name",null);
        supported=Build.VERSION.SDK_INT>=29 && manager!=null &&
            context.getPackageManager().hasSystemFeature(PackageManager.FEATURE_WIFI_DIRECT);
        idle(supported?"直连未开启":"此设备不支持创建直连网络");
    }

    void listen(Consumer<State> listener) { listeners.add(listener); listener.accept(state); }
    void unlisten(Consumer<State> listener) { listeners.remove(listener); }
    State state() { return state; }
    private void publish(State value) {
        state=value;
        for(Consumer<State> listener:new HashSet<>(listeners))listener.accept(value);
    }
    private void idle(String status) { publish(new State(false,false,supported,status,"","",0)); }
    private boolean owned(WifiP2pGroup group) {
        return group!=null && group.isGroupOwner() && group.getNetworkName().equals(networkName);
    }
    private boolean channelReady() {
        if(channel==null)channel=manager.initialize(context,Looper.getMainLooper(),()->{
            channel=null;generation++;idle("直连连接已关闭");
        });
        return channel!=null;
    }
    private void guard(long requested, Runnable action) {
        if(requested!=generation)return;
        try { action.run(); }
        catch(SecurityException denied) { idle("请允许互联使用附近设备"); }
        catch(RuntimeException unavailable) { idle("无法使用 Wi‑Fi Direct，请检查手机 Wi‑Fi"); }
    }
    void create() {
        if(!supported||state.busy||state.active)return;
        long requested=++generation;
        publish(new State(true,false,true,"正在创建直连网络…","","",0));
        main.postDelayed(()->{
            if(requested==generation&&state.busy){generation++;idle("系统未响应，请检查 Wi‑Fi 后重试");}
        },12000);
        guard(requested,()->{
            if(!channelReady()){idle("无法初始化 Wi‑Fi Direct");return;}
            manager.requestGroupInfo(channel,group->guard(requested,()->{
                if(owned(group)){showGroup(group);return;}
                if(group!=null){idle("手机已有 Wi‑Fi Direct 连接，请先在原应用退出");return;}
                networkName="DIRECT-MV-Interconnect-"+String.format(java.util.Locale.ROOT,"%04x",random.nextInt(65536));
                saved.edit().putString("name",networkName).apply();
                byte[] bytes=new byte[12];random.nextBytes(bytes);
                String password=android.util.Base64.encodeToString(bytes,android.util.Base64.URL_SAFE|android.util.Base64.NO_WRAP|android.util.Base64.NO_PADDING);
                createGroup(requested,password,WifiP2pConfig.GROUP_OWNER_BAND_5GHZ);
            }));
        });
    }
    private void createGroup(long requested,String password,int band) {
        WifiP2pConfig config=new WifiP2pConfig.Builder()
            .setNetworkName(networkName).setPassphrase(password).enablePersistentMode(false).setGroupOperatingBand(band).build();
        manager.createGroup(channel,config,new WifiP2pManager.ActionListener(){
            @Override public void onSuccess(){inspect(requested,8);}
            @Override public void onFailure(int reason){
                guard(requested,()->{
                    if(band==WifiP2pConfig.GROUP_OWNER_BAND_5GHZ && reason!=WifiP2pManager.P2P_UNSUPPORTED){
                        createGroup(requested,password,WifiP2pConfig.GROUP_OWNER_BAND_AUTO);
                    }else idle(reason==WifiP2pManager.BUSY?"Wi‑Fi 正忙，稍后重试":"手机未能创建直连网络");
                });
            }
        });
    }
    private void inspect(long requested,int attempts) {
        guard(requested,()->manager.requestGroupInfo(channel,group->{
            if(requested!=generation)return;
            if(owned(group)){showGroup(group);return;}
            if(attempts>0)main.postDelayed(()->inspect(requested,attempts-1),500);
            else idle("未发现刚创建的直连网络，开启 Wi‑Fi 后重试");
        }));
    }
    private void showGroup(WifiP2pGroup group) {
        String pass=group.getPassphrase();
        if(pass==null || pass.isEmpty()){
            publish(new State(false,true,true,"系统未返回直连密码",group.getNetworkName(),"",group.getFrequency()));
            return;
        }
        publish(new State(false,true,true,"直连网络已就绪",group.getNetworkName(),pass,group.getFrequency()));
    }
    void refresh() {
        if(!supported||state.busy||networkName==null)return;
        long requested=++generation;
        guard(requested,()->{
            if(!channelReady())return;
            manager.requestGroupInfo(channel,group->{
                if(requested!=generation)return;
                if(owned(group))showGroup(group);
                else if(state.active)idle("直连网络已关闭");
            });
        });
    }
    void stop() {
        if(!state.active||state.busy||channel==null)return;
        long requested=++generation;
        State before=state;
        publish(new State(true,true,true,"正在关闭直连…",before.ssid,before.password,before.frequency));
        guard(requested,()->manager.requestGroupInfo(channel,group->guard(requested,()->{
            if(!owned(group)){idle("直连网络已关闭");return;}
            manager.removeGroup(channel,new WifiP2pManager.ActionListener(){
                @Override public void onSuccess(){if(requested==generation){networkName=null;saved.edit().remove("name").apply();idle("直连网络已关闭");}}
                @Override public void onFailure(int error){if(requested==generation)publish(new State(false,true,true,"关闭失败，请重试",before.ssid,before.password,before.frequency));}
            });
        })));
    }
}
