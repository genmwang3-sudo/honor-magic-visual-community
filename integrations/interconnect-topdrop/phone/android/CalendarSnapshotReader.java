package lab.magiccalendar;

import android.Manifest;
import android.content.ContentResolver;
import android.content.ContentUris;
import android.content.Context;
import android.content.pm.PackageManager;
import android.database.ContentObserver;
import android.database.Cursor;
import android.net.Uri;
import android.os.CancellationSignal;
import android.provider.CalendarContract;
import org.json.JSONArray;
import org.json.JSONObject;
import java.nio.charset.StandardCharsets;
import java.time.Instant;
import java.time.LocalDate;
import java.time.ZoneId;
import java.time.ZoneOffset;
import java.time.temporal.ChronoUnit;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashSet;
import java.util.List;
import java.util.Set;
import java.util.UUID;
import java.util.concurrent.atomic.AtomicBoolean;

/** Read-only core, API 26+. Not an Activity/APK. Call off the UI thread after user authorization.
 * The caller persists sourceId and reserves sequence before capture, and persists the exact
 * returned bytes until acknowledgment. Never substitute an empty snapshot for an exception.
 */
public final class CalendarSnapshotReader {
    private static final long DAY = 86_400_000L;
    private static final int MAX_ROWS = 10_000;
    private CalendarSnapshotReader() {}

    public static JSONArray listCalendars(Context context, CancellationSignal cancel) throws Exception {
        if (context.checkSelfPermission(Manifest.permission.READ_CALENDAR) != PackageManager.PERMISSION_GRANTED)
            throw new SecurityException("READ_CALENDAR is required");
        String[] projection = {CalendarContract.Calendars._ID, CalendarContract.Calendars.CALENDAR_DISPLAY_NAME, CalendarContract.Calendars.VISIBLE};
        JSONArray result = new JSONArray();
        try (Cursor cursor = context.getContentResolver().query(CalendarContract.Calendars.CONTENT_URI, projection, null, null, null, cancel)) {
            if (cursor == null) throw new IllegalStateException("Calendar provider returned null");
            while (cursor.moveToNext()) {
                cancel.throwIfCanceled();
                if (result.length() >= 64) throw new IllegalStateException("Too many calendars; explicit scope handling required");
                result.put(new JSONObject().put("id", Long.toString(cursor.getLong(0)))
                    .put("displayName", bounded(cursor.getString(1), 256)).put("visible", cursor.getInt(2) != 0));
            }
        }
        return result;
    }

