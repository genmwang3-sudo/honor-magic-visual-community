package android.content.pm;

import java.util.*;

/** In-memory platform boundary. No launcher, usage history, or device access. */
public final class ShortcutManager {
    public static final int FLAG_MATCH_DYNAMIC=1,FLAG_MATCH_PINNED=2,FLAG_MATCH_CACHED=4;
    public final Map<String,ShortcutInfo> targets=new LinkedHashMap<>();
    public final List<String> used=new ArrayList<>();
    public int writes,reads;
    public boolean limited,locked;

    private void readable(){if(locked)throw new IllegalStateException("locked");reads++;}
    public List<ShortcutInfo> getShortcuts(int flags){
        if(flags!=7)throw new AssertionError("missing visibility scope");
        readable();return List.copyOf(targets.values());
    }
    public List<ShortcutInfo> getDynamicShortcuts(){
        readable();return targets.values().stream().filter(s->s.dynamic).toList();
    }
    public List<ShortcutInfo> getPinnedShortcuts(){
        readable();return targets.values().stream().filter(s->s.pinned).toList();
    }
    public boolean addDynamicShortcuts(List<ShortcutInfo> items){
        if(limited)return false;
        for(var s:items){s.dynamic=true;targets.put(s.id,s);writes++;}
        return true;
    }
    public void disableShortcuts(List<String> ids,CharSequence message){
        for(String id:ids)targets.get(id).enabled=false;
    }
    public void removeDynamicShortcuts(List<String> ids){
        for(String id:ids){
            var s=targets.get(id);
            s.dynamic=false;
            if(!s.pinned)targets.remove(id);
        }
    }
    public void removeLongLivedShortcuts(List<String> ids){
        if(android.os.Build.VERSION.SDK_INT<30)throw new AssertionError("requires Android 11");
        removeDynamicShortcuts(ids);
    }
    public void reportShortcutUsed(String id){if(locked)throw new IllegalStateException("locked");used.add(id);}
}
