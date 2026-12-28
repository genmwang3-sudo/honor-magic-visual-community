// Independent feasibility prototype. No Magic or OPPO imports and no real calendar fixtures.
import { createHash } from 'node:crypto';
export const MAX_BYTES = 2 * 1024 * 1024;
const DAY = 86400000;
export class ProtocolError extends Error {
  constructor(code, status = 422) { super(code); this.code = code; this.status = status; }
}
function requireValue(ok, code) { if (!ok) throw new ProtocolError(code); }
function object(value, keys) {
  requireValue(value && typeof value === 'object' && !Array.isArray(value), 'object_required');
  requireValue(Object.keys(value).every(key => keys.includes(key)), 'unknown_field');
}
function text(value, max, empty = false) {
  requireValue(typeof value === 'string' && value.length <= max && (empty || value.length > 0), 'invalid_text');
}
function epoch(value) { requireValue(Number.isSafeInteger(value) && value >= 946684800000 && value <= 4102444800000, 'invalid_epoch'); }
function date(value) {
  requireValue(typeof value === 'string' && /^\d{4}-\d{2}-\d{2}$/.test(value), 'invalid_date');
  requireValue(Number.isFinite(Date.parse(value)) && new Date(value).toISOString().slice(0, 10) === value, 'invalid_date');
}
function id(value) { requireValue(typeof value === 'string' && /^\d{1,20}$/.test(value), 'invalid_provider_id'); }
function uuid(value) { requireValue(typeof value === 'string' && /^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$/i.test(value), 'invalid_uuid'); }
export function validateSnapshot(s) {
  object(s, ['schemaVersion','sourceId','snapshotId','sequence','generatedAtEpochMs','complete','truncated','window','calendars','rowCount','instances']);
  requireValue(s.schemaVersion === 1, 'unsupported_version'); uuid(s.sourceId); uuid(s.snapshotId);
  requireValue(Number.isSafeInteger(s.sequence) && s.sequence > 0, 'invalid_sequence'); epoch(s.generatedAtEpochMs);
  requireValue(s.complete === true && s.truncated === false, 'incomplete_snapshot');
  const w = s.window;
  object(w, ['startDate','endDateExclusive','timeZone','startEpochMs','endEpochMs']);
  date(w.startDate); date(w.endDateExclusive); text(w.timeZone, 100); epoch(w.startEpochMs); epoch(w.endEpochMs);
  const days = (Date.parse(w.endDateExclusive) - Date.parse(w.startDate)) / DAY;
  requireValue(days > 0 && days <= 180 && w.endEpochMs > w.startEpochMs && w.endEpochMs - w.startEpochMs <= 181 * DAY, 'invalid_window');
  let formatter;
  try { formatter = new Intl.DateTimeFormat('en-US', {timeZone:w.timeZone, year:'numeric', month:'2-digit', day:'2-digit'}); }
  catch { throw new ProtocolError('invalid_timezone'); }
  const localDate = ms => {
    const p = Object.fromEntries(formatter.formatToParts(ms).map(x=>[x.type,x.value]));
    return `${p.year}-${p.month}-${p.day}`;
  };
  for (const [ms, d] of [[w.startEpochMs,w.startDate],[w.endEpochMs,w.endDateExclusive]]) {
    requireValue(localDate(ms) === d && localDate(ms - 1) !== d, 'window_date_mismatch');
  }
  requireValue(Array.isArray(s.calendars) && s.calendars.length > 0 && s.calendars.length <= 64, 'invalid_calendars');
  const calendars = new Set();
  for (const c of s.calendars) {
    object(c, ['id','displayName']); id(c.id); text(c.displayName, 256, true);
    requireValue(!calendars.has(c.id), 'duplicate_calendar'); calendars.add(c.id);
  }
  requireValue(Array.isArray(s.instances) && s.instances.length <= 10000 && s.rowCount === s.instances.length, 'count_mismatch_or_limit');
  const instances = new Set();
  for (const e of s.instances) {
    object(e, ['calendarId','eventId','title','location','eventTimeZone','beginEpochMs','endEpochMs','allDay','startDate','endDateExclusive']);
    id(e.calendarId); id(e.eventId); text(e.title, 1024, true); text(e.location, 1024, true); text(e.eventTimeZone, 100, true);
    requireValue(calendars.has(e.calendarId), 'unselected_calendar');
    epoch(e.beginEpochMs); epoch(e.endEpochMs);
    requireValue(e.endEpochMs >= e.beginEpochMs && typeof e.allDay === 'boolean', 'invalid_event_range');
    if (e.allDay) {
      date(e.startDate); date(e.endDateExclusive);
      requireValue(e.startDate < e.endDateExclusive && e.startDate < w.endDateExclusive && e.endDateExclusive > w.startDate, 'all_day_outside_window');
      requireValue(Date.parse(e.startDate) === e.beginEpochMs && Date.parse(e.endDateExclusive) === e.endEpochMs, 'all_day_not_utc_dates');
    } else {
      requireValue(!('startDate' in e) && !('endDateExclusive' in e), 'timed_event_has_date_fields');
      const overlap = e.beginEpochMs === e.endEpochMs
        ? e.beginEpochMs >= w.startEpochMs && e.beginEpochMs < w.endEpochMs
        : e.beginEpochMs < w.endEpochMs && e.endEpochMs > w.startEpochMs;
      requireValue(overlap, 'timed_event_outside_window');
    }
    const key = `${e.calendarId}/${e.eventId}/${e.beginEpochMs}`;
    requireValue(!instances.has(key), 'duplicate_instance'); instances.add(key);
  }
  return s;
}
export function decideSnapshot(previous, raw, expectedSourceId, receivedAtEpochMs = Date.now()) {
  if (raw.length > MAX_BYTES) throw new ProtocolError('body_too_large', 413);
  let value;
  try { value = JSON.parse(new TextDecoder('utf-8', {fatal:true}).decode(raw)); }
  catch { throw new ProtocolError('invalid_json', 400); }
  const snapshot = validateSnapshot(value);
  if (snapshot.sourceId !== expectedSourceId) throw new ProtocolError('wrong_paired_device', 403);
  const digest = createHash('sha256').update(raw).digest('hex');
  if (previous) {
    if (snapshot.sequence === previous.snapshot.sequence && digest === previous.digest) return {duplicate:true,state:previous};
    if (snapshot.sequence <= previous.snapshot.sequence) throw new ProtocolError('stale_or_conflicting_sequence', 409);
  }
  // This cache contains exactly ONE complete window. It is not a historical archive.
  // An accepted zero-row snapshot clears only this paired source's current cache.
  return {duplicate:false,state:{schemaVersion:1,digest,receivedAtEpochMs,snapshot}};
}
