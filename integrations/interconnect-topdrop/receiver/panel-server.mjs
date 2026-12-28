import fs from 'node:fs';
import path from 'node:path';
import http from 'node:http';
import { randomBytes, timingSafeEqual } from 'node:crypto';
import { TransferError, MAX_FILE } from './file-transfer.mjs';
import { STREAM_TIMEOUT } from './transfer-limits.mjs';

const securityHeaders = {
  'Cache-Control': 'no-store',
  'X-Content-Type-Options': 'nosniff',
  'Cross-Origin-Resource-Policy': 'same-origin',
  'Referrer-Policy': 'no-referrer',
  'Content-Security-Policy': "default-src 'self'; img-src 'self' blob:; object-src 'none'; base-uri 'none'; frame-ancestors 'none'; form-action 'self'"
};

function send(res, status, body, type, extra = {}) {
  if (res.destroyed) return;
  const bytes = Buffer.isBuffer(body) ? body : Buffer.from(body);
  res.writeHead(status, { ...securityHeaders, ...extra, 'Content-Type': type, 'Content-Length': bytes.length });
  res.end(bytes);
}

const json = (res, status, data) => send(res, status, JSON.stringify(data), 'application/json; charset=utf-8');

async function readJsonRequest(req, limit, error) {
  const size = Number(req.headers['content-length']);
  if (req.headers['transfer-encoding'] || !Number.isSafeInteger(size) || size < 1 || size > limit)
    throw new TransferError(error, 400);
  if (req.headers['content-type'] !== 'application/json') throw new TransferError('invalid_content_type', 415);
  const chunks = [];
  for await (const chunk of req) chunks.push(chunk);
  try { return JSON.parse(Buffer.concat(chunks).toString('utf8')); }
  catch { throw new TransferError(error, 400); }
}

const frameBoundary = 'interconnect-frame';

