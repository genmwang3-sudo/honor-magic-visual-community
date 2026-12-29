import fs from 'node:fs';
import path from 'node:path';
import { pipeline } from 'node:stream/promises';
import { TransferError, MAX_FILE } from './file-transfer.mjs';
import { STREAM_TIMEOUT, IDLE_TIMEOUT } from './transfer-limits.mjs';

export const STREAM = 'files-stream-v2';
export const LEGACY = 'files-chunk-v1';
export const CHECKPOINT = 8 * 1024 * 1024;
const MAX_DURATION = STREAM_TIMEOUT;
const ID = /^[a-f0-9]{8}-[a-f0-9]{4}-[a-f0-9]{4}-[a-f0-9]{4}-[a-f0-9]{12}$/i;

function requireThat(condition, code, status = 422) {
  if (!condition) throw new TransferError(code, status);
}
function decimal(text) {
  requireThat(typeof text === 'string' && /^(?:0|[1-9]\d*)$/.test(text), 'invalid_integer');
  const value = Number(text);
  requireThat(Number.isSafeInteger(value) && value <= MAX_FILE, 'invalid_integer');
  return value;
}
function lengthFor(req, type, maximum) {
  requireThat(!req.headers['transfer-encoding'] && (req.headers['content-type'] ?? '').split(';')[0].trim().toLowerCase() === type, 'invalid_body', 413);
  const length = decimal(req.headers['content-length']);
  requireThat(length <= maximum, 'body_too_large', 413);
  return length;
}
async function readJson(req) {
  const length = lengthFor(req, 'application/json', 4096);
  let received = 0;
  const body = [];
  for await (const bytes of req) {
    received += bytes.length;
    requireThat(received <= length, 'length_mismatch', 400);
    body.push(bytes);
  }
  requireThat(received === length, 'length_mismatch', 400);
  try {
    const data = JSON.parse(new TextDecoder('utf-8', { fatal: true }).decode(Buffer.concat(body)));
    requireThat(data && typeof data === 'object' && !Array.isArray(data), 'invalid_json', 400);
    return data;
  } catch { throw new TransferError('invalid_json', 400); }
}
function json(res, status, value) {
  if (res.destroyed) return;
  const body = Buffer.from(JSON.stringify(value));
  res.writeHead(status, { 'Content-Type': 'application/json', 'Content-Length': body.length, 'Cache-Control': 'no-store', ...(status === 200 ? {} : { Connection: 'close' }) });
  res.end(body);
}

export class FileStreams {
  constructor(store, getOwner, enabled, onEvent) {
    this.store = store;
    this.getOwner = getOwner;
    this.enabled = enabled;
    this.onEvent = onEvent;
    this.active = new Map();
  }
  revoke() {
    for (const close of this.active.keys()) close();
  }
  async drain() {
    this.revoke();
    await Promise.all(this.active.values());
  }
  async handle(req, res) {
    const credential = req.headers.authorization;
    const owner = this.getOwner(credential);
    const close = () => { req.destroy(); res.destroy(); };
    const ensureOwner = () => requireThat(!req.destroyed || req.complete, 'connection_lost', 400);
    const authorize = () => {
      ensureOwner();
      requireThat(this.getOwner(credential) === owner, 'authorization_revoked', 401);
    };
    let deadline, finished;
    try {
      requireThat(req.method === 'POST' && !req.headers.origin, 'unsupported_route', 404);
      requireThat(owner, 'unauthorized', 401);
      if (req.url === '/v1/files/capabilities') {
        const data = await readJson(req);
        authorize();
        requireThat(Array.isArray(data.protocols) && data.protocols.length <= 8 && data.protocols.every(p => typeof p === 'string'), 'invalid_protocols');
        const chosen = this.enabled && data.protocols.includes(STREAM) ? STREAM : LEGACY;
        requireThat(data.protocols.includes(chosen), 'no_shared_protocol', 406);
        json(res, 200, { protocol: chosen, maxFileBytes:MAX_FILE, ...(chosen === STREAM ? { checkpointBytes: CHECKPOINT } : {}) });
        return;
      }
      requireThat(this.enabled, 'unsupported_route', 404);
      this.active.set(close, new Promise(resolve => { finished = resolve; }));
      deadline = setTimeout(close, MAX_DURATION);
      deadline.unref();
      req.setTimeout(IDLE_TIMEOUT);
      if (req.url.startsWith('/v2/files/upload/')) {
        const id = req.url.slice('/v2/files/upload/'.length);
        requireThat(ID.test(id), 'invalid_transfer_id');
        const result = await this.upload(req, owner, id, authorize);
        authorize();
        json(res, 200, result);
      } else if (req.url === '/v2/files/download') {
        await this.download(req, res, owner, authorize);
      } else {
        throw new TransferError('unsupported_route', 404);
      }
    } catch (error) {
      if (res.headersSent) res.destroy();
      else json(res, error instanceof TransferError ? error.status : 500,
        { error: error instanceof TransferError ? error.code : 'stream_interrupted' });
    } finally {
      clearTimeout(deadline);
      this.active.delete(close);
      if (finished) finished();
    }
  }

