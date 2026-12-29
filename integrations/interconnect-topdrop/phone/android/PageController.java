package lab.magiccalendar;

import android.content.*;
import android.animation.*;
import android.os.Bundle;
import android.view.*;
import android.widget.*;

/** UI controller only: all pages share one Activity and the same process engines. */
abstract class PageController extends ContextWrapper {
    final HomeActivity host;final int index;final FrameLayout root;
    MagicUi ui;
    private View mounted;private ValueAnimator transition;
    PageController(HomeActivity host,int index){super(host);this.host=host;this.index=index;root=new FrameLayout(host){@Override public boolean onInterceptTouchEvent(MotionEvent e){return transition!=null||super.onInterceptTouchEvent(e);}@Override protected void onDetachedFromWindow(){finishTransition();super.onDetachedFromWindow();}};root.setClickable(true);}
    void mount(){mount(0);}
    void mount(int direction){
        finishTransition();View previous=mounted;mounted=ui.pageView;root.addView(mounted,new FrameLayout.LayoutParams(-1,-1));host.applyBottomInset(this);host.refreshGlass();
        if(previous==null||direction==0||root.getWidth()==0||!ValueAnimator.areAnimatorsEnabled()){finishTransition();return;}
        final View incoming=mounted;final float distance=root.getWidth()*direction;previous.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS);
        incoming.setTranslationX(distance);incoming.setAlpha(1);previous.setAlpha(1);ValueAnimator run=ValueAnimator.ofFloat(0,1);transition=run;run.setDuration(310);run.setInterpolator(t->MotionMath.ease(t));
        // Adjacent surfaces move by the same distance, as the main Dock pager does.
        run.addUpdateListener(a->{float t=(float)a.getAnimatedValue();incoming.setTranslationX(distance*(1-t));previous.setTranslationX(-distance*t);host.refreshGlass();});
        run.addListener(new AnimatorListenerAdapter(){@Override public void onAnimationEnd(Animator a){if(transition==a){transition=null;root.removeView(previous);incoming.setTranslationX(0);incoming.setAlpha(1);host.refreshGlass();}}});run.start();
    }
    void finishTransition(){if(transition!=null){ValueAnimator old=transition;transition=null;old.cancel();}for(int i=root.getChildCount()-1;i>=0;i--)if(root.getChildAt(i)!=mounted)root.removeViewAt(i);if(mounted!=null){mounted.setTranslationX(0);mounted.setAlpha(1);}}
    boolean transitioning(){return transition!=null;}
    void start(){} void stop(){} void resume(){} boolean back(){return false;}
    void save(Bundle out){out.putInt("scrollY",ui.scroll.getScrollY());}
    void restoreScroll(Bundle saved){if(saved!=null){ScrollView scroll=ui.scroll;int y=saved.getInt("scrollY",0);scroll.addOnLayoutChangeListener(new View.OnLayoutChangeListener(){public void onLayoutChange(View v,int l,int t,int r,int b,int ol,int ot,int or,int ob){if(b>t){scroll.removeOnLayoutChangeListener(this);scroll.scrollTo(0,y);host.refreshGlass();}}});}}
    void requestPermissions(String[] permissions,int code){host.permissionOwner=index;host.requestPermissions(permissions,code);}
    void startActivityForResult(Intent intent,int code){host.resultOwner=index;boolean camera=intent.getComponent()!=null&&intent.getComponent().getClassName().equals(ScanActivity.class.getName());if(camera)host.startActivityForResult(intent,code,ScreenMotion.open(host));else host.startActivityForResult(intent,code);}
    public void onRequestPermissionsResult(int code,String[] permissions,int[] results){}
    void onActivityResult(int request,int result,Intent data){}
}
