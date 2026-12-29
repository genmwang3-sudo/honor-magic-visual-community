package lab.magiccalendar;

import android.content.ClipData;
import android.content.ClipDescription;
import android.content.ClipboardManager;
import android.os.PersistableBundle;
import android.text.Spanned;

/** Used only while our visible Activity owns input focus. Never enumerate clipboard history. */
final class PairedClipAccess {
    private static final String SENSITIVE="android.content.extra.IS_SENSITIVE";
    private static final String OWN="lab.magiccalendar.extra.PAIRED_CLIP";
    private final ClipboardManager manager;
    PairedClipAccess(ClipboardManager manager) { this.manager=manager; }
    void listen(ClipboardManager.OnPrimaryClipChangedListener listener) { manager.addPrimaryClipChangedListener(listener); }
    void stop(ClipboardManager.OnPrimaryClipChangedListener listener) { manager.removePrimaryClipChangedListener(listener); }
    private static boolean marked(ClipDescription d,String flag) {
        return d.getExtras()!=null && d.getExtras().getBoolean(flag,false);
    }
    private static boolean textFormat(ClipDescription d) {
        return d!=null && d.getMimeTypeCount()==1 && ClipDescription.MIMETYPE_TEXT_PLAIN.equals(d.getMimeType(0));
    }
    static final class Copy {
        final String text; final long stamp;
        Copy(String text,long stamp) { this.text=text; this.stamp=stamp; }
    }
    Copy readAfter(long floor,long now) {
        ClipDescription d=manager.getPrimaryClipDescription();
        if (!textFormat(d)||marked(d,SENSITIVE)||marked(d,OWN)||!ClipboardLease.fresh(d.getTimestamp(),floor,now)) return null;
        long stamp=d.getTimestamp();
        ClipData clip=manager.getPrimaryClip();
        if (clip==null || clip.getItemCount()!=1) return null;
        d=clip.getDescription();
        if (!textFormat(d)||marked(d,SENSITIVE)||marked(d,OWN)||d.getTimestamp()!=stamp) return null;
        ClipData.Item item=clip.getItemAt(0);
        if (item.getUri()!=null || item.getIntent()!=null || item.getHtmlText()!=null) return null;
        CharSequence raw=item.getText();
        if (raw==null || raw.length()>4096 || raw instanceof Spanned styled && styled.getSpans(0,raw.length(),Object.class).length>0) return null;
        String text=raw.toString();
        ClipDescription latest=manager.getPrimaryClipDescription();
        return ClipboardLease.plain(text)&&textFormat(latest)&&!marked(latest,SENSITIVE)&&!marked(latest,OWN)&&latest.getTimestamp()==stamp?new Copy(text,stamp):null;
    }
    // -1 protects rich or sensitive local content; zero is an empty clipboard.
    long replaceableStamp() {
        ClipDescription d=manager.getPrimaryClipDescription();
        if (d==null) return 0;
        if (textFormat(d) && (marked(d,OWN)||!marked(d,SENSITIVE))) return d.getTimestamp();
        return -1;
    }
    boolean apply(String text,long before) {
        if (before<0 || !ClipboardLease.plain(text) || replaceableStamp()!=before) return false;
        ClipData clip=ClipData.newPlainText("互联",text);
        PersistableBundle flags=new PersistableBundle();
        flags.putBoolean(OWN,true); flags.putBoolean(SENSITIVE,true);
        clip.getDescription().setExtras(flags);
        manager.setPrimaryClip(clip); return true;
    }
}