  async upload(req, owner, id, authorize) {
    const started = performance.now();
    const size = lengthFor(req, 'application/octet-stream', MAX_FILE);
    let meta = this.store.load(id, owner);
    this.store.uploadSpace(meta);
    const start = decimal(req.headers['x-offset']);
    requireThat(!meta.complete && meta.offset === start, 'offset_conflict', 409);
    requireThat(size === meta.size - start && size > 0, 'length_mismatch', 409);
    requireThat(!this.store.busy.has(id), 'transfer_busy', 409);
    this.store.busy.add(id); // Also excludes legacy chunk writers and finalization.
    const part = path.join(this.store.incoming, id, 'payload.part');
    let file;
    try {
      file = await fs.promises.open(part, 'r+');
      const stat = await file.stat();
      requireThat(stat.size >= start, 'partial_file_missing', 409);
      if (stat.size > start) await file.truncate(start);
      let cursor = start;
      for await (const bytes of req) {
        authorize();
        requireThat(bytes.length <= meta.size - cursor, 'length_mismatch', 400);
        let consumed = 0;
        while (consumed < bytes.length) {
          const limit = Math.min(bytes.length - consumed, CHECKPOINT - cursor % CHECKPOINT);
          const { bytesWritten } = await file.write(bytes, consumed, limit, cursor);
          requireThat(bytesWritten > 0, 'file_write_failed', 500);
          cursor += bytesWritten;
          consumed += bytesWritten;
          if (cursor % CHECKPOINT === 0 || cursor === meta.size) {
            await file.sync();
            authorize();
            meta = this.store.commitOffset(meta, cursor);
          }
        }
      }
      requireThat(req.complete && cursor === meta.size, 'length_mismatch', 400);
      authorize();
      this.onEvent('stream_upload_body', { bytes: cursor - start, resumed: start > 0, durationMs: Math.max(1, Math.round(performance.now() - started)) });
      return this.store.view(meta);
    } finally {
      try { if (file) await file.close(); }
      finally { this.store.busy.delete(id); }
    }
  }

  async download(req, res, owner, authorize) {
    const { transferId, offset } = await readJson(req);
    authorize();
    requireThat(typeof transferId === 'string' && ID.test(transferId), 'invalid_transfer_id');
    const meta = this.store.load(transferId, owner, true);
    requireThat(Number.isSafeInteger(offset) && offset >= 0 && offset <= meta.size, 'invalid_offset', 409);
    const offered = path.join(this.store.outgoing, transferId, 'payload.bin');
    const stat = await fs.promises.stat(offered);
    requireThat(stat.isFile() && stat.size === meta.size, 'offered_file_changed', 409);
    authorize();
    const length = meta.size - offset;
    const started = performance.now();
    res.writeHead(200, { 'Content-Type': 'application/octet-stream', 'Content-Length': length,
      'Cache-Control': 'no-store', 'X-Transfer-Id': transferId, 'X-Offset': offset,
      'X-File-Size': meta.size, 'X-File-SHA256': meta.sha256 });
    if (length) await pipeline(fs.createReadStream(offered, { start: offset, end: meta.size - 1, highWaterMark: 65536 }), res);
    else res.end();
    this.onEvent('stream_download_body', { bytes: length, resumed: offset > 0, durationMs: Math.max(1, Math.round(performance.now() - started)) });
  }
}
