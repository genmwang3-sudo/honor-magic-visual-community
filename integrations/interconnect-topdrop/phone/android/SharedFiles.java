package lab.magiccalendar;

import android.content.ClipData;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Process;
import java.io.IOException;
import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashSet;
import java.util.List;

/** Accept only references to files for which the sender granted this app read access. */
final class SharedFiles {
    static final int LIMIT = 128;
    static final class MissingGrant extends IOException {
        MissingGrant() { super("来源应用没有将文件读取权限交给互联，请在相册重新分享"); }
    }

    final ArrayList<Uri> uris;
    final String shortcutId;

    private SharedFiles(ArrayList<Uri> uris, String shortcutId) {
        this.uris = uris;
        this.shortcutId = shortcutId;
    }

    static boolean supports(Intent intent) {
        if (intent == null) return false;
        return Intent.ACTION_SEND.equals(intent.getAction()) ||
            Intent.ACTION_SEND_MULTIPLE.equals(intent.getAction());
    }

    static SharedFiles read(Context context, Intent intent) throws IOException {
        if (!supports(intent)) throw new IOException("不支持这个分享操作");
        String target = ComputerShareTarget.selection(intent);
        return new SharedFiles(readUris(context, intent), target);
    }

    @SuppressWarnings("deprecation")
    private static ArrayList<Uri> readUris(Context context, Intent intent) throws IOException {
        boolean multiple = Intent.ACTION_SEND_MULTIPLE.equals(intent.getAction());
        ArrayList<Uri> extra = new ArrayList<>();
        try {
            if (multiple) {
                List<?> streams = intent.getParcelableArrayListExtra(Intent.EXTRA_STREAM);
                if(streams!=null){
                    if(streams.size()>LIMIT)throw new IOException("每次最多分享 " + LIMIT + " 个文件");
                    for(Object item:streams)if(item instanceof Uri)extra.add((Uri)item);
                    if(extra.size()!=streams.size())extra.clear();
                }
            } else {
                Object stream = intent.getParcelableExtra(Intent.EXTRA_STREAM);
                if(stream instanceof Uri)extra.add((Uri)stream);
            }
        } catch (RuntimeException malformed) {
            // Some gallery versions provide a readable ClipData URI alongside an incompatible extra.
            extra.clear();
        }
        List<Uri> clip=clipStreams(intent);
        boolean shareMedia=isMedia(intent.getType());
        if(!multiple){
            LinkedHashSet<Uri> candidates=new LinkedHashSet<>(extra);
            candidates.addAll(clip);
            if(candidates.isEmpty()&&intent.getData()!=null)candidates.add(intent.getData());
            for(Uri uri:candidates)if(granted(context,uri))return new ArrayList<>(Collections.singletonList(uri));
            if(shareMedia)for(Uri uri:candidates)if(isContent(uri))return new ArrayList<>(Collections.singletonList(uri));
            throw new IOException(candidates.isEmpty()?"请选择照片、视频或文件":"来源应用没有授予文件读取权限");
        }
        List<Uri> streams=extra.isEmpty()||(clip.size()==extra.size()&&!allGranted(context,extra)&&allGranted(context,clip))?clip:extra;
        if(streams.isEmpty())throw new IOException("来源应用没有提供可分享的文件");
        LinkedHashSet<Uri> unique = new LinkedHashSet<>();
        for (Uri uri : streams) {
            if(!isContent(uri)||(!granted(context,uri)&&!shareMedia))throw new IOException("来源应用没有授予全部文件的读取权限");
            unique.add(uri);
        }
        return new ArrayList<>(unique);
    }

    private static List<Uri> clipStreams(Intent intent) throws IOException {
        ClipData clip = intent.getClipData();
        ArrayList<Uri> uris = new ArrayList<>();
        if (clip == null) return uris;
        if (clip.getItemCount() > LIMIT) throw new IOException("每次最多分享 " + LIMIT + " 个文件");
        for (int index = 0; index < clip.getItemCount(); index++) {
            Uri uri = clip.getItemAt(index).getUri();
            if (uri != null) uris.add(uri);
        }
        return uris;
    }

    private static boolean isContent(Uri uri){
        return uri!=null&&"content".equals(uri.getScheme())&&uri.getAuthority()!=null&&!uri.getAuthority().isEmpty();
    }
    static boolean isMedia(String type){
        return type!=null&&(type.startsWith("video/")||type.startsWith("image/"));
    }
    private static boolean granted(Context context,Uri uri){
        return isContent(uri)&&context.checkUriPermission(uri,Process.myPid(),Process.myUid(),
            Intent.FLAG_GRANT_READ_URI_PERMISSION)==PackageManager.PERMISSION_GRANTED;
    }
    static boolean allGranted(Context context,List<Uri> uris){
        return !uris.isEmpty()&&uris.stream().allMatch(uri->granted(context,uri));
    }
    static void requireReadAccess(Context context, Uri uri, boolean automatic) throws IOException {
        if(granted(context,uri))return;
        if(!automatic&&isContent(uri)){
            try{
                if(isMedia(context.getContentResolver().getType(uri)))return;
            }catch(SecurityException denied){/* report the missing gallery permission below */}
        }
        throw new MissingGrant();
    }
}
