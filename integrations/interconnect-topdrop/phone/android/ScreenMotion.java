package lab.magiccalendar;

import android.app.Activity;
import android.app.ActivityOptions;
import android.os.Build;
import android.os.Bundle;

/** Matching parallel translation for the explicit app-owned camera screen. */
final class ScreenMotion {
    static int animation(Activity a,String name){return a.getResources().getIdentifier(name,"anim",a.getPackageName());}
    static Bundle open(Activity a){return ActivityOptions.makeCustomAnimation(a,animation(a,"slide_in_right"),animation(a,"slide_out_left")).toBundle();}
    static void configure(Activity a){if(Build.VERSION.SDK_INT>=34){a.overrideActivityTransition(Activity.OVERRIDE_TRANSITION_OPEN,animation(a,"slide_in_right"),animation(a,"slide_out_left"));a.overrideActivityTransition(Activity.OVERRIDE_TRANSITION_CLOSE,animation(a,"slide_in_left"),animation(a,"slide_out_right"));}}
    @SuppressWarnings("deprecation") static void close(Activity a){if(Build.VERSION.SDK_INT<34)a.overridePendingTransition(animation(a,"slide_in_left"),animation(a,"slide_out_right"));}
}
