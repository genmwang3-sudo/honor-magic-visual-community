package lab.magiccalendar;

import android.app.Activity;
import android.content.Intent;
import android.hardware.Camera;
import android.os.Bundle;
import android.os.SystemClock;
import android.view.Gravity;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.widget.FrameLayout;
import com.google.zxing.*;
import com.google.zxing.common.HybridBinarizer;
import java.util.Collections;
import java.util.Arrays;
import java.util.EnumMap;
import java.util.List;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.atomic.AtomicBoolean;

/** Camera is opened only on this explicit scan screen and released on pause. */
@SuppressWarnings("deprecation")
public final class ScanActivity extends Activity implements SurfaceHolder.Callback {
    private Camera camera;
    private FrameLayout root;
    private SurfaceView surface;
    private Camera.Size frameSize;
    private int orientation;
    private final ExecutorService worker=Executors.newSingleThreadExecutor();
    private final AtomicBoolean decoding=new AtomicBoolean();
    private volatile boolean active;
    private long lastFrame;
    @Override public void onCreate(Bundle saved) {
        super.onCreate(saved);ScreenMotion.configure(this);
        root=new FrameLayout(this);
        root.setBackgroundColor(android.graphics.Color.BLACK);
        surface=new SurfaceView(this);
        root.addView(surface,new FrameLayout.LayoutParams(-1,-1,Gravity.CENTER));
        root.addOnLayoutChangeListener((view,l,t,r,b,oldL,oldT,oldR,oldB)->layoutPreview());
        MagicUi ui=new MagicUi(this);
        android.widget.LinearLayout top=new SurfaceLayout(this);top.setOrientation(1);top.setPadding(ui.dp(20),ui.dp(12),ui.dp(20),ui.dp(16));top.setBackground(ui.material(0xff1c2037,24,.82f,0));
        ui.text(top,"扫描电脑配对码",24,true,0xffffffff);ui.text(top,"打开电脑配对页面，将二维码放在画面中央。",14,false,0xffd0d5ec);
        ui.button(top,"取消扫码",false,this::finish);
        FrameLayout.LayoutParams tp=new FrameLayout.LayoutParams(-1,-2,android.view.Gravity.TOP);root.addView(top,tp);
        root.setOnApplyWindowInsetsListener((v,i)->{top.setPadding(ui.dp(20),ui.dp(12)+i.getSystemWindowInsetTop(),ui.dp(20),ui.dp(16));return i;});
        setContentView(root);root.requestApplyInsets();surface.getHolder().addCallback(this);
    }
    @Override protected void onResume() { super.onResume(); active=true; if (surface.getHolder().getSurface().isValid()) open(surface.getHolder()); }
    @Override protected void onPause() { active=false; closeCamera(); super.onPause(); }
    @Override protected void onDestroy() { worker.shutdownNow(); super.onDestroy(); }
    @Override public void finish(){super.finish();ScreenMotion.close(this);}
    @Override public void surfaceCreated(SurfaceHolder holder) { if (active) open(holder); }
    @Override public void surfaceChanged(SurfaceHolder holder,int format,int width,int height) {}
    @Override public void surfaceDestroyed(SurfaceHolder holder) { closeCamera(); }

    private void closeCamera() {
        Camera previous=camera;
        camera=null;
        frameSize=null;
        if(previous==null)return;
        try {
            previous.setPreviewCallback(null);
            previous.stopPreview();
        } catch (RuntimeException failure) {
            android.util.Log.w("ScanActivity","Could not stop camera preview",failure);
        } finally {
            previous.release();
        }
    }

