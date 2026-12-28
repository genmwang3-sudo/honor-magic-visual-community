package lab.magiccalendar;

import android.Manifest;
import android.content.pm.PackageManager;
import android.os.CancellationSignal;
import android.view.Gravity;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;
import java.time.DayOfWeek;
import java.time.LocalDate;
import java.time.ZoneId;
import java.time.format.DateTimeFormatter;
import java.time.temporal.TemporalAdjusters;
import java.util.ArrayList;
import java.util.EnumMap;
import java.util.List;
import java.util.Locale;
import java.util.Set;

/** Draws a selected week using the same authorized calendar sources as synchronization. */
final class WeekPanel {
    private static final String WEEKDAYS = "一二三四五六日";
    private static final int PAGE_SIZE = 24;
    private static final DateTimeFormatter DATE = DateTimeFormatter.ofPattern("M月d日", Locale.CHINA);
    private final HomeActivity host;
    private final MagicUi ui;
    private final SyncEngine engine;
    private final Runnable requestPermission, manageCalendars;
    private final LinearLayout days, rows;
    private final TextView range;
    private final Button categoryButton;
    private LocalDate selectedDay = LocalDate.now();
    private ZoneId zone = ZoneId.systemDefault();
    private Set<String> calendars;
    private WeekAgenda agenda;
    private WeekAgenda.Category category;
    private CancellationSignal request;
    private boolean invalidated = true;
    private int limit = PAGE_SIZE;
    private String status = "";

    WeekPanel(HomeActivity host, MagicUi ui, SyncEngine engine, LinearLayout content,
            Runnable requestPermission, Runnable manageCalendars) {
        this.host = host;
        this.ui = ui;
        this.engine = engine;
        this.requestPermission = requestPermission;
        this.manageCalendars = manageCalendars;

        LinearLayout datePanel = ui.card(content, false);
        LinearLayout nav = new LinearLayout(host);
        nav.setGravity(Gravity.CENTER_VERTICAL);
        range = ui.text(null, "", 15, true, ui.ink);
        nav.addView(range, new LinearLayout.LayoutParams(0, -2, 1));
        nav.addView(navButton("‹", "上一周", () -> selectWeek(selectedDay.minusWeeks(1))));
        nav.addView(navButton("本周", "本周", () -> selectWeek(LocalDate.now())));
        nav.addView(navButton("›", "下一周", () -> selectWeek(selectedDay.plusWeeks(1))));
        datePanel.addView(nav);
        ui.space(datePanel, 8);
        days = new LinearLayout(host);
        datePanel.addView(days);

        LinearLayout list = ui.card(content, false);
        ui.title(list, "calendar_days", "当日日程");
        rows = ui.column();
        list.addView(rows);

        LinearLayout controls = ui.compactCard(content);
        ui.actionRow(controls, "sync", "刷新日程", "", this::reload);
        ui.divider(controls);
        categoryButton = ui.actionRow(controls, "sliders_horizontal", "全部类别", "", this::chooseCategory);
        renderDates();
    }

    private Button navButton(String label, String description, Runnable action) {
        Button button = ui.button(null, label, false, action);
        button.setContentDescription(description);
        button.setMinWidth(ui.dp(48));
        button.setMinimumWidth(ui.dp(48));
        button.setPadding(ui.dp(9), 0, ui.dp(9), 0);
        LinearLayout.LayoutParams spacing = new LinearLayout.LayoutParams(-2, -2);
        spacing.setMarginStart(ui.dp(4));
        button.setLayoutParams(spacing);
        return button;
    }

    private LocalDate monday() {
        return selectedDay.with(TemporalAdjusters.previousOrSame(DayOfWeek.MONDAY));
    }

    void bind(Set<String> selectedCalendars) {
        if (invalidated || !selectedCalendars.equals(calendars)) {
            calendars = selectedCalendars;
            reload();
        }
    }

    void stop() {
        cancelRequest();
        invalidated = true;
    }

    private void cancelRequest() {
        if (request == null) return;
        request.cancel();
        request = null;
    }

    private void selectWeek(LocalDate date) {
        LocalDate previousStart = monday();
        selectedDay = date;
        limit = PAGE_SIZE;
        renderDates();
        if (!previousStart.equals(monday()) || invalidated) reload();
        else renderAgenda();
    }

