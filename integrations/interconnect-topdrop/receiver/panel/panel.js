"use strict";

const byId = id => document.getElementById(id);
const root = document.documentElement;
const view = byId("view-content");
const actions = byId("page-actions");
const dialog = byId("detail-dialog");
const sections = {
  files: ["文件互传", "arrow-down-up"],
  calendar: ["日程同步", "calendar-days"],
  notifications: ["消息通知", "bell"],
  phone: ["电话", "phone"],
  input: ["键鼠共享", "keyboard"],
  cast: ["投屏", "cast"],
  devices: ["我的设备", "smartphone"]
};
const filters = {
  courses: "课程", personal: "个人日程", anniversary: "生日与纪念日", countdown: "倒数日", other: "其他来源"
};
const defaults = { paired: false, files: [], notifications: { entries: [], enabled: false }, cast: {} };
const restore = (key, fallback) => {
  try { return localStorage.getItem("interconnect." + key) ?? fallback; } catch { return fallback; }
};
const remember = (key, value) => {
  try { localStorage.setItem("interconnect." + key, value); } catch {}
};
const escape = value => String(value ?? "").replace(/[&<>"']/g, ch => ({"&":"&amp;","<":"&lt;",">":"&gt;",'"':"&quot;","'":"&#39;"}[ch]));
const icon = name => '<img class="glyph" src="/icons/' + name + '.svg" alt="">';
const text = (value, classes = "") => '<span class="truncate ' + classes + '" title="' + escape(value) + '">' + escape(value) + "</span>";
const button = (command, glyph, label, type = "secondary", disabled = false) =>
  '<button type="button" class="control ' + type + '" data-command="' + command + '" aria-label="' + escape(label) + '"'
    + (disabled ? " disabled" : "") + ">" + icon(glyph) + '<span class="button-label">' + escape(label) + "</span></button>";
const countSize = bytes => bytes >= 1024 ** 3 ? (bytes / 1024 ** 3).toFixed(2) + " GiB"
  : bytes >= 1024 ** 2 ? (bytes / 1024 ** 2).toFixed(1) + " MiB"
  : bytes >= 1024 ? (bytes / 1024).toFixed(1) + " KiB" : bytes + " B";
const stamp = when => when == null ? "—" : new Date(when).toLocaleString("zh-CN", {
  month: "2-digit", day: "2-digit", hour: "2-digit", minute: "2-digit", hour12: false
});
const empty = (glyph, label) => '<div class="empty">' + icon(glyph) + "<span>" + escape(label) + "</span></div>";
const row = cells => '<div class="row">' + cells + "</div>";
const toolbar = children => '<div class="toolbar">' + children + "</div>";
const tabs = (choices, selected, key) => '<div class="tabs">' + choices.map(([id, label]) =>
  '<button type="button" class="tab" data-' + key + '="' + id + '" aria-pressed="' + (id === selected) + '">' + label + "</button>").join("") + "</div>";

let current = "files";
let state = defaults;
let agenda = null;
let agendaLoaded = null;
let connected = false, refreshing = false, uploading = false;
let direction = "all", phone = "call", category = "all";
let day = localDate();
let castFeed, castTimer = 0, refreshTimer = 0, readingCast = false;
let noticeTimer = 0;
const historyNames = {files:"文件传输", notifications:"消息通知", call:"来电提醒", sms:"短信提醒"};

function localDate(instant = Date.now(), timeZone) {
  const parts = new Intl.DateTimeFormat("en-CA", { timeZone, year:"numeric", month:"2-digit", day:"2-digit" }).formatToParts(instant);
  const d = Object.fromEntries(parts.map(part => [part.type, part.value]));
  return d.year + "-" + d.month + "-" + d.day;
}
const DAY = 86400000;
const shiftDay = (value, offset) => new Date(Date.parse(value) + offset * DAY).toISOString().slice(0, 10);

function setView(content, controls = "") {
  const oldScroll = view.querySelector(".live-rows")?.scrollTop ?? 0;
  view.className = "view " + current;
  actions.innerHTML = controls;
  view.innerHTML = content;
  const list = view.querySelector(".live-rows");
  if (list) list.scrollTop = oldScroll;
}
function table(labels, content, fallback, historyAction = "") {
  return '<div class="table-head">' + labels.map(label => Array.isArray(label)
    ? '<span class="' + label[1] + '">' + label[0] + "</span>" : "<span>" + label + "</span>").join("")
    + historyAction + '</div><div class="row-space live-rows">' + (content || fallback) + "</div>";
}
function footer(left, right) {
  return '<div class="row-footer"><span class="truncate">' + escape(left) + "</span>" + (right || "") + "</div>";
}

function historyRow(scope, key, label) {
  const name = "删除" + historyNames[scope] + "记录 · " + label;
  return '<button class="icon-button history-delete" type="button" data-history-scope="' + scope
    + '" data-history-key="' + escape(key) + '" aria-label="' + escape(name) + '" title="删除记录">' + icon("trash") + "</button>";
}
function historyClear(scope, enabled) {
  return '<button class="history-clear" type="button" data-clear-history="' + scope + '" aria-label="清除全部'
    + historyNames[scope] + '记录" title="全部清除"' + (enabled ? "" : " disabled") + ">"
    + icon("trash") + "<span>全部清除</span></button>";
}

function renderFiles() {
  const visible = state.files.filter(item => direction === "all" || item.direction === direction);
  const statusName = { offered:"已提供", complete:"已接收", transferring:"接收中", interrupted:"待继续", confirmation_unknown:"保存确认未知", not_saved:"未保存" };
  const outcomeName = { confirmed:"已接收", unknown:"保存确认未知", not_saved:"未保存" };
  const batch = visible.find(item => item.batchOutcome === "partial" || item.batchOutcome === "unknown");
  const list = visible.map(item => {
    const received = item.direction === "incoming";
    const progress = item.bytes ? Math.min(100, Math.round(item.offset * 100 / item.bytes)) : 100;
    const displayStatus = item.outcome === "unknown" ? "confirmation_unknown" : item.outcome === "not_saved" ? "not_saved" : item.outcome === "confirmed" ? "complete" : item.status;
    const status = outcomeName[item.outcome] || (item.status === "transferring" || item.status === "interrupted" ? statusName[item.status] + " " + progress + "%" : statusName[item.status]) || "状态未知";
    return row('<span class="row-name">' + icon("file") + text(item.name) + "</span>"
      + text(countSize(item.bytes), "numeric file-size") + text(received ? "接收" : "发送", "quiet file-direction")
      + '<span class="row-state truncate" data-status="' + escape(displayStatus) + '">' + status + "</span>"
      + text(stamp(item.at), "numeric quiet") + historyRow("files",item.direction + ":" + item.id,item.name));
  }).join("");
  setView(toolbar(tabs([["all","全部"],["outgoing","发送"],["incoming","接收"]],direction,"direction"))
    + table(["文件",["大小","file-size"],["方向","file-direction"],"状态","时间"],list,
      empty("file",state.paired ? "暂无传输" : "等待配对"),historyClear("files",state.files.length > 0))
    + footer(visible.length + " 个文件" + (batch ? " · " + batch.batchMessage : "")), button("downloads","folder-open","下载") + button("offer","plus",uploading ? "正在提供…" : "发送文件","primary",!state.paired || uploading));
}

function renderCalendar() {
  if (!agenda) {
    setView(empty("calendar-days", state.paired ? "等待手机同步日程" : "等待配对"),
      button("refresh-agenda","refresh-cw","刷新日程","secondary",!state.paired));
    return;
  }
  const sunday = new Date(day + "T00:00:00Z").getUTCDay();
  const monday = shiftDay(day,-(sunday + 6) % 7);
  const dates = Array.from({length:7},(_, index) => shiftDay(monday,index));
  const names = ["周一","周二","周三","周四","周五","周六","周日"];
  const options = [["all","全部类别"],...Object.entries(filters)].map(([id,label]) =>
    '<option value="' + id + '"' + (id === category ? " selected" : "") + ">" + label + "</option>").join("");
  const weekdays = '<div class="week">' + dates.map((date,index) =>
    '<button class="day" type="button" data-day="' + date + '" aria-pressed="' + (date === day) + '"><span>' + names[index]
      + "</span><b>" + Number(date.slice(-2)) + "</b></button>").join("") + "</div>";
  const entries = agenda.items.filter(item => item.date <= day && item.lastDate >= day && (category === "all" || item.category === category));
  const inRange = agenda.window.startDate <= day && day < agenda.window.endDateExclusive;
  const rows = entries.map((item,index) => row(text(eventTime(item), "quiet numeric") + '<span class="row-name">' + text(item.text || "未命名日程") + "</span>"
    + text(filters[item.category]) + text(item.calendarName, "event-source quiet")
    + '<button class="icon-button row-end" type="button" data-event="' + index + '" aria-label="日程详情">' + icon("chevron-right") + "</button>")).join("");
  setView(toolbar('<div class="week-nav">' + button("prev","chevron-left","上一周")
    + text(day.slice(0,7)) + button("today","calendar-days","本周") + button("next","chevron-right","下一周") + "</div>"
    + '<select class="option" aria-label="日程分类" id="category">' + options + "</select>")
    + weekdays + table(["时间","日程","分类","来源",""],rows,empty("calendar-days",inRange ? "当日暂无日程" : "超出同步范围"))
    + footer(entries.length + " 项 · " + stamp(agenda.receivedAtEpochMs)),
    button("refresh-agenda","refresh-cw","刷新日程"));
  view.querySelectorAll("[data-event]").forEach(el => el.addEventListener("click",() => {
    const item = entries[Number(el.dataset.event)];
    details(item.text || "未命名日程","calendar-days",[
      ["时间",item.allDay ? item.date + (item.date === item.lastDate ? " 全天" : " – " + item.lastDate) : eventTime(item)],
      ["分类",filters[item.category]],["日历",item.calendarName],...(item.location ? [["地点",item.location]] : [])
    ]);
  }));
}
function eventTime(item) {
  if (item.allDay) return "全天";
  const format = new Intl.DateTimeFormat("zh-CN",{hour:"2-digit",minute:"2-digit",hourCycle:"h23",timeZone:agenda.window.timeZone});
  return format.format(item.beginEpochMs) + (item.beginEpochMs === item.endEpochMs ? "" : "–" + format.format(item.endEpochMs));
}
function renderAlerts() {
  const data = state.notifications;
  const scope = current === "phone" ? phone : "notifications";
  const entries = scope === "notifications" ? data.entries : data.entries.filter(item => item.kind === scope);
  const list = entries.map(item => row('<span class="row-name">' + icon(item.kind === "sms" ? "message-square-text" : item.kind === "call" ? "phone" : "bell")
    + text(item.title || item.app) + "</span>" + text(item.summary || item.app, "quiet") + text(stamp(item.at), "numeric quiet")
    + historyRow(scope,item.id + ":" + item.at,item.title || item.app))).join("");
  const control = current === "phone" ? tabs([["call","来电提醒"],["sms","短信提醒"]],phone,"phone")
    : '<span class="toolbar-label">' + (data.enabled ? "镜像已启用" : "等待手机启用") + "</span>";
  setView(toolbar(control) + table(["通知","摘要","时间"],list,empty("bell",data.enabled ? "暂无通知" : "等待手机开启通知镜像"),
    historyClear(scope,entries.length > 0))
    + footer(entries.length + " 条 · " + stamp(data.receivedAt)), button("refresh","refresh-cw","刷新"));
}
function renderDevices() {
  const name = state.device?.model || "—";
  const bindings = [
    ["电脑地址", (state.host || "—") + (state.port ? ":" + state.port : ""), "monitor"],
    ["手机", name, "smartphone"],
    ["最近通信", stamp(state.lastContact), "clock-3"],
    ["文件协议", state.streamEnabled ? "流式优先" : "兼容分块", "arrow-down-up"],
    ["接收位置", "下载", "folder-open"]
  ];
  setView(table(["项目","当前状态",""],bindings.map(([name,value,glyph]) =>
    row('<span class="row-name">' + icon(glyph) + text(name) + "</span>" + text(value) + "<span></span>")).join(""),""),
    button("android-download","download","下载手机端") + (state.paired ? button("unpair","lock","解除配对","danger") : "") + button("pair","qr-code","扫码配对","primary"));
}
function renderInput() {
  setView(empty("keyboard",state.cast.control ? "在独立窗口中控制手机" : "在手机「键鼠共享」中允许控制"),
    button("open-cast","external-link","独立窗口"));
}
function renderCast() {
  const video = '<div class="live-cast"><img id="cast-frame" alt="手机投屏画面" hidden>'
    + '<div id="cast-empty" class="empty">' + icon("cast") + "<span>在手机上开始投屏</span></div></div>";
  setView(video,button("open-cast","external-link","独立窗口") + button("stop-cast","x","停止投屏","secondary",!state.cast.active));
  castFeed = new CastFeed(byId("cast-frame"),byId("cast-empty"),byId("cast-empty").lastElementChild);
  if (!document.hidden) castFeed.update(state.cast);
}

const renderers = {files:renderFiles,calendar:renderCalendar,notifications:renderAlerts,phone:renderAlerts,input:renderInput,cast:renderCast,devices:renderDevices};
function render() {
  const [title,glyph] = sections[current];
  byId("page-title").textContent = title;
  byId("page-icon").src = "/icons/" + glyph + ".svg";
  byId("device-name").textContent = state.device?.model || "我的设备";
  const status = byId("connection-status");
  status.textContent = connected ? state.listening === false ? "等待局域网恢复" : state.connected ? "已连接" : state.paired ? "已配对 · 未连接" : "未配对" : "接收端离线";
  status.dataset.state = connected && state.connected ? "connected" : "offline";
  for (const el of byId("navigation").children) {
    if (el.dataset.view === current) el.setAttribute("aria-current","page");
    else el.removeAttribute("aria-current");
  }
  if (current === "cast" && byId("cast-frame")) {
    actions.querySelector('[data-command="stop-cast"]').disabled = !state.cast.active;
    if (!document.hidden) castFeed.update(state.cast);
  } else renderers[current]();
}

async function api(path, data) {
  const options = { cache:"no-store", signal:AbortSignal.timeout(data?.file ? 7_200_000 : 5000) };
  if (data) {
    options.method = "POST";
    options.headers = { "X-Interconnect-UI":"1" };
    if (data.file) {
      options.headers["Content-Type"] = "application/octet-stream";
      options.headers["X-File-Name"] = encodeURIComponent(data.file.name);
      options.body = data.file;
    } else if (data.json) {
      options.headers["Content-Type"] = "application/json";
      options.body = JSON.stringify(data.json);
    }
  }
  const response = await fetch(path,options);
  if (!response.ok) {
    let error = "";
    try { error = (await response.json()).error; } catch {}
    throw Error(({pair_phone_first:"请先配对手机",invalid_filename:"此文件名无法保存到 Windows",
      invalid_file_size:"单文件上限为 10 GiB",insufficient_disk_space:"电脑空间不足",session_storage_limit:"接收端缓存已满",
      authorization_revoked:"配对授权已变化",offer_in_progress:"有文件正在准备",history_record_not_found:"记录已移除",
      history_unavailable:"暂时无法保存记录变更",cast_window_unavailable:"独立投屏窗口不可用，请用完整安装包修复。仍可在网页中投屏。"})[error] || "接收端暂不可用");
  }
  return response.json();
}

async function refresh(force = false) {
  if (refreshing) return;
  refreshing = true;
  try {
    const next = await api("/api/state");
    const changed = JSON.stringify(next) !== JSON.stringify(state) || !connected || force;
    if (dialog.open && dialog.querySelector(".live-pair-qr") &&
        (next.listening === false || next.host !== state.host || next.port !== state.port)) {
      dialog.close();
      toast(next.listening === false ? "局域网已断开，二维码暂不可用" : "网络已切换，请重新打开二维码");
    }
    state = next;
    connected = true;
    if (!state.paired) { agenda = null; agendaLoaded = null; }
    if (current === "calendar" && state.agendaReceivedAt && (force || state.agendaReceivedAt !== agendaLoaded)) {
      const result = await api("/api/agenda");
      const first = !agenda;
      agenda = result.agenda;
      agendaLoaded = agenda?.receivedAtEpochMs;
      if (first && agenda) day = localDate(Date.now(),agenda.window.timeZone);
    }
    if (changed) render();
  } catch {
    if (connected || force) { connected = false; state = defaults; agenda = null; agendaLoaded = null; render(); }
  } finally { refreshing = false; }
}

function toast(value) {
  const el = byId("toast");
  el.textContent = value;
  el.hidden = false;
  clearTimeout(noticeTimer);
  noticeTimer = setTimeout(() => { el.hidden = true; },2800);
}
function details(title,glyph,entries,controls) {
  dialog.innerHTML = '<div class="dialog-head"><h2 id="dialog-title">' + icon(glyph) + escape(title) + "</h2>"
    + '<button class="icon-button" type="button" aria-label="关闭" data-command="close">' + icon("x") + "</button></div>"
    + '<div class="dialog-content">' + entries.map(([label,value]) => '<div class="detail-row">' + text(label,"quiet") + text(value) + "</div>").join("")
    + (controls || "") + "</div>";
  if (!dialog.open) dialog.showModal();
}
function navigate(next) {
  if (!Object.hasOwn(sections,next)) return;
  if (current === "cast" && next !== "cast") { castFeed?.reset(); castFeed = null; }
  current = next;
  render();
  refresh(true);
  schedule();
}
async function offer(files) {
  if (!files.length || !state.paired || uploading) return;
  uploading = true;
  direction = "outgoing";
  render();
  let sent = 0;
  try {
    for (const file of files) { await api("/api/files",{file}); sent++; }
    toast("已提供 " + sent + " 个文件");
  } catch (error) { toast((sent ? "已提供 " + sent + " 个 · " : "") + error.message); }
  finally { uploading = false; await refresh(true); render(); }
}
async function removeHistory(request) {
  try {
    const result = await api("/api/history/remove",{json:request});
    if (request.all) dialog.close();
    await refresh(true);
    toast("已删除 " + result.removed + " 条记录");
  } catch (error) {
    toast(error.message);
    await refresh(true);
  }
}
function confirmClearHistory(scope) {
  details("清除全部" + historyNames[scope] + "记录","trash",[],
    '<div class="dialog-actions">' + button("close","x","取消")
      + '<button class="control danger" type="button" data-confirm-clear="' + scope + '">全部清除</button></div>');
}
async function command(name) {
  try {
    switch (name) {
      case "offer": byId("file-input").click(); break;
      case "downloads": await api("/api/downloads/open",{}); break;
      case "refresh":
      case "refresh-agenda": await refresh(true); break;
      case "prev": day = shiftDay(day,-7); render(); break;
      case "next": day = shiftDay(day,7); render(); break;
      case "today": day = localDate(Date.now(),agenda?.window.timeZone); render(); break;
      case "android-download": {
        const pkg = await api("/api/android");
        const qr = pkg.phoneAvailable ? '<img class="live-pair-qr" src="/api/android-download-qr.png" alt="用手机相机扫码下载互联">' : "";
        details("下载互联 Android 版","smartphone",pkg.phoneAvailable ? [] : [["局域网","等待连接"]],
          qr + '<a class="control secondary" href="/api/android-apk" download="hulian.apk">' + icon("download") + '保存 APK</a>');
        break;
      }
      case "pair": {
        const fresh = await api("/api/state");
        if (fresh.listening === false) { toast("等待局域网恢复后再配对"); break; }
        if (fresh.pairingExpires <= Date.now()) await api("/api/pairing/refresh",{});
        const pairedState = await api("/api/state");
        details("扫二维码配对","qr-code",[["有效至",stamp(pairedState.pairingExpires)]],
          '<img class="live-pair-qr" src="/api/pairing-qr.png?rev=' + pairedState.pairingExpires + '" alt="配对二维码">'
          + button("rotate-pair","refresh-cw","刷新配对码"));
        break;
      }
      case "rotate-pair": await api("/api/pairing/refresh",{}); await command("pair"); break;
      case "unpair": details("解除配对","lock",[["手机",state.device?.model]],
        button("confirm-unpair","lock","确认解除","danger")); break;
      case "confirm-unpair": await api("/api/pairing/revoke",{}); dialog.close(); await refresh(true); break;
      case "stop-cast": await api("/api/cast/stop",{}); await refresh(true); break;
      case "open-cast": await api("/api/cast/window",{}); break;
      case "close": dialog.close(); break;
    }
  } catch (error) { toast(error.message); }
}

byId("navigation").innerHTML = Object.entries(sections).map(([id,[title,glyph]]) => '<button type="button" class="nav-item" data-view="'
  + id + '" title="' + title + '" aria-label="' + title + '">' + icon(glyph) + '<span class="nav-label">' + title + "</span></button>").join("");
document.addEventListener("click", event => {
  const element = event.target.closest("button");
  if (!element || element.disabled) return;
  const data = element.dataset;
  if (data.view) navigate(data.view);
  else if (data.command) void command(data.command);
  else if (data.clearHistory) confirmClearHistory(data.clearHistory);
  else if (data.confirmClear) void removeHistory({scope:data.confirmClear,all:true});
  else if (data.historyScope) void removeHistory({scope:data.historyScope,key:data.historyKey});
  else if (data.direction) { direction = data.direction; render(); }
  else if (data.phone) { phone = data.phone; render(); }
  else if (data.day) { day = data.day; render(); }
});
view.addEventListener("change", event => {
  if (event.target.id === "category" && (event.target.value === "all" || Object.hasOwn(filters,event.target.value))) {
    category = event.target.value;
    render();
  }
});
byId("file-input").addEventListener("change",event => {
  void offer([...event.target.files]);
  event.target.value = "";
});
view.addEventListener("dragover",event => {
  if (current === "files" && state.paired && event.dataTransfer.types.includes("Files")) {
    event.preventDefault();
    view.classList.add("dragging");
  }
});
view.addEventListener("dragleave",event => { if (!view.contains(event.relatedTarget)) view.classList.remove("dragging"); });
view.addEventListener("drop",event => {
  if (current !== "files") return;
  event.preventDefault();
  view.classList.remove("dragging");
  void offer([...event.dataTransfer.files]);
});

const rail = byId("sidebar"), slider = byId("sidebar-splitter"), shell = rail.parentElement, theme = byId("theme");
let railWidth = Number(restore("rail",220));
function width(value) {
  railWidth = Math.min(Math.max(50, value), 340, Math.max(50, shell.clientWidth - 260));
  shell.style.setProperty("--rail-width",railWidth + "px");
  rail.toggleAttribute("data-compact",railWidth < 112);
  slider.setAttribute("aria-valuenow",String(Math.round(railWidth)));
}
width(Number.isFinite(railWidth) ? railWidth : 220);
window.addEventListener("resize",() => width(railWidth));
slider.addEventListener("pointerdown",event => {
  event.preventDefault(); slider.setPointerCapture(event.pointerId); shell.setAttribute("data-resizing","");
});
slider.addEventListener("pointermove",event => {
  if (slider.hasPointerCapture(event.pointerId)) width(event.clientX-shell.getBoundingClientRect().left);
});
slider.addEventListener("lostpointercapture",() => { shell.removeAttribute("data-resizing"); remember("rail",railWidth); });
slider.addEventListener("keydown",event => {
  const values = {ArrowLeft:railWidth-12,ArrowRight:railWidth+12,Home:50,End:340};
  if (!Object.hasOwn(values,event.key)) return;
  event.preventDefault(); width(values[event.key]); remember("rail",railWidth);
});
function drawTheme() {
  const dark = root.dataset.theme === "dark" || (!root.dataset.theme && matchMedia("(prefers-color-scheme: dark)").matches);
  theme.innerHTML = icon(dark ? "sun" : "moon");
  theme.setAttribute("aria-label",dark ? "切换浅色" : "切换深色");
}
const savedTheme = restore("theme","");
if (savedTheme === "dark" || savedTheme === "light") root.dataset.theme = savedTheme;
drawTheme();
theme.onclick = () => {
  root.dataset.theme = theme.getAttribute("aria-label") === "切换浅色" ? "light" : "dark";
  remember("theme",root.dataset.theme); drawTheme();
};
function schedule() {
  clearInterval(castTimer);
  clearInterval(refreshTimer);
  if (!document.hidden) {
    refreshTimer = setInterval(refresh,2200);
    if (current === "cast") castTimer = setInterval(refreshCast,550);
  }
}
async function refreshCast() {
  if (readingCast || !connected) return;
  readingCast = true;
  try {
    const next = await api("/api/cast/state");
    if (current === "cast") { state.cast = next; render(); }
  } catch {}
  finally { readingCast = false; }
}
document.addEventListener("visibilitychange",() => {
  if (!document.hidden) refresh(true);
  else castFeed?.reset();
  schedule();
});
if (location.pathname === "/android") {
  navigate("devices");
  void command("android-download");
} else navigate("files");
