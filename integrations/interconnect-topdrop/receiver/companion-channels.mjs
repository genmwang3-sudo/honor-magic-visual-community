import { TransferError } from './file-transfer.mjs';
import { CastControl, parseControl } from './cast-control.mjs';

export const CAPABILITIES = ['notification-mirror', 'cast-preview', 'cast-jpeg-stream', 'cast-avc-stream', 'cast-control'];
export const MAX_FRAME_BYTES = 400 * 1024;
const MAX_AVC_BYTES = 1024 * 1024;
export const AVC_HEADER_BYTES = 24;
export const CAST_UPLOAD = '/v1/companion/cast/stream';
const FRAME_TIMEOUT = 8_000;
const SESSION_ID = /^[a-f0-9]{8}-(?:[a-f0-9]{4}-){3}[a-f0-9]{12}$/i;
const routes = new Set([
  '/v1/companion/capabilities', '/v1/companion/notifications',
  '/v1/companion/cast/start', '/v1/companion/cast/frame', '/v1/companion/cast/stop',
  CAST_UPLOAD, '/v1/companion/cast/input'
]);

function requireThat(condition, code, status = 422) {
  if (!condition) throw new TransferError(code, status);
}

function reply(res, status, data) {
  if (res.destroyed) return;
  const body = JSON.stringify(data);
  res.writeHead(status, { 'Content-Type': 'application/json', 'Content-Length': Buffer.byteLength(body), 'Cache-Control': 'no-store' });
  res.end(body);
}

async function readBody(req, limit, type) {
  const size = Number(req.headers['content-length']);
  requireThat(!req.headers['transfer-encoding'] && Number.isSafeInteger(size) && size > 0 && size <= limit, 'invalid_body_size', 413);
  requireThat(req.headers['content-type']?.split(';')[0].trim().toLowerCase() === type, 'invalid_content_type', 415);
  const chunks = [];
  let bytes = 0;
  for await (const chunk of req) {
    bytes += chunk.length;
    requireThat(bytes <= size, 'invalid_body_size', 413);
    chunks.push(chunk);
  }
  requireThat(bytes === size && req.complete, 'length_mismatch', 400);
  return Buffer.concat(chunks);
}

function jsonBody(data) {
  let value;
  try { value = JSON.parse(new TextDecoder('utf-8', { fatal: true }).decode(data)); }
  catch { throw new TransferError('invalid_json', 400); }
  requireThat(value && typeof value === 'object' && !Array.isArray(value), 'invalid_request', 400);
  return value;
}

function notificationList(value) {
  requireThat(typeof value.enabled === 'boolean' && Array.isArray(value.entries) && value.entries.length <= 24, 'invalid_notifications');
  const entryIds = new Set();
  const entries = value.entries.map(entry => {
    requireThat(entry && /^[a-f0-9]{24}$/.test(entry.id) && !entryIds.has(entry.id)
      && ['notification','call','sms'].includes(entry.kind)
      && typeof entry.app === 'string' && entry.app.length > 0 && entry.app.length <= 80
      && typeof entry.title === 'string' && entry.title.length <= 112
      && typeof entry.summary === 'string' && entry.summary.length <= 240
      && Number.isSafeInteger(entry.at) && entry.at >= 0 && entry.at < 8.64e15, 'invalid_notification');
    entryIds.add(entry.id);
    return { id: entry.id, kind: entry.kind, app: entry.app, title: entry.title, summary: entry.summary, at: entry.at };
  });
  return { enabled: value.enabled, entries: value.enabled ? entries : [] };
}

export function jpegDimensions(data) {
  if (data.length < 8 || data[0] !== 255 || data[1] !== 216 || data.at(-2) !== 255 || data.at(-1) !== 217) return null;
  for (let pos = 2; pos + 4 <= data.length;) {
    if (data[pos++] !== 255) return null;
    while (data[pos] === 255) pos++;
    const marker = data[pos++];
    if (marker === 218 || marker === 217 || pos + 2 > data.length) return null;
    const length = data.readUInt16BE(pos);
    if (length < 2 || pos + length > data.length) return null;
    if ([192,193,194].includes(marker)) {
      if (length < 8 || data[pos+2] !== 8) return null;
      const height = data.readUInt16BE(pos+3), width = data.readUInt16BE(pos+5);
      return width >= 16 && height >= 16 && Math.max(width,height) <= 1280 ? { width, height } : null;
    }
    pos += length;
  }
  return null;
}

function avcCodec(data) {
  let codec, pps = false, picture = false;
  for (let at = 2; at + 1 < data.length; at++) {
    if (data[at - 2] !== 0 || data[at - 1] !== 0 || data[at] !== 1) continue;
    const type = data[at + 1] & 31;
    if (type === 7 && at + 4 < data.length) codec = 'avc1.' + data.subarray(at + 2, at + 5).toString('hex');
    else if (type === 8) pps = true;
    else if (type === 5) picture = true;
  }
  return codec && pps && picture ? codec : null;
}