    void reload() {
        cancelRequest();
        invalidated = false;
        agenda = null;
        limit = PAGE_SIZE;
        zone = ZoneId.systemDefault();
        if (!hasCalendarAccess()) {
            status = "日历权限未开启";
        } else if (calendars == null || calendars.isEmpty()) {
            status = "尚未选择日历";
        } else {
            status = "正在读取日程…";
            CancellationSignal token = new CancellationSignal();
            request = token;
            engine.readWeek(calendars, monday(), zone, token, (result, message) -> {
                if (request != token) return;
                request = null;
                agenda = result;
                status = message == null ? "" : message;
                renderAgenda();
            });
        }
        renderAgenda();
    }

    private boolean hasCalendarAccess() {
        return host.checkSelfPermission(Manifest.permission.READ_CALENDAR) == PackageManager.PERMISSION_GRANTED;
    }

    private void renderDates() {
        LocalDate start = monday();
        LocalDate end = start.plusDays(6);
        range.setText(start.getMonth() == end.getMonth()
            ? start.getMonthValue() + "月" + start.getDayOfMonth() + "–" + end.getDayOfMonth() + "日"
            : DATE.format(start) + " – " + DATE.format(end));
        days.removeAllViews();
        for (int i = 0; i < 7; i++) {
            LocalDate date = start.plusDays(i);
            String weekday = WEEKDAYS.substring(i, i + 1);
            Button day = ui.button(null, weekday + "\n" + date.getDayOfMonth(), date.equals(selectedDay), () -> selectWeek(date));
            day.setContentDescription(DATE.format(date) + " 周" + weekday);
            day.setSelected(date.equals(selectedDay));
            day.setTextSize(12);
            day.setMinWidth(0);
            day.setMinimumWidth(0);
            day.setPadding(0, ui.dp(6), 0, ui.dp(6));
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, -2, 1);
            if (i > 0) lp.setMarginStart(ui.dp(3));
            days.addView(day, lp);
        }
    }

    private void chooseCategory() {
        GlassDialog dialog = ui.dialog().setTitle("日程分类");
        dialog.item((category == null ? "✓  " : "") + "全部类别", (d, w) -> setCategory(null), 0);
        for (WeekAgenda.Category choice : WeekAgenda.Category.values()) {
            dialog.item((category == choice ? "✓  " : "") + choice.label, (d, w) -> setCategory(choice), choice.ordinal() + 1);
        }
        dialog.show();
    }

    private void setCategory(WeekAgenda.Category value) {
        category = value;
        categoryButton.setText(value == null ? "全部类别" : value.label);
        limit = PAGE_SIZE;
        renderAgenda();
    }

    private void renderAgenda() {
        rows.removeAllViews();
        if (agenda == null) {
            ui.status(rows, status);
            if (!hasCalendarAccess()) ui.button(rows, "授权日历", false, requestPermission);
            else if (calendars != null && calendars.isEmpty()) ui.button(rows, "管理日历", false, manageCalendars);
        } else {
            EnumMap<WeekAgenda.Category,List<WeekAgenda.Event>> groups = new EnumMap<>(WeekAgenda.Category.class);
            int total = 0;
            for (WeekAgenda.Event event : agenda.events) {
                if ((category == null || category == event.category) && event.occursOn(selectedDay)) {
                    groups.computeIfAbsent(event.category, ignored -> new ArrayList<>()).add(event);
                    total++;
                }
            }
            if (total == 0) ui.status(rows, "当日暂无日程");
            int shown = 0;
            for (WeekAgenda.Category key : WeekAgenda.Category.values()) {
                List<WeekAgenda.Event> items = groups.get(key);
                if (items == null || shown >= limit) continue;
                if (shown > 0) ui.space(rows, MagicUi.PANEL_GAP);
                ui.text(rows, key.label + " · " + items.size(), 14, true, ui.muted);
                for (WeekAgenda.Event event : items) {
                    if (shown >= limit) break;
                    if (event != items.get(0)) ui.divider(rows);
                    ui.actionRow(rows, null, event.title, event.timeOn(selectedDay, zone) + " · " + event.source,
                        () -> showDetails(event));
                    shown++;
                }
            }
            if (shown < total) ui.button(rows, "显示更多 · " + (total-shown) + " 项", false, () -> {
                limit += PAGE_SIZE;
                renderAgenda();
            });
        }
        host.refreshGlass();
    }

    private void showDetails(WeekAgenda.Event event) {
        String details = event.details(zone) + "\n" + event.category.label + " · " + event.source;
        if (!event.location.isEmpty()) details += "\n" + event.location;
        ui.dialog().setTitle(event.title).setMessage(details).setPositiveButton("关闭", null).show();
    }
}
