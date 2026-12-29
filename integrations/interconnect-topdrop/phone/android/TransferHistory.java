package lab.magiccalendar;

import android.util.Log;
import org.json.JSONArray;
import org.json.JSONObject;
import java.nio.charset.StandardCharsets;

/** A small, worker-owned list of files whose transfer was verified. */
final class TransferHistory {
    private static final int LIMIT = 40;
    private static final String FILE = "file-history-v1.json";
    private final PrivateStore store;
    private JSONArray entries = new JSONArray();
    private String published = "[]";

    TransferHistory(PrivateStore store) { this.store = store; }

    void load() {
        try {
            byte[] saved = store.read(FILE);
            if (saved != null) {
                entries = new JSONArray(new String(saved, StandardCharsets.UTF_8));
                published = entries.toString();
            }
        } catch (Exception failure) {
            Log.w("TransferHistory", "Could not load file history", failure);
        }
    }

    void record(JSONObject job, String direction) {
        if (job == null || !job.optBoolean("complete")) return;
        try {
            String id = job.getString("transferId");
            for (int i = 0; i < entries.length(); i++) {
                JSONObject row = entries.optJSONObject(i);
                if (row != null && id.equals(row.optString("id")) && direction.equals(row.optString("direction"))) return;
            }
            JSONObject row = new JSONObject().put("id", id).put("direction", direction)
                .put("name", job.getString("name")).put("size", job.getLong("size"))
                .put("completedAt", job.optLong("completedAt", 0));
            JSONArray next = new JSONArray().put(row);
            for (int i = 0; i < entries.length() && next.length() < LIMIT; i++) {
                JSONObject previous = entries.optJSONObject(i);
                if (previous != null) next.put(previous);
            }
            String snapshot = next.toString();
            store.write(FILE, snapshot.getBytes(StandardCharsets.UTF_8));
            entries = next;
            published = snapshot;
        } catch (Exception failure) {
            // History is ancillary, so a write failure never changes a successful transfer into a retry.
            Log.w("TransferHistory", "Could not record completed transfer", failure);
        }
    }

    String snapshot() { return published; }
}
