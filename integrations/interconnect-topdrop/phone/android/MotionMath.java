package lab.magiccalendar;

/** Pure, bounded gesture decisions shared by the pager, Dock and host tests. */
final class MotionMath {
    static float popupCenter(float center,float halfSize,float safeStart,float safeEnd){return clamp(center,safeStart+halfSize,safeEnd-halfSize);}
    static int popupTop(int anchorTop,int anchorBottom,int height,int safeTop,int safeBottom,int gap){
        if(anchorBottom+gap+height<=safeBottom)return anchorBottom+gap;
        if(anchorTop-gap-height>=safeTop)return anchorTop-gap-height;
        return Math.max(safeTop,Math.min(safeBottom-height,anchorBottom+gap));
    }
    static float clamp(float x,float min,float max){return Math.max(min,Math.min(max,x));}
    /** At most 16 dp wider overall, capped at 25% for compact controls. */
    static float pressGrowth(float longestSideDp){return Math.min(.25f,16f/Math.max(1,longestSideDp));}
    static int nearest(float position,int count){return Math.round(clamp(position,0,count-1));}
    static int dockTarget(float position,float velocityInSlots,int count){
        int nearest=nearest(position,count);
        return Math.max(0,Math.min(count-1,Math.max(nearest-1,Math.min(nearest+1,Math.round(position+clamp(velocityInSlots*.10f,-1,1))))));
    }
    static int pageTarget(float position,int origin,float velocityInPages,int count){
        if(Math.abs(velocityInPages)>.65f&&Math.abs(position-origin)>.025f)return Math.max(0,Math.min(count-1,origin+(velocityInPages>0?1:-1)));
        if(Math.abs(position-origin)>.22f)return Math.max(0,Math.min(count-1,origin+(position>origin?1:-1)));
        return origin;
    }
    static float rubber(float position,int count){
        if(position<0)return -(.12f*(1f-(float)Math.exp(position/.12f)));
        if(position>count-1)return count-1+.12f*(1f-(float)Math.exp(-(position-count+1)/.12f));
        return position;
    }
    static float ease(float t){float u=1-clamp(t,0,1);return 1-u*u*u;}
    static float spring(float t){if(t<=0)return 0;if(t>=1)return 1;return 1-(float)(Math.exp(-7*t)*(Math.cos(10*t)+.7*Math.sin(10*t)));}
}