/** Browser control is a loopback-only service. Phone credentials stay in the HTTPS receiver. */
export async function startPanel({ port = 18452, assets, receiver, getQr, getDownloadQr, refreshPairing, revokePairing, openDownloads, openCastWindow, getCastWindowKey }) {
  const secret = randomBytes(32).toString('hex');
  const cookie = () => 'interconnect_' + server.address().port + '=' + secret;
  const origin = () => 'http://127.0.0.1:' + server.address().port;
  let castClients = 0;
  const staticFiles = new Map([
    ['/', ['index.html', 'text/html; charset=utf-8']],
    ['/android', ['index.html', 'text/html; charset=utf-8']],
    ['/panel.css', ['panel.css', 'text/css; charset=utf-8']],
    ['/panel.js', ['panel.js', 'text/javascript; charset=utf-8']],
    ['/cast-window', ['cast-window.html', 'text/html; charset=utf-8']],
    ['/cast-window.css', ['cast-window.css', 'text/css; charset=utf-8']],
    ['/cast-window.js', ['cast-window.js', 'text/javascript; charset=utf-8']],
    ['/cast-video.js', ['cast-video.js', 'text/javascript; charset=utf-8']],
    ['/cast-feed.js', ['cast-feed.js', 'text/javascript; charset=utf-8']]
  ]);
  for (const name of fs.readdirSync(path.join(assets, 'icons'))) {
    if (/^[a-z0-9-]+\.svg$/.test(name)) staticFiles.set('/icons/' + name, [path.join('icons', name), 'image/svg+xml']);
  }

  const server = http.createServer({ maxHeaderSize: 8192 }, async (req, res) => {
    try {
      const expected = origin();
      if (req.headers.host !== expected.slice(7) || (req.headers.origin && req.headers.origin !== expected)
        || ['cross-site', 'same-site'].includes(req.headers['sec-fetch-site'])) {
        json(res, 403, { error: 'panel_local_only' });
        req.resume();
        return;
      }
      if (req.url === '/api/cast/control' && req.method === 'POST') {
        const key = getCastWindowKey?.();
        const candidate = req.headers['x-interconnect-cast-control'];
        if (req.headers.origin || req.headers['sec-fetch-site'] || !key || typeof candidate !== 'string'
          || !/^[a-f0-9]{64}$/.test(candidate) || !timingSafeEqual(Buffer.from(key), Buffer.from(candidate))) {
          throw new TransferError('cast_window_session_required', 403);
        }
        const command = await readJsonRequest(req, 4096, 'invalid_cast_input');
        if (getCastWindowKey() !== key) throw new TransferError('cast_window_session_required', 403);
        receiver.forwardCastInput(command);
        json(res, 202, { accepted: true });
        return;
      }
      if (req.method === 'GET' && staticFiles.has(req.url)) {
        const [file, type] = staticFiles.get(req.url);
        const document = req.url === '/' || req.url === '/cast-window' || req.url === '/android';
        const headers = document ? { 'Set-Cookie': cookie() + '; HttpOnly; SameSite=Strict; Path=/' } : {};
        send(res, 200, fs.readFileSync(path.join(assets, file)), type, headers);
        return;
      }
      const authorized = req.headers.cookie?.split(/;\s*/).includes(cookie());
      if (!authorized) {
        json(res, 401, { error: 'panel_session_required' });
        req.resume();
        return;
      }
      if (req.method === 'GET') {
        if (req.url === '/api/android' || req.url === '/api/android-apk' || req.url === '/api/android-download-qr.png') {
          const apk = receiver.androidPackage?.();
          if (!apk) throw new TransferError('android_package_unavailable', 404);
          if (req.url === '/api/android') json(res, 200, {name:apk.name,sha256:apk.sha256,phoneAvailable:receiver.listening});
          else if (req.url === '/api/android-apk')
            send(res, 200, apk.bytes, 'application/vnd.android.package-archive', {'Content-Disposition':'attachment; filename="hulian.apk"'});
          else {
            const png = getDownloadQr?.();
            if (!png) throw new TransferError('download_qr_unavailable', 404);
            send(res, 200, png, 'image/png');
          }
          return;
        }
        if (req.url === '/api/state') { json(res, 200, receiver.panelState()); return; }
        if (req.url === '/api/agenda') { json(res, 200, { agenda: receiver.panelAgenda() }); return; }
        if (req.url === '/api/cast/state') { json(res, 200, receiver.panelCast()); return; }
        const video = /^\/api\/cast\/video\?generation=(\d+)$/.exec(req.url);
        if (video) {
          const cast = receiver.panelCast();
          if (!cast.active || !cast.codec || cast.generation !== Number(video[1]))
            throw new TransferError('cast_frame_unavailable', 404);
          if (castClients >= 4) throw new TransferError('cast_viewers_busy', 429);
          res.writeHead(200, { ...securityHeaders, 'Content-Type': 'application/x-interconnect-avc' });
          res.flushHeaders();
          castClients++;
          let needsKey = true;
          let first = true;
          const writeFrame = packet => {
            res.cork();
            res.write(packet.record);
            res.write(packet.frame);
            res.uncork();
          };
          const detach = receiver.watchCast(next => {
            if (res.destroyed || res.writableEnded) return;
            if (!next || next.generation !== cast.generation) { res.end(); return; }
            if (!next.record) return;
            if (first && !next.key && next.keyFrame) writeFrame(next.keyFrame);
            first = false;
            if (res.writableLength > 512 * 1024) { needsKey = true; return; }
            if (needsKey && !next.key) return;
            needsKey = false;
            writeFrame(next);
          });
          res.once('close', () => { castClients--; detach(); });
          return;
        }
        const stream = /^\/api\/cast\/stream\?generation=(\d+)(?:&viewport=(\d+))?$/.exec(req.url);
        if (stream) {
          const cast = receiver.panelCast();
          const exactViewport = stream[2] !== undefined;
          if (!cast.active || !cast.revision || cast.codec || cast.generation !== Number(stream[1])
            || (exactViewport && cast.viewport !== Number(stream[2])))
            throw new TransferError('cast_frame_unavailable', 404);
          if (castClients >= 4) throw new TransferError('cast_viewers_busy', 429);
          res.writeHead(200, { ...securityHeaders, 'Content-Type': 'multipart/x-mixed-replace; boundary=' + frameBoundary });
          castClients++;
          const detach = receiver.watchCast(next => {
            if (res.destroyed || res.writableEnded) return;
            if (!next || next.generation !== cast.generation || (exactViewport && next.viewport !== cast.viewport)) {
              res.end('--' + frameBoundary + '--\r\n');
              return;
            }
            if (!next.frame || res.writableLength > 256 * 1024) return;
            res.cork();
            res.write('--' + frameBoundary + '\r\nContent-Type: image/jpeg\r\nContent-Length: ' + next.frame.length + '\r\n\r\n');
            res.write(next.frame);
            res.write('\r\n');
            res.uncork();
          });
          res.once('close', () => { castClients--; detach(); });
          return;
        }
        if (/^\/api\/pairing-qr\.png(?:\?rev=\d+)?$/.test(req.url)) {
          const qr = getQr();
          if (qr) send(res, 200, qr, 'image/png');
          else json(res, 404, { error: 'pairing_code_unavailable' });
          return;
        }
        const frame = /^\/api\/cast\/frame\?rev=(\d+)$/.exec(req.url);
        if (frame) {
          const bytes = receiver.panelFrame(Number(frame[1]));
          if (bytes) send(res, 200, bytes, 'image/jpeg');
          else json(res, 404, { error: 'cast_frame_unavailable' });
          return;
        }
      }
      if (req.method === 'POST') {
        if (req.headers.origin !== expected || req.headers['x-interconnect-ui'] !== '1') {
          json(res, 403, { error: 'panel_action_rejected' });
          req.resume();
          return;
        }
        if (req.url === '/api/files') {
          const size = Number(req.headers['content-length']);
          if (req.headers['transfer-encoding'] || !Number.isSafeInteger(size) || size < 0 || size > MAX_FILE)
            throw new TransferError('invalid_file_size', 413);
          if (req.headers['content-type'] !== 'application/octet-stream') throw new TransferError('invalid_content_type', 415);
          let name;
          try { name = decodeURIComponent(req.headers['x-file-name'] ?? ''); }
          catch { throw new TransferError('invalid_filename', 422); }
          json(res, 200, await receiver.offerFromPanel(name, size, req));
          return;
        }
        if (req.url === '/api/history/remove') {
          const request = await readJsonRequest(req, 512, 'invalid_history_request');
          json(res, 200, { removed: receiver.removePanelHistory(request) });
          return;
        }
        if (Number(req.headers['content-length'] ?? 0) !== 0 || req.headers['transfer-encoding'])
          throw new TransferError('unexpected_body', 413);
        switch (req.url) {
          case '/api/pairing/refresh': await refreshPairing(); break;
          case '/api/pairing/revoke': await revokePairing(); break;
          case '/api/downloads/open': await openDownloads(); break;
          case '/api/cast/stop': receiver.stopCast(); break;
          case '/api/cast/window':
            if (!openCastWindow) throw new TransferError('cast_window_unavailable', 503);
            await openCastWindow(origin() + '/cast-window');
            break;
          default: json(res, 404, { error: 'route_not_supported' }); return;
        }
        json(res, 200, { ok: true });
        return;
      }
      json(res, 404, { error: 'route_not_supported' });
      req.resume();
    } catch (failure) {
      if (res.headersSent) { res.destroy(); return; }
      const known = failure instanceof TransferError || (typeof failure?.code === 'string' && Number.isInteger(failure?.status));
      json(res, known ? failure.status : 500, { error: known ? failure.code : 'panel_operation_failed' });
      if (!req.destroyed) req.resume();
    }
  });
  server.requestTimeout = STREAM_TIMEOUT;
  server.headersTimeout = 5000;
  server.maxConnections = 20;
  server.setTimeout(45000, socket => socket.destroy());
  await new Promise((resolve, reject) => {
    server.once('error', reject);
    server.listen(port, '127.0.0.1', resolve);
  });
  return {
    url: origin(),
    close: () => new Promise(resolve => { server.closeAllConnections(); server.close(resolve); })
  };
}