    private void layoutPreview() {
        int width=root.getWidth(), height=root.getHeight();
        if(frameSize==null || width<=0 || height<=0)return;
        PreviewGeometry size=PreviewGeometry.fill(width,height,frameSize.width,frameSize.height,orientation);
        FrameLayout.LayoutParams params=(FrameLayout.LayoutParams)surface.getLayoutParams();
        if(params.width==size.width && params.height==size.height)return;
        params.width=size.width;
        params.height=size.height;
        surface.setLayoutParams(params);
    }
    private void open(SurfaceHolder holder) {
        if (camera!=null) return;
        try {
            int id=0; Camera.CameraInfo info=new Camera.CameraInfo();
            for (int i=0;i<Camera.getNumberOfCameras();i++) { Camera.getCameraInfo(i,info); if(info.facing==Camera.CameraInfo.CAMERA_FACING_BACK) {id=i;break;} }
            Camera.getCameraInfo(id,info);
            int rotation=getWindowManager().getDefaultDisplay().getRotation();
            int degrees=rotation==Surface.ROTATION_90?90:rotation==Surface.ROTATION_180?180:rotation==Surface.ROTATION_270?270:0;
            orientation=info.facing==Camera.CameraInfo.CAMERA_FACING_FRONT
                ?(360-(info.orientation+degrees)%360)%360:(info.orientation-degrees+360)%360;
            camera=Camera.open(id);
            Camera.Parameters params=camera.getParameters();
            Camera.Size best=null;
            double bestScore=Double.POSITIVE_INFINITY;
            for (Camera.Size size:params.getSupportedPreviewSizes()) {
                if(size.width<640 || size.width>1280)continue;
                double score=PreviewGeometry.sizeScore(root.getWidth(),root.getHeight(),size.width,size.height,orientation);
                if(score<bestScore) { best=size; bestScore=score; }
            }
            if(best!=null) params.setPreviewSize(best.width,best.height);
            List<String> focus=params.getSupportedFocusModes();
            if(focus!=null && focus.contains(Camera.Parameters.FOCUS_MODE_CONTINUOUS_PICTURE)) params.setFocusMode(Camera.Parameters.FOCUS_MODE_CONTINUOUS_PICTURE);
            params.setPreviewFormat(android.graphics.ImageFormat.NV21); camera.setParameters(params);
            Camera.Size configured=camera.getParameters().getPreviewSize();
            frameSize=configured;
            camera.setDisplayOrientation(orientation);
            layoutPreview();
            camera.setPreviewDisplay(holder);
            camera.setPreviewCallback((bytes,cam)->{
                long now=SystemClock.elapsedRealtime();
                int lumaSize=configured.width*configured.height;
                if(!active || cam!=camera || bytes==null || bytes.length<lumaSize || now-lastFrame<350
                    || !decoding.compareAndSet(false,true))return;
                lastFrame=now;
                byte[] frame=Arrays.copyOf(bytes,lumaSize);
                worker.execute(()->{
                    try {
                        PlanarYUVLuminanceSource source=new PlanarYUVLuminanceSource(frame,configured.width,configured.height,0,0,configured.width,configured.height,false);
                        MultiFormatReader reader=new MultiFormatReader(); EnumMap<DecodeHintType,Object> hints=new EnumMap<>(DecodeHintType.class);
                        hints.put(DecodeHintType.POSSIBLE_FORMATS,Collections.singletonList(BarcodeFormat.QR_CODE)); hints.put(DecodeHintType.TRY_HARDER,Boolean.TRUE);
                        String text=reader.decode(new BinaryBitmap(new HybridBinarizer(source)),hints).getText();
                        if (text.length()<=4096 && text.contains("magic-calendar-pair")) runOnUiThread(()->{
                            if (!active || camera!=cam) return; active=false; setResult(RESULT_OK,new Intent().putExtra("pair",text)); finish();
                        });
                    } catch (Exception ignored) {} finally { decoding.set(false); }
                });
            });
            camera.startPreview();
        } catch (Exception e) {
            closeCamera();
            setResult(RESULT_CANCELED,new Intent().putExtra("error","相机不可用："+e.getClass().getSimpleName()+"。可以使用粘贴配对信息。")); finish();
        }
    }
}
