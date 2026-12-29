package lab.magiccalendar;

import android.app.Activity;
import android.content.Intent;
import android.content.SharedPreferences;
import android.graphics.*;
import android.net.Uri;
import android.os.*;
import android.view.*;
import android.widget.FrameLayout;
import android.widget.Toast;
import java.io.IOException;
import java.util.ArrayList;

/** Single Activity for all three Dock destinations; external pickers/camera stay external. */
public final class HomeActivity extends Activity implements SyncEngine.Listener {
    static final int FILES=0, HUB=1, DEVICES=2;
    private static final String DOCK_KEY="last_dock_files_first";
    private static final String OLD_DOCK_KEY="last_dock";
    final PageController[] pages=new PageController[3];
    private final Bundle[] savedPages=new Bundle[3];
    SlidingPager pager;LiquidDock dock;private MagicUi theme;private FrameLayout root;
    int permissionOwner=-1,resultOwner=-1;
    private int bottomInset;private boolean started;
    private SharedPreferences navigation;
    private int rememberedDock;
    PhoneClipboard clipboardSync;
    void clipboardUpdated(){if(pages[HUB] instanceof CalendarPanel panel)panel.clipboardUpdated();}

    @Override public void onCreate(Bundle saved){
        super.onCreate(saved);theme=new MagicUi(this);clipboardSync=new PhoneClipboard(this);
        navigation=getSharedPreferences("ui-layout",MODE_PRIVATE);
        rememberedDock=navigation.contains(DOCK_KEY)?navigation.getInt(DOCK_KEY,HUB):fromOldDock(navigation.getInt(OLD_DOCK_KEY,0));
        if(rememberedDock<0||rememberedDock>=pages.length)rememberedDock=HUB;
        boolean oldState=saved!=null&&!saved.getBoolean("filesFirst");
        if(saved!=null){
            permissionOwner=restoreIndex(saved.getInt("permissionOwner",-1),oldState);
            resultOwner=restoreIndex(saved.getInt("resultOwner",-1),oldState);
            for(int i=0;i<pages.length;i++)savedPages[restoreIndex(i,oldState)]=saved.getBundle("panel"+i);
        }
        Window window=getWindow();window.getDecorView();window.setStatusBarColor(Color.TRANSPARENT);window.setNavigationBarColor(Color.TRANSPARENT);
        if(Build.VERSION.SDK_INT>=29)window.setNavigationBarContrastEnforced(false);
        if(Build.VERSION.SDK_INT>=30){window.setDecorFitsSystemWindows(false);window.getInsetsController().setSystemBarsAppearance(theme.dark?0:24,24);}
        else window.getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_LAYOUT_STABLE|View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN|View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION|(theme.dark?0:View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR|View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR));
        root=new FrameLayout(this){
            @Override protected boolean drawChild(Canvas canvas,View child,long drawingTime){
                if(child==dock)dock.drawShadowInParent(canvas);
                return super.drawChild(canvas,child,drawingTime);
            }
        };root.setBackgroundColor(theme.bg);
        pager=new SlidingPager(this);root.addView(pager,new FrameLayout.LayoutParams(-1,-1));
        dock=new LiquidDock(this,theme,pager);
        FrameLayout.LayoutParams lp=new FrameLayout.LayoutParams(-1,-2,Gravity.BOTTOM|Gravity.CENTER_HORIZONTAL);lp.leftMargin=lp.rightMargin=theme.dp(9);lp.bottomMargin=theme.dp(9);root.addView(dock,lp);
        pager.listener=new SlidingPager.Listener(){
            public void prepare(int index){ensure(index);}
            public void moved(float position){dock.position(position);refreshGlass();}
            public void settled(int index){rememberDock(index);dock.selected(index);if(pages[FILES]!=null)((FilePanel)pages[FILES]).refreshPairing();}
        };
        dock.addOnLayoutChangeListener((v,l,t,r,b,ol,ot,or,ob)->{for(PageController p:pages)if(p!=null)applyBottomInset(p);refreshGlass();});
        root.setOnApplyWindowInsetsListener((v,insets)->{
            int left,top,right,bottom;
            if(Build.VERSION.SDK_INT>=30){Insets s=insets.getInsets(WindowInsets.Type.systemBars()|WindowInsets.Type.displayCutout()|WindowInsets.Type.ime());left=s.left;top=s.top;right=s.right;bottom=s.bottom;}
            else{left=insets.getSystemWindowInsetLeft();top=insets.getSystemWindowInsetTop();right=insets.getSystemWindowInsetRight();bottom=insets.getSystemWindowInsetBottom();}
            root.setPadding(left,top,right,0);bottomInset=bottom;FrameLayout.LayoutParams d=(FrameLayout.LayoutParams)dock.getLayoutParams();d.bottomMargin=Math.max(0,Math.max(bottom,theme.dp(21))-theme.dp(12));dock.setLayoutParams(d);
            for(PageController p:pages)if(p!=null)applyBottomInset(p);refreshGlass();return insets;
        });
        Intent entry=getIntent();
        boolean initialShare=saved==null&&SharedFiles.supports(entry);
        int requested=indexOf(entry.getStringExtra("page"));
        int initial=initialShare?FILES:requested>=0?requested:rememberedDock;
        if(saved!=null&&saved.containsKey("selected"))initial=restoreIndex(saved.getInt("selected"),oldState);
        pager.setInitial(initial);
        dock.selected(pager.selected());
        rememberDock(pager.selected());
        setContentView(root);root.requestApplyInsets();
        if(initialShare) acceptShare(entry);
        else if(saved==null&&DeviceFeatures.Page.find(entry.getStringExtra("page"))!=null)navigate(entry.getStringExtra("page"));
    }
    private static int fromOldDock(int index){return index==0?HUB:index==1?FILES:index;}
    private static int restoreIndex(int index,boolean old){return old?fromOldDock(index):index;}
    private int indexOf(String key){
        if("home".equals(key)||DeviceFeatures.Page.find(key)!=null)return HUB;
        if("files".equals(key))return FILES;
        if("device".equals(key))return DEVICES;
        return -1;
    }
    private void rememberDock(int index){
        if(index==rememberedDock&&navigation.contains(DOCK_KEY))return;
        rememberedDock=index;
        navigation.edit().putInt(DOCK_KEY,index).apply();
    }
    PageController ensure(int index){if(pages[index]==null){pages[index]=index==FILES?new FilePanel(this,savedPages[index]):new CalendarPanel(this,index,savedPages[index]);pager.install(index,pages[index].root);if(started)pages[index].start();}return pages[index];}
    void navigate(String key){
        int index=indexOf(key);
        if(index<0)return;
        if(index==DEVICES||DeviceFeatures.Page.find(key)!=null)((CalendarPanel)ensure(index)).open(key);
        pager.settle(index);
    }
    void applyBottomInset(PageController p){if(p.ui!=null)p.ui.bottomInset((dock==null?theme.dp(76):dock.getMeasuredHeight())+Math.max(bottomInset,theme.dp(21))+theme.dp(24));}
    void refreshGlass(){if(dock!=null)dock.contentChanged();}
    @Override protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        if(SharedFiles.supports(intent)) {
            acceptShare(intent);
            navigate("files");
        } else {
            setIntent(intent);
            navigate(intent.getStringExtra("page"));
        }
    }

    private void acceptShare(Intent intent) {
        FilePanel files=(FilePanel)ensure(FILES);
        try {
            files.receiveShare(SharedFiles.read(this,intent));
        } catch(IOException invalid) {
            files.shareFailed(invalid.getMessage());
        } catch(RuntimeException invalid) {
            files.shareFailed("此分享内容无法读取，请在原应用重新分享");
        } finally {
            // Keep the accepted URI grants in this task while preparing and sending the files.
            setIntent(new Intent(this,HomeActivity.class).putExtra("page","files"));
        }
    }
    @Override protected void onStart(){super.onStart();started=true;for(PageController p:pages)if(p!=null)p.start();SyncEngine.get(this).addListener(this);dock.setActive(true);}
    @Override protected void onResume(){super.onResume();clipboardSync.resume(true);for(PageController p:pages)if(p!=null)p.resume();TopReceiveService.ensureAutomatic(this,SyncEngine.get(this).state());FeatureRequests.resume(this);}
    @Override protected void onPause(){clipboardSync.resume(false);FeatureRequests.pause(this);super.onPause();}
    @Override public void onWindowFocusChanged(boolean focused){super.onWindowFocusChanged(focused);if(clipboardSync!=null)clipboardSync.refresh(false);}
    @Override protected void onDestroy(){if(clipboardSync!=null)clipboardSync.dispose();super.onDestroy();}
    @Override protected void onStop(){started=false;SyncEngine.get(this).removeListener(this);for(PageController p:pages)if(p!=null){p.finishTransition();p.stop();}pager.suspend();dock.setActive(false);GlassBackdrop.releaseTree(root);super.onStop();}
    @Override public void changed(SyncEngine.State s){clipboardSync.refresh(false);if(pages[FILES]!=null)((FilePanel)pages[FILES]).refreshPairing();if(started)TopReceiveService.ensureAutomatic(this,s);refreshGlass();}
    @Override protected void onSaveInstanceState(Bundle out){super.onSaveInstanceState(out);out.putBoolean("filesFirst",true);out.putInt("selected",pager.destination());out.putInt("permissionOwner",permissionOwner);out.putInt("resultOwner",resultOwner);for(int i=0;i<pages.length;i++){Bundle state=savedPages[i];if(pages[i]!=null){state=new Bundle();pages[i].save(state);}if(state!=null)out.putBundle("panel"+i,state);}}
    @Override public void onBackPressed(){if(!ensure(pager.destination()).back())super.onBackPressed();}
    @Override public void onRequestPermissionsResult(int code,String[] permissions,int[] results){super.onRequestPermissionsResult(code,permissions,results);if(code==8127){TopReceiveService.ensureAutomatic(this,SyncEngine.get(this).state());return;}int owner=permissionOwner;permissionOwner=-1;if(owner>=0&&owner<3)ensure(owner).onRequestPermissionsResult(code,permissions,results);if(started)TopReceiveService.ensureAutomatic(this,SyncEngine.get(this).state());}
    @Override protected void onActivityResult(int request,int result,Intent data){super.onActivityResult(request,result,data);int owner=resultOwner;resultOwner=-1;if(owner>=0&&owner<3)ensure(owner).onActivityResult(request,result,data);if(started)TopReceiveService.ensureAutomatic(this,SyncEngine.get(this).state());}
}
