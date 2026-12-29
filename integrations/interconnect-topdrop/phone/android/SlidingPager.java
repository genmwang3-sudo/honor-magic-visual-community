package lab.magiccalendar;

import android.animation.*;
import android.content.Context;
import android.view.*;
import android.widget.FrameLayout;

/** Three native pages in a single window. Children keep scroll/focus/task state. */
final class SlidingPager extends FrameLayout {
    interface Listener {void prepare(int index);void moved(float position);void settled(int index);}
    final FrameLayout[] slots=new FrameLayout[3];
    Listener listener;
    private float position,downX,downY,downPosition;
    private int selected,destination,pointer=-1,origin;
    private boolean dragging,vertical,external;
    private final int slop;private VelocityTracker tracker;private ValueAnimator animator;
    SlidingPager(Context c){super(c);slop=ViewConfiguration.get(c).getScaledTouchSlop();setClipChildren(true);setClipToPadding(true);for(int i=0;i<3;i++){slots[i]=new FrameLayout(c);addView(slots[i],new LayoutParams(-1,-1));}}
    float position(){return position;}int selected(){return selected;}int destination(){return destination;}
    void setInitial(int index){selected=destination=MotionMath.nearest(index,3);setPosition(selected);}
    void install(int index,View page){slots[index].addView(page,new LayoutParams(-1,-1));}
    void beginExternal(){cancelAnimator();cancelPointer();external=true;}
    void externalPosition(float value){if(external)setPosition(MotionMath.clamp(value,0,2));}
    void endExternal(int index){external=false;settle(index);}
    void settle(int index){
        cancelAnimator();destination=MotionMath.nearest(index,3);if(listener!=null)listener.prepare(destination);
        float from=position;
        if(!ValueAnimator.areAnimatorsEnabled()||Math.abs(from-destination)<.001f){setPosition(destination);commit();return;}
        ValueAnimator run=ValueAnimator.ofFloat(from,destination);animator=run;run.setDuration(Math.min(420,240+(long)(Math.abs(from-destination)*70)));run.setInterpolator(t->MotionMath.ease(t));
        run.addUpdateListener(v->setPosition((float)v.getAnimatedValue()));
        run.addListener(new AnimatorListenerAdapter(){boolean cancelled;@Override public void onAnimationCancel(Animator a){cancelled=true;}@Override public void onAnimationEnd(Animator a){if(!cancelled){animator=null;setPosition(destination);commit();}}});run.start();
    }
    private void commit(){selected=destination;if(listener!=null)listener.settled(selected);updateAccessibility();}
    private void setPosition(float value){
        position=value;int floor=MotionMath.nearest((float)Math.floor(MotionMath.clamp(value,0,2)),3),ceil=MotionMath.nearest((float)Math.ceil(MotionMath.clamp(value,0,2)),3);
        if(listener!=null){listener.prepare(floor);listener.prepare(ceil);}
        for(int i=0;i<3;i++){slots[i].setTranslationX((i-position)*getWidth());slots[i].setVisibility(Math.abs(i-position)<1f?VISIBLE:INVISIBLE);}
        updateAccessibility();if(listener!=null)listener.moved(position);invalidate();
    }
    private void updateAccessibility(){for(int i=0;i<3;i++)slots[i].setImportantForAccessibility(i==selected?IMPORTANT_FOR_ACCESSIBILITY_AUTO:IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS);}
    @Override protected void onSizeChanged(int w,int h,int oldw,int oldh){super.onSizeChanged(w,h,oldw,oldh);for(int i=0;i<3;i++)slots[i].setTranslationX((i-position)*w);}
    private void begin(MotionEvent e){cancelPointer();pointer=e.getPointerId(0);downX=e.getX();downY=e.getY();downPosition=position;origin=MotionMath.nearest(position,3);dragging=vertical=false;tracker=VelocityTracker.obtain();tracker.addMovement(e);}
    @Override public boolean dispatchTouchEvent(MotionEvent e){boolean result=super.dispatchTouchEvent(e);if((e.getActionMasked()==MotionEvent.ACTION_UP||e.getActionMasked()==MotionEvent.ACTION_CANCEL)&&!dragging)cancelPointer();return result;}
    @Override public boolean onInterceptTouchEvent(MotionEvent e){
        if(external)return false;
        switch(e.getActionMasked()){
            case MotionEvent.ACTION_DOWN:begin(e);return false;
            case MotionEvent.ACTION_POINTER_DOWN:vertical=true;return false;
            case MotionEvent.ACTION_MOVE:
                if(pointer<0||vertical)return false;int at=e.findPointerIndex(pointer);if(at<0){cancelGesture();return false;}float dx=e.getX(at)-downX,dy=e.getY(at)-downY;
                if(!dragging&&Math.abs(dy)>slop&&Math.abs(dy)>Math.abs(dx)){vertical=true;return false;}
                if(!dragging&&Math.abs(dx)>slop&&Math.abs(dx)>Math.abs(dy)*1.3f){cancelAnimator();downPosition=position;origin=MotionMath.nearest(position,3);dragging=true;getParent().requestDisallowInterceptTouchEvent(true);}
                return dragging;
            case MotionEvent.ACTION_CANCEL:case MotionEvent.ACTION_UP:if(!dragging){cancelPointer();}return false;
            default:return dragging;
        }
    }
    @Override public boolean onTouchEvent(MotionEvent e){
        if(external)return false;if(e.getActionMasked()==MotionEvent.ACTION_DOWN){begin(e);return true;}
        if(pointer<0)return false;if(tracker!=null)tracker.addMovement(e);int at=e.findPointerIndex(pointer);
        if(e.getActionMasked()==MotionEvent.ACTION_POINTER_DOWN||e.getActionMasked()==MotionEvent.ACTION_CANCEL||at<0){cancelGesture();return true;}
        if(e.getActionMasked()==MotionEvent.ACTION_MOVE){
            float dx=e.getX(at)-downX,dy=e.getY(at)-downY;
            if(!dragging){if(vertical||(Math.abs(dy)>slop&&Math.abs(dy)>Math.abs(dx))){vertical=true;return true;}if(Math.abs(dx)<=slop||Math.abs(dx)<=Math.abs(dy)*1.3f)return true;cancelAnimator();downPosition=position;origin=MotionMath.nearest(position,3);dragging=true;}
            float offset=(downX-e.getX(at))/Math.max(1,getWidth());setPosition(MotionMath.rubber(downPosition+offset,3));return true;
        }
        if(e.getActionMasked()==MotionEvent.ACTION_UP){if(!dragging){cancelPointer();performClick();return true;}tracker.computeCurrentVelocity(1000);float velocity=-tracker.getXVelocity(pointer)/Math.max(1,getWidth());int target=MotionMath.pageTarget(position,origin,velocity,3);cancelPointer();settle(target);return true;}
        return true;
    }
    @Override public boolean performClick(){super.performClick();return true;}
    private void cancelGesture(){int target=dragging?origin:destination;cancelPointer();settle(target);}
    private void cancelPointer(){pointer=-1;dragging=false;if(tracker!=null){tracker.recycle();tracker=null;}}
    private void cancelAnimator(){if(animator!=null){animator.cancel();animator=null;}}
    void suspend(){external=false;cancelPointer();cancelAnimator();setPosition(destination);commit();}
    @Override protected void onDetachedFromWindow(){cancelPointer();cancelAnimator();super.onDetachedFromWindow();}
}
