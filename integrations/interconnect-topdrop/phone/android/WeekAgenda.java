package lab.magiccalendar;

import org.json.JSONArray;
import org.json.JSONObject;
import java.nio.charset.StandardCharsets;
import java.time.Instant;
import java.time.LocalDate;
import java.time.ZoneId;
import java.time.format.DateTimeFormatter;
import java.util.ArrayList;
import java.util.Comparator;
import java.util.Collections;
import java.util.HashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;

/** Read-only projection of a calendar capture for the on-device week view. */
final class WeekAgenda {
    enum Category {
        COURSES("课程"), PERSONAL("个人日程"), ANNIVERSARY("生日与纪念日"),
        COUNTDOWN("倒数日"), OTHER("其他来源");
        final String label;
        Category(String label) { this.label = label; }

        // Match the receiver's calendar-source rules. Event titles are never used to classify.
        static Category fromCalendar(String name) {
            String lower = name.toLowerCase(Locale.ROOT);
            if (lower.matches(".*(?:课程|课表|timetable).*")) return COURSES;
            if (lower.matches(".*(?:birthday|anniversary|生日|纪念).*")) return ANNIVERSARY;
            if (lower.matches(".*(?:countdown|倒数|倒计时).*")) return COUNTDOWN;
            if (lower.matches("local account|本地日历|我的日历|个人日历")) return PERSONAL;
            return OTHER;
        }
    }

    static final class Event {
        final String title, source, location;
        final long begin, end;
        final LocalDate firstDay, lastDay;
        final boolean allDay;
        final Category category;

        Event(String title, String source, String location, long begin, long end,
                boolean allDay, LocalDate firstDay, LocalDate lastDay) {
            this.title = title.isEmpty() ? "未命名日程" : title;
            this.source = source.isEmpty() ? "未命名日历" : source;
            this.location = location;
            this.begin = begin;
            this.end = end;
            this.allDay = allDay;
            this.firstDay = firstDay;
            this.lastDay = lastDay;
            this.category = Category.fromCalendar(source);
        }

        boolean occursOn(LocalDate day) {
            return !day.isBefore(firstDay) && !day.isAfter(lastDay);
        }

        String timeOn(LocalDate day, ZoneId zone) {
            if (allDay) return "全天";
            DateTimeFormatter clock = DateTimeFormatter.ofPattern("HH:mm", Locale.ROOT);
            String from = day.isAfter(firstDay) ? "00:00" : clock.format(Instant.ofEpochMilli(begin).atZone(zone));
            if (begin == end) return from;
            long dayEnd = day.plusDays(1).atStartOfDay(zone).toInstant().toEpochMilli();
            String to = end >= dayEnd ? "24:00" : clock.format(Instant.ofEpochMilli(end).atZone(zone));
            return from + "–" + to;
        }

        String details(ZoneId zone) {
            if (allDay) return firstDay.equals(lastDay) ? firstDay + " 全天" : firstDay + " – " + lastDay + " 全天";
            DateTimeFormatter stamp = DateTimeFormatter.ofPattern("uuuu-MM-dd HH:mm", Locale.ROOT);
            String start = stamp.format(Instant.ofEpochMilli(begin).atZone(zone));
            return begin == end ? start : start + " – " + stamp.format(Instant.ofEpochMilli(end).atZone(zone));
        }
    }

    final List<Event> events;
    private WeekAgenda(List<Event> events) { this.events = events; }

    static LocalDate timedLastDay(long begin, long end, ZoneId zone) {
        return Instant.ofEpochMilli(end > begin ? end - 1 : begin).atZone(zone).toLocalDate();
    }

    static WeekAgenda parse(byte[] bytes, ZoneId zone) throws Exception {
        JSONObject snapshot = new JSONObject(new String(bytes, StandardCharsets.UTF_8));
        Map<String,String> sources = new HashMap<>();
        JSONArray calendars = snapshot.getJSONArray("calendars");
        for (int i = 0; i < calendars.length(); i++) {
            JSONObject calendar = calendars.getJSONObject(i);
            sources.put(calendar.getString("id"), calendar.getString("displayName"));
        }
        List<Event> events = new ArrayList<>();
        JSONArray instances = snapshot.getJSONArray("instances");
        for (int i = 0; i < instances.length(); i++) {
            JSONObject row = instances.getJSONObject(i);
            long begin = row.getLong("beginEpochMs"), end = row.getLong("endEpochMs");
            boolean allDay = row.getBoolean("allDay");
            LocalDate first = allDay ? LocalDate.parse(row.getString("startDate"))
                : Instant.ofEpochMilli(begin).atZone(zone).toLocalDate();
            LocalDate last = allDay ? LocalDate.parse(row.getString("endDateExclusive")).minusDays(1)
                : timedLastDay(begin, end, zone);
            events.add(new Event(row.getString("title"), sources.getOrDefault(row.getString("calendarId"), ""),
                row.getString("location"), begin, end, allDay, first, last));
        }
        events.sort(Comparator.comparing((Event e) -> !e.allDay).thenComparingLong(e -> e.begin));
        return new WeekAgenda(Collections.unmodifiableList(events));
    }
}
