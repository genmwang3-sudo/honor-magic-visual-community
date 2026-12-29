package lab.magiccalendar;

import android.content.Context;
import android.content.Intent;
import android.content.pm.ShortcutInfo;
import android.content.pm.ShortcutManager;
import android.graphics.drawable.Icon;
import android.os.Build;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.security.GeneralSecurityException;
import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashSet;
import java.util.List;

/** One Android Sharing Shortcut per current pairing. The ID is a routing hint, never a grant. */
final class ComputerShareTarget {
    private static final String PREFIX = "computer-files-";
    private static final String CATEGORY = "lab.magiccalendar.category.COMPUTER_FILES";
    private final Context context;
    private String appliedBinding;

    ComputerShareTarget(Context context) { this.context = context; }

    // Don't publish a device name, network locator, credential or the internal binding itself.
    private static String idFor(String binding) {
        if (!PeerTrust.hex64(binding)) return "";
        try {
            byte[] key = ("android-share-v1\n" + binding).getBytes(StandardCharsets.US_ASCII);
            return PREFIX + PeerTrust.digest(key).substring(0, 32);
        } catch (GeneralSecurityException unavailable) {
            return "";
        }
    }

    static String selection(Intent intent) throws IOException {
        if (!intent.hasExtra(Intent.EXTRA_SHORTCUT_ID)) return null; // Regular app tile.
        String id = intent.getStringExtra(Intent.EXTRA_SHORTCUT_ID);
        if (id == null || !id.matches(PREFIX + "[0-9a-f]{32}"))
            throw new IOException("分享入口已失效，请在分享面板重新选择「互联」。");
        return id;
    }

    static boolean matches(String selection, String binding) {
        return selection == null || (!selection.isEmpty() && selection.equals(idFor(binding)));
    }

    // Called on SyncEngine's serial worker after a settled pairing change or cold restore.
    void update(String binding) {
        if (Build.VERSION.SDK_INT < 29 || binding.equals(appliedBinding)) return;
        appliedBinding = null;
        try {
            ShortcutManager manager = context.getSystemService(ShortcutManager.class);
            if (manager == null) return;
            String target = idFor(binding);
            List<ShortcutInfo> known;
            if (Build.VERSION.SDK_INT >= 30) {
                known = manager.getShortcuts(ShortcutManager.FLAG_MATCH_DYNAMIC
                        | ShortcutManager.FLAG_MATCH_PINNED | ShortcutManager.FLAG_MATCH_CACHED);
            } else {
                known = new ArrayList<>(manager.getDynamicShortcuts());
                known.addAll(manager.getPinnedShortcuts());
            }
            boolean active = false;
            LinkedHashSet<String> stale = new LinkedHashSet<>();
            for (ShortcutInfo info : known) {
                String id = info.getId();
                if (!id.startsWith(PREFIX)) continue;
                if (id.equals(target)) active |= info.isDynamic() && info.isEnabled();
                else if (info.isEnabled() || info.isDynamic()) stale.add(id);
            }
            if (!stale.isEmpty()) {
                List<String> ids = new ArrayList<>(stale);
                manager.disableShortcuts(ids, "电脑配对已更改，请重新选择「互联」。");
                if (Build.VERSION.SDK_INT >= 30) manager.removeLongLivedShortcuts(ids);
                else manager.removeDynamicShortcuts(ids);
            }
            if (!target.isEmpty() && !active) {
                // A launcher long-press has no shared content. It may only open the files tab.
                Intent files = new Intent(context, HomeActivity.class)
                        .setAction(Intent.ACTION_MAIN).putExtra("page", "files");
                ShortcutInfo.Builder shortcut = new ShortcutInfo.Builder(context, target)
                        .setShortLabel("互联 · 电脑").setLongLabel("互联 · 发到电脑")
                        .setIcon(Icon.createWithResource(context, context.getApplicationInfo().icon))
                        .setIntent(files).setCategories(Collections.singleton(CATEGORY)).setRank(0);
                if (Build.VERSION.SDK_INT >= 30) shortcut.setLongLived(true);
                if (!manager.addDynamicShortcuts(Collections.singletonList(shortcut.build()))) return;
            }
            appliedBinding = binding;
        } catch (RuntimeException unavailable) {
            // Locked profile, OEM restrictions or quota. Leave the ordinary app target usable.
        }
    }

    // One equivalent action per verified send, even for multiple attachments. Never republish here.
    static void sent(Context context, String binding) {
        if (Build.VERSION.SDK_INT < 29) return;
        try {
            ShortcutManager manager = context.getSystemService(ShortcutManager.class);
            if (manager == null) return;
            String id = idFor(binding);
            for (ShortcutInfo info : manager.getDynamicShortcuts()) {
                if (info.isEnabled() && info.getId().equals(id)) {
                    manager.reportShortcutUsed(id);
                    return;
                }
            }
        } catch (RuntimeException unavailable) {
            // An optional system suggestion must never turn a confirmed transfer into a failure.
        }
    }
}