    public static byte[] capture(Context context, UUID sourceId, long sequence, Set<Long> selected,
            LocalDate from, LocalDate toExclusive, ZoneId zone, CancellationSignal cancel) throws Exception {
        if (context.checkSelfPermission(Manifest.permission.READ_CALENDAR) != PackageManager.PERMISSION_GRANTED)
            throw new SecurityException("READ_CALENDAR is required");
        long days = ChronoUnit.DAYS.between(from, toExclusive);
        if (sequence < 1 || selected.isEmpty() || selected.size() > 64 || days < 1 || days > 180)
            throw new IllegalArgumentException("Invalid capture scope");
        ContentResolver resolver = context.getContentResolver();
        AtomicBoolean changed = new AtomicBoolean(false);
        ContentObserver observer = new ContentObserver(null) {
            @Override public void onChange(boolean selfChange) { changed.set(true); }
        };
        resolver.registerContentObserver(CalendarContract.CONTENT_URI, true, observer);
        try {
            JSONArray available = listCalendars(context, cancel), calendars = new JSONArray();
            Set<Long> found = new HashSet<>();
            for (int i=0; i<available.length(); i++) {
                JSONObject calendar = available.getJSONObject(i);
                long id = Long.parseLong(calendar.getString("id"));
                if (!selected.contains(id)) continue;
                // VISIBLE affects Instances generation. Never call a hidden calendar an empty success.
                if (!calendar.getBoolean("visible")) throw new IllegalStateException("Selected calendar is hidden");
                found.add(id);
                calendars.put(new JSONObject().put("id", Long.toString(id)).put("displayName", calendar.getString("displayName")));
            }
            if (!found.equals(selected)) throw new IllegalStateException("Selected calendar disappeared or is inaccessible");
            long begin = from.atStartOfDay(zone).toInstant().toEpochMilli();
            long end = toExclusive.atStartOfDay(zone).toInstant().toEpochMilli();
            // Padding lets UTC all-day dates be filtered separately from local timed-event boundaries.
            Uri.Builder uri = CalendarContract.Instances.CONTENT_URI.buildUpon();
            ContentUris.appendId(uri, begin - DAY); ContentUris.appendId(uri, end + DAY);
            List<Long> ids = new ArrayList<>(selected); Collections.sort(ids);
            String[] args = new String[ids.size()];
            for (int i=0; i<ids.size(); i++) args[i] = Long.toString(ids.get(i));
            String selection = CalendarContract.Instances.CALENDAR_ID + " IN (" + String.join(",", Collections.nCopies(ids.size(), "?")) + ")";
            String[] projection = {CalendarContract.Instances.EVENT_ID, CalendarContract.Instances.CALENDAR_ID,
                CalendarContract.Instances.TITLE, CalendarContract.Instances.BEGIN, CalendarContract.Instances.END,
                CalendarContract.Instances.ALL_DAY, CalendarContract.Instances.EVENT_LOCATION,
                CalendarContract.Instances.EVENT_TIMEZONE, CalendarContract.Instances.STATUS};
            JSONArray instances = new JSONArray(); Set<String> seen = new HashSet<>(); int scanned = 0;
            try (Cursor cursor = resolver.query(uri.build(), projection, selection, args, CalendarContract.Instances.BEGIN + " ASC", cancel)) {
                if (cursor == null) throw new IllegalStateException("Instances provider returned null");
                while (cursor.moveToNext()) {
                    cancel.throwIfCanceled();
                    if (++scanned > 20_000) throw new IllegalStateException("Provider scan limit; snapshot not complete");
                    if (!cursor.isNull(8) && cursor.getInt(8) == CalendarContract.Events.STATUS_CANCELED) continue;
                    long start = cursor.getLong(3), finish = cursor.getLong(4);
                    if (finish < start) throw new IllegalStateException("Invalid instance duration");
                    boolean allDay = cursor.getInt(5) != 0;
                    LocalDate startDate = Instant.ofEpochMilli(start).atZone(ZoneOffset.UTC).toLocalDate();
                    LocalDate endDate = Instant.ofEpochMilli(finish).atZone(ZoneOffset.UTC).toLocalDate();
                    boolean overlaps = allDay ? startDate.isBefore(toExclusive) && endDate.isAfter(from)
                        : (start == finish ? start >= begin && start < end : start < end && finish > begin);
                    if (!overlaps) continue;
                    if (allDay && (start != startDate.atStartOfDay(ZoneOffset.UTC).toInstant().toEpochMilli()
                        || finish != endDate.atStartOfDay(ZoneOffset.UTC).toInstant().toEpochMilli() || !endDate.isAfter(startDate)))
                        throw new IllegalStateException("Unsupported all-day representation; snapshot not complete");
                    if (instances.length() >= MAX_ROWS) throw new IllegalStateException("Row limit; snapshot not complete");
                    String eventId = Long.toString(cursor.getLong(0)), calendarId = Long.toString(cursor.getLong(1));
                    if (!seen.add(calendarId + "/" + eventId + "/" + start)) throw new IllegalStateException("Duplicate instance identity");
                    JSONObject event = new JSONObject().put("calendarId", calendarId).put("eventId", eventId)
                        .put("title", bounded(cursor.getString(2), 1024)).put("location", bounded(cursor.getString(6), 1024))
                        .put("eventTimeZone", bounded(cursor.getString(7), 100))
                        .put("beginEpochMs", start).put("endEpochMs", finish).put("allDay", allDay);
                    if (allDay) event.put("startDate", startDate.toString()).put("endDateExclusive", endDate.toString());
                    instances.put(event);
                }
            }
            // Best-effort invalidation, NOT a cross-provider database transaction guarantee.
            if (changed.get()) throw new IllegalStateException("Calendar changed during capture; retry later");
            if (context.checkSelfPermission(Manifest.permission.READ_CALENDAR) != PackageManager.PERMISSION_GRANTED)
                throw new SecurityException("Calendar permission was revoked");
            JSONObject window = new JSONObject().put("startDate", from.toString()).put("endDateExclusive", toExclusive.toString())
                .put("timeZone", zone.getId()).put("startEpochMs", begin).put("endEpochMs", end);
            JSONObject snapshot = new JSONObject().put("schemaVersion",1).put("sourceId",sourceId.toString())
                .put("snapshotId",UUID.randomUUID().toString()).put("sequence",sequence).put("generatedAtEpochMs",System.currentTimeMillis())
                .put("complete",true).put("truncated",false).put("window",window).put("calendars",calendars)
                .put("rowCount",instances.length()).put("instances",instances);
            byte[] bytes = snapshot.toString().getBytes(StandardCharsets.UTF_8);
            if (bytes.length > 2 * 1024 * 1024) throw new IllegalStateException("Payload exceeds limit; snapshot not complete");
            if (changed.get()) throw new IllegalStateException("Calendar changed during serialization; retry later");
            return bytes;
        } finally { resolver.unregisterContentObserver(observer); }
    }
    private static String bounded(String value, int limit) {
        String text = value == null ? "" : value;
        if (text.length() > limit) throw new IllegalStateException("Field exceeds protocol limit; no silent truncation");
        return text;
    }
}
