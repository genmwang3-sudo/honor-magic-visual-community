package lab.magiccalendar;

import android.app.*;
import android.content.res.*;
import android.graphics.*;
import android.graphics.drawable.*;
import android.os.Build;
import android.text.SpannableString;
import android.text.Spanned;
import android.text.TextUtils;
import android.text.style.ForegroundColorSpan;
import android.text.style.RelativeSizeSpan;
import android.view.*;
import android.widget.*;

/** Native layout and surfaces shared by all three destinations. */
final class MagicUi {
    static final int PANEL_GAP=12;
    private static final int PANEL_INSET=18;
    private static final int ROW_INSET=12;
    final Activity a; final boolean dark; final int ink,muted,accent,surface,border,well,bg;
    private LinearLayout heading;
    private android.graphics.Rect actionOrigin;
    private long actionTime;
    MagicUi(Activity a){this.a=a;dark=(a.getResources().getConfiguration().uiMode&Configuration.UI_MODE_NIGHT_MASK)==Configuration.UI_MODE_NIGHT_YES;
        ink=dark?0xfff2f1f5:0xff1b1d22;muted=dark?0xffb8b7c1:0xff53565f;accent=dark?0xff8bbaff:0xff087ff5;
        surface=dark?0xff25252b:0xfffffcff;border=dark?0xff45454c:0xffdedce1;well=dark?0xff34343c:0xffeeecef;bg=dark?0xff141419:0xffeeecef;}
    int dp(float n){return Math.round(n*a.getResources().getDisplayMetrics().density);}
    static String appName(Activity activity) {
        return activity.getApplicationInfo().loadLabel(activity.getPackageManager()).toString();
    }
    static String version(Activity a){try{return a.getPackageManager().getPackageInfo(a.getPackageName(),0).versionName;}catch(Exception e){return "未知版本";}}
    LinearLayout column(){LinearLayout l=new SurfaceLayout(a);l.setOrientation(1);return l;}
    GradientDrawable shape(int color,float radius){GradientDrawable d=new GradientDrawable();d.setColor(color);d.setCornerRadius(dp(radius));return d;}
    GlassSurface material(int color,float radius,float strength,int shadow){return new GlassSurface(this,color,radius,strength,shadow);}
    Switch toggle(){return new GlassToggle(this);}
    android.graphics.Rect actionOrigin(){return actionOrigin!=null&&android.os.SystemClock.uptimeMillis()-actionTime<1200?new android.graphics.Rect(actionOrigin):null;}
    void click(View control,Runnable action){control.setOnClickListener(v->{int[] position=new int[2];v.getLocationOnScreen(position);actionOrigin=new android.graphics.Rect(position[0],position[1],position[0]+Math.round(v.getWidth()*v.getScaleX()),position[1]+Math.round(v.getHeight()*v.getScaleY()));actionTime=android.os.SystemClock.uptimeMillis();action.run();});}
    View pageView;ScrollView scroll;LinearLayout content;
    private int topInset,bottomPadding;private Button actionAnchor;
    LinearLayout screen(String title,Runnable back){
        FrameLayout shell=new FrameLayout(a);shell.setBackgroundColor(bg);shell.setClipChildren(false);
        scroll=new ScrollView(a);scroll.setClipToPadding(false);scroll.setClipChildren(false);scroll.setVerticalScrollBarEnabled(false);
        content=column();content.setClipChildren(false);content.setClipToPadding(false);content.setPadding(dp(16),dp(90),dp(16),dp(140));scroll.addView(content,new ScrollView.LayoutParams(-1,-2));shell.addView(scroll,new FrameLayout.LayoutParams(-1,-1));
        View fade=new View(a);fade.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);FrameLayout.LayoutParams fadeParams=new FrameLayout.LayoutParams(-1,dp(100),Gravity.TOP);shell.addView(fade,fadeParams);
        heading=new SurfaceLayout(a);heading.setGravity(Gravity.CENTER_VERTICAL);heading.setPadding(dp(18),dp(10),dp(18),dp(12));
        heading.setMinimumHeight(dp(68));
        if(back!=null){Button button=iconButton("back","返回",back);heading.addView(button,new LinearLayout.LayoutParams(dp(46),dp(46)));}
        heading.addView(text(null,title,28,true,ink),new LinearLayout.LayoutParams(0,-2,1));shell.addView(heading,new FrameLayout.LayoutParams(-1,-2,Gravity.TOP));
        heading.addOnLayoutChangeListener((v,l,t,r,b,ol,ot,or,ob)->{topInset=heading.getHeight()+dp(PANEL_GAP);int height=heading.getHeight()+dp(28);fade.setBackground(new HeaderFade(bg));if(fade.getLayoutParams().height!=height){fade.getLayoutParams().height=height;fade.requestLayout();}bottomInset(bottomPadding==0?dp(140):bottomPadding);});
        scroll.setOnScrollChangeListener((v,x,y,ox,oy)->{if(a instanceof HomeActivity)((HomeActivity)a).refreshGlass();});
        pageView=shell;return content;
    }
    void bottomInset(int pixels){bottomPadding=pixels;if(content!=null)content.setPadding(dp(16),topInset==0?dp(90):topInset,dp(16),pixels);}
    GlassDialog dialog(){return new GlassDialog(a,this);}
    void headerAction(String kind,String label,Runnable click){Button b=iconButton(kind,label,click);actionAnchor=b;heading.addView(b,new LinearLayout.LayoutParams(dp(46),dp(46)));}
    TextView text(LinearLayout parent,String value,int size,boolean bold,int color){TextView t=new TextView(a);t.setText(value);t.setTextSize(size);t.setTextColor(color);t.setTypeface(Typeface.create("sans-serif",bold?Typeface.BOLD:Typeface.NORMAL));t.setTextScaleX(1);t.setIncludeFontPadding(false);t.setLineSpacing(dp(2),1);if(parent!=null){LinearLayout.LayoutParams lp=new LinearLayout.LayoutParams(-1,-2);lp.bottomMargin=dp(8);parent.addView(t,lp);}return t;}
    void space(LinearLayout p,int h){p.addView(new View(a),new LinearLayout.LayoutParams(1,dp(h)));}
    void pair(LinearLayout parent,View first,View second){
        LinearLayout row=new LinearLayout(a);
        row.setClipChildren(false);row.setClipToPadding(false);
        boolean stack=a.getResources().getConfiguration().fontScale>1.3f;
        row.setOrientation(stack?LinearLayout.VERTICAL:LinearLayout.HORIZONTAL);
        LinearLayout.LayoutParams lead=new LinearLayout.LayoutParams(stack?-1:0,stack?-2:-1,stack?0:1);
        LinearLayout.LayoutParams tail=new LinearLayout.LayoutParams(stack?-1:0,stack?-2:-1,stack?0:1);
        if(stack)lead.bottomMargin=dp(10);else lead.setMarginEnd(dp(10));
        row.addView(first,lead);row.addView(second,tail);
        parent.addView(row,new LinearLayout.LayoutParams(-1,-2));
    }
    Button tile(String kind,String title,String detail,boolean primary,int height,Runnable action){
        Button tile=button(null,title,primary,action);
        tile.setMinWidth(0);tile.setMinimumWidth(0);tile.setMinHeight(dp(height));
        tile.setPaddingRelative(dp(12),dp(10),dp(12),dp(10));
        tile.setCompoundDrawablePadding(dp(8));
        tile.setGravity(Gravity.START|Gravity.CENTER_VERTICAL);
        tile.setCompoundDrawablesRelativeWithIntrinsicBounds(icon(kind,primary?Color.WHITE:muted,20),null,null,null);
        setTileLabel(tile,title,detail,primary);
        return tile;
    }
    void setTileLabel(Button tile,String label,String detail,boolean primary){
        SpannableString lines=new SpannableString(label+"\n"+detail);
        lines.setSpan(new RelativeSizeSpan(.8f),label.length()+1,lines.length(),Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        lines.setSpan(new ForegroundColorSpan(primary?0xe0ffffff:muted),label.length()+1,lines.length(),Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        tile.setText(lines);
    }
    LinearLayout card(LinearLayout p,boolean hero){return panel(p,PANEL_INSET);}
    LinearLayout compactCard(LinearLayout parent){return panel(parent,ROW_INSET);}
    private LinearLayout panel(LinearLayout parent,int verticalInset){
        LinearLayout card=column();
        card.setPadding(dp(PANEL_INSET),dp(verticalInset),dp(PANEL_INSET),dp(verticalInset));
        card.setBackground(material(surface,36,.72f,1));
        LinearLayout.LayoutParams lp=new LinearLayout.LayoutParams(-1,-2);
        lp.bottomMargin=dp(PANEL_GAP);
        parent.addView(card,lp);
        return card;
    }
    LinearLayout inset(){LinearLayout c=column();c.setPadding(dp(16),dp(16),dp(16),dp(16));c.setBackground(material(well,28,.52f,0));return c;}
    void title(LinearLayout parent,String icon,String title){TextView t=text(parent,title,18,true,ink);t.setCompoundDrawablesWithIntrinsicBounds(icon(icon,muted,20),null,null,null);t.setCompoundDrawablePadding(dp(10));t.setGravity(Gravity.CENTER_VERTICAL);}
    void eyebrow(LinearLayout p,String value){text(p,value,17,true,ink);}
    TextView chip(LinearLayout p,String label){TextView t=text(null,label,12,true,muted);t.setBackground(material(well,20,.48f,0));t.setPadding(dp(12),dp(5),dp(12),dp(5));p.addView(t,new LinearLayout.LayoutParams(-2,-2));return t;}
    Button button(LinearLayout parent,String title,boolean primary,Runnable action){Button b=new PressButton(this);b.setText(title);b.setAllCaps(false);b.setTextSize(15);b.setTypeface(Typeface.DEFAULT,Typeface.BOLD);b.setMinHeight(dp(48));b.setMinimumHeight(dp(48));b.setPadding(dp(16),dp(12),dp(16),dp(12));
        b.setTextColor(new ColorStateList(new int[][]{new int[]{-android.R.attr.state_enabled},new int[]{}},new int[]{dark?0xff85858f:0xff9999a1,primary?Color.WHITE:ink}));
        b.setBackground(material(primary?0xff087ff5:well,24,primary?.9f:.55f,0));
        click(b,action);
        if(parent!=null){LinearLayout.LayoutParams lp=new LinearLayout.LayoutParams(-1,-2);lp.topMargin=dp(6);parent.addView(b,lp);}return b;}
    Button actionRow(LinearLayout parent,String kind,String label,String detail,Runnable action){
        Button row=button(null,label,false,action==null?()->{}:action);
        row.setGravity(Gravity.START|Gravity.CENTER_VERTICAL);
        row.setPaddingRelative(dp(4),dp(8),dp(4),dp(8));
        row.setCompoundDrawablePadding(dp(10));
        row.setMaxLines(detail.isEmpty()?1:2);
        row.setEllipsize(TextUtils.TruncateAt.END);
        row.setCompoundDrawablesRelativeWithIntrinsicBounds(kind==null?null:icon(kind,muted,20),null,
            action==null?null:icon("chevron_right",muted,16),null);
        if(!detail.isEmpty()){
            SpannableString text=new SpannableString(label+"\n"+detail);
            text.setSpan(new ForegroundColorSpan(muted),label.length()+1,text.length(),Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
            text.setSpan(new RelativeSizeSpan(.84f),label.length()+1,text.length(),Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
            row.setText(text);
        }
        row.setBackground(material(surface,16,.22f,0).transientOnly());
        row.setEnabled(action!=null);
        parent.addView(row,new LinearLayout.LayoutParams(-1,-2));
        return row;
    }
    void divider(LinearLayout parent){
        View line=new View(a);
        line.setBackgroundColor(border);
        line.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        parent.addView(line,new LinearLayout.LayoutParams(-1,dp(1)));
    }
    void segments(LinearLayout parent,String label,String[] options,int selected,java.util.function.IntConsumer choose){
        LinearLayout group=new SurfaceLayout(a);
        group.setContentDescription(label);
        group.setClipChildren(false);
        group.setClipToPadding(false);
        group.setPadding(dp(5),dp(5),dp(5),dp(5));
        group.setBackground(material(surface,32,.55f,0));
        for(int i=0;i<options.length;i++){
            final int option=i;
            Button segment=button(null,options[i],i==selected,()->choose.accept(option));
            segment.setSelected(i==selected);
            LinearLayout.LayoutParams lp=new LinearLayout.LayoutParams(0,-2,1);
            if(i>0)lp.setMarginStart(dp(6));
            group.addView(segment,lp);
        }
        LinearLayout.LayoutParams lp=new LinearLayout.LayoutParams(-1,-2);
        lp.bottomMargin=dp(PANEL_GAP);
        parent.addView(group,lp);
    }
    Button iconButton(String kind,String label,Runnable action){PressButton b=(PressButton)button(null,"",false,action);b.setContentDescription(label);b.setPadding(dp(11),dp(11),dp(11),dp(11));b.setMinWidth(0);b.setMinimumWidth(0);b.setBackground(material(surface,30,.62f,1));b.setCompoundDrawablesWithIntrinsicBounds(icon(kind,ink,23),null,null,null);return b;}
    Button roundAction(String label,Runnable action){
        PressButton b=new PressButton(this){
            private final Drawable linkIcon=icon("link",Color.WHITE,24),syncIcon=icon("sync",Color.WHITE,24);
            @Override protected void onDraw(Canvas c){super.onDraw(c);Drawable d=getText().toString().contains("连接")?linkIcon:syncIcon;int size=dp(24);d.setBounds((getWidth()-size)/2,(getHeight()-size)/2,(getWidth()+size)/2,(getHeight()+size)/2);d.draw(c);}
        };
        b.setText(label);b.setTextColor(Color.TRANSPARENT);b.setContentDescription(label);b.setPadding(0,0,0,0);b.setMinWidth(0);b.setMinimumWidth(0);b.setBackground(material(0xff168bfa,100,.9f,1));click(b,action);return b;
    }
    TextView status(LinearLayout p,String value){TextView t=text(p,value,13,false,muted);t.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);return t;}
    ProgressBar progress(LinearLayout p){ProgressBar b=new ProgressBar(a,null,android.R.attr.progressBarStyleHorizontal);b.setProgressTintList(ColorStateList.valueOf(accent));b.setIndeterminateTintList(ColorStateList.valueOf(accent));b.setIndeterminate(true);p.addView(b,new LinearLayout.LayoutParams(-1,dp(4)));b.setVisibility(View.GONE);return b;}
    void sheet(String title,String[] labels,Runnable[] actions){GlassDialog menu=dialog().setTitle(title).anchored(actionAnchor);for(int i=0;i<labels.length;i++){final int n=i;menu.item(labels[i],(d,w)->actions[n].run(),i);}menu.show();}
    Drawable icon(String kind,int color,int size){
        String name=kind.equals("calendar")?"calendar_days":kind;
        int resource=a.getResources().getIdentifier("ic_"+name,"drawable",a.getPackageName());
        if(resource==0)resource=a.getResources().getIdentifier("ic_calendar_days","drawable",a.getPackageName());
        Drawable asset=a.getDrawable(resource).mutate();
        asset.setTint(color);
        int pixels=dp(size);
        return new InsetDrawable(asset,0){
            @Override public int getIntrinsicWidth(){return pixels;}
            @Override public int getIntrinsicHeight(){return pixels;}
        };
    }
}