/** Latest device data is process-local and cleared on revoke. Cast retains at most one frame. */
export class CompanionChannels {
  constructor(getOwner, now) {
    this.getOwner = getOwner;
    this.now = now;
    this.frameRevision = 0;
    this.castGeneration = 0;
    this.inputEpoch = 0;
    this.castWatchers = new Set();
    this.input = new CastControl();
    this.reset();
  }
  reset() {
    this.notifications = { enabled: false, entries: [], receivedAt: null };
    this.stopCast();
  }
  currentCast() {
    if (this.cast && this.now() - this.cast.at >= FRAME_TIMEOUT) this.stopCast();
    return this.cast;
  }
  view() {
    const cast = this.currentCast();
    const control = Boolean(cast?.viewport && this.input.connected);
    return {
      notifications: this.notifications,
      cast: {
        active: !!cast, generation: cast?.generation ?? 0, revision: cast?.revision ?? 0,
        width: cast?.width ?? 0, height: cast?.height ?? 0, viewport: cast?.viewport ?? 0,
        control,
        ...(cast?.liveControl ? {controlEpoch: control ? this.inputEpoch : 0} : {}),
        ...(cast?.avc ? {codec:cast.codec ?? '', fps:cast.fps} : {})
      }
    };
  }
  frame(revision) {
    const cast = this.currentCast();
    return !cast?.avc && cast?.revision === revision ? cast.frame : null;
  }
  watchCast(listener) {
    const cast = this.currentCast();
    this.castWatchers.add(listener);
    listener(cast);
    return () => this.castWatchers.delete(listener);
  }
  resetDeadline() {
    clearTimeout(this.castDeadline);
    if (this.cast) this.castDeadline = setTimeout(() => this.stopCast(), FRAME_TIMEOUT).unref();
  }
  changeCast(next) {
    const previous = this.cast;
    this.cast = next;
    this.resetDeadline();
    if (previous || next) for (const listener of this.castWatchers) listener(next);
  }
  stopCast() {
    const upload = this.upload;
    this.upload = null;
    if (upload && !upload.destroyed) upload.destroy();
    this.input.close();
    this.changeCast(null);
  }
  acceptFrame(cast, blob, viewport, minimumInterval) {
    const dimensions = jpegDimensions(blob);
    requireThat(dimensions, 'invalid_cast_frame');
    const now = this.now();
    if (dimensions.width === cast.width && dimensions.height === cast.height && viewport === cast.viewport
      && now - cast.frameAt < minimumInterval) return false;
    this.changeCast({ ...cast, ...dimensions, viewport, frame: blob, frameAt: now, at: now, revision: ++this.frameRevision });
    return true;
  }
  acceptAvc(cast, blob, header) {
    const width = header.readUInt16BE(8), height = header.readUInt16BE(10), flags = header.readUInt32BE(12);
    const time = header.readBigUInt64BE(16);
    requireThat(width >= 16 && height >= 16 && Math.max(width, height) <= 1280 &&
      flags <= 1 && time <= BigInt(Number.MAX_SAFE_INTEGER), 'invalid_cast_video_frame');
    const key = flags === 1;
    const codec = key ? avcCodec(blob) : cast.codec;
    requireThat(!key || codec, 'invalid_cast_video_keyframe');
    if (!codec || (!key && (width !== cast.width || height !== cast.height))) return;
    const now = this.now();
    const viewport = cast.liveControl || cast.control ? header.readUInt32BE(4) : 0;
    const record = Buffer.from(header);
    record.writeUInt32BE(viewport,4);
    const revision = ++this.frameRevision;
    const entry = { record, frame:blob, revision };
    this.changeCast({ ...cast, ...entry, width, height, viewport, codec, key,
      keyFrame:key ? entry : cast.keyFrame, frameAt:now, at:now });
  }
  forwardInput(value) {
    const command = parseControl(value);
    const cast = this.currentCast();
    requireThat(cast?.viewport > 0 && cast.generation === value.generation && cast.viewport === value.viewport
      && (!cast.liveControl || value.controlEpoch === this.inputEpoch), 'cast_input_unavailable', 409);
    this.input.forward(command, cast.viewport, this.now());
  }
  async streamFrames(req, owner) {
    const session = req.headers['x-cast-session'];
    const initial = this.currentCast();
    requireThat(initial?.stream && initial.session === session, 'cast_session_closed', 409);
    requireThat(!this.upload, 'cast_upload_busy', 409);
    requireThat(req.headers['transfer-encoding'] === 'chunked' && !req.headers['content-length'], 'invalid_body_size', 413);
    requireThat(req.headers['content-type'] === (initial.avc ? 'application/x-interconnect-avc' : 'application/x-interconnect-jpeg'),
      'invalid_content_type', 415);
    this.upload = req;
    const header = Buffer.alloc(initial.avc ? AVC_HEADER_BYTES : 8);
    const matchesSession = () => {
      const cast = this.currentCast();
      requireThat(cast?.generation === initial.generation && this.getOwner(req.headers.authorization) === owner,
        'cast_session_closed', 409);
      return cast;
    };
    let buffer = header, used = 0, viewport = 0;
    try {
      for await (const chunk of req) {
        let at = 0;
        while (at < chunk.length) {
          const size = Math.min(chunk.length - at, buffer.length - used);
          chunk.copy(buffer, used, at, at + size);
          at += size;
          used += size;
          if (used < buffer.length) continue;
          used = 0;
          if (buffer === header) {
            const bytes = header.readUInt32BE(0);
            viewport = header.readUInt32BE(4);
            requireThat(viewport <= 0x7fffffff, 'invalid_cast_viewport');
            if (initial.avc && bytes === 0) {
              const cast = matchesSession();
              cast.at = this.now();
              this.resetDeadline();
              continue;
            }
            requireThat(bytes >= 8 && bytes <= (initial.avc ? MAX_AVC_BYTES : MAX_FRAME_BYTES), 'invalid_cast_frame_size', 413);
            buffer = Buffer.allocUnsafe(bytes);
            continue;
          }
          const cast = matchesSession();
          if (initial.avc) this.acceptAvc(cast, buffer, header);
          else this.acceptFrame(cast, buffer, cast.liveControl || cast.control ? viewport : 0, 33);
          buffer = header;
        }
      }
      requireThat(buffer === header && used === 0, 'invalid_cast_frame');
    } finally {
      if (this.upload === req) this.upload = null;
    }
  }
  async handle(req, res) {
    try {
      requireThat(routes.has(req.url) && req.method === 'POST' && !req.headers.origin, 'route_not_supported', 404);
      const owner = this.getOwner(req.headers.authorization);
      requireThat(owner, 'unauthorized', 401);
      if (req.url === CAST_UPLOAD) {
        await this.streamFrames(req, owner);
        reply(res, 200, { accepted: true });
        return;
      }
      const frame = req.url.endsWith('/frame');
      const blob = await readBody(req, frame ? MAX_FRAME_BYTES : 48 * 1024, frame ? 'image/jpeg' : 'application/json');
      requireThat(this.getOwner(req.headers.authorization) === owner, 'authorization_revoked', 401);
      if (frame) {
        const cast = this.currentCast();
        requireThat(cast && !cast.stream && cast.session === req.headers['x-cast-session'], 'cast_session_closed', 409);
        reply(res, 200, { accepted: this.acceptFrame(cast, blob, 0, 140) });
        return;
      } else {
        const value = jsonBody(blob);
        if (req.url.endsWith('/capabilities')) {
          reply(res, 200, { version: 1, capabilities: CAPABILITIES });
          return;
        }
        if (req.url.endsWith('/notifications')) {
          this.notifications = { ...notificationList(value), receivedAt: this.now() };
        } else {
          requireThat(typeof value.session === 'string' && SESSION_ID.test(value.session), 'invalid_cast_session');
          if (req.url.endsWith('/input')) {
            const cast = this.currentCast();
            requireThat(cast?.stream && cast.session === value.session && (cast.liveControl ? value.enable === true : cast.control),
              'cast_input_unavailable', 409);
            // Only the paired phone can replace its grant. The capture and decoder continue uninterrupted.
            if (cast.liveControl) this.input.close();
            this.input.attach(res);
            this.inputEpoch++;
            return;
          }
          if (req.url.endsWith('/start')) {
            this.stopCast();
            const stream = value.stream === true, control = stream && value.control === true;
            const liveControl = stream && value.liveControl === true;
            const avc = stream && value.avc === true && [30,60,120].includes(value.fps);
            this.changeCast({ session: value.session, generation: ++this.castGeneration, at: this.now(), frameAt: 0,
              revision: 0, viewport: 0, stream, control, liveControl, avc, fps:avc ? value.fps : null });
            reply(res, 200, { accepted: true, stream, control, ...(liveControl ? {liveControl:true} : {}), ...(avc ? {avc:true} : {}) });
            return;
          } else if (this.cast?.session === value.session) {
            this.stopCast();
          }
        }
      }
      reply(res, 200, { accepted: true });
    } catch (error) {
      if (res.headersSent) { res.destroy(); return; }
      const known = error instanceof TransferError;
      reply(res, known ? error.status : 500, { error: known ? error.code : 'companion_operation_failed' });
      if (!req.destroyed) req.resume();
    }
  }
}
