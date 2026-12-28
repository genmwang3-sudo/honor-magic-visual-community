import { TransferError } from './file-transfer.mjs';

const allowedKeys = new Set(['Backspace','Delete','Enter','ArrowLeft','ArrowRight','ArrowUp','ArrowDown','Home','End','Tab']);
const isCoordinate = value => Number.isFinite(value) && value >= 0 && value <= 1;

export function parseControl(value) {
  if (!value || !Number.isSafeInteger(value.generation) || !Number.isSafeInteger(value.viewport)) {
    throw new TransferError('invalid_cast_input', 422);
  }
  switch (value.kind) {
    case 'pointer':
      if (Number.isInteger(value.duration) && value.duration >= 40 && value.duration <= 700
        && Array.isArray(value.points) && value.points.length >= 1 && value.points.length <= 32
        && value.points.every(point => Array.isArray(point) && point.length === 2 && point.every(isCoordinate))) {
        return { kind: value.kind, duration: value.duration, points: value.points };
      }
      break;
    case 'text':
      if (typeof value.text === 'string' && value.text.length > 0 && value.text.length <= 256
        && !/[\u0000-\u0008\u000b-\u001f\u007f]/.test(value.text)) return { kind: value.kind, text: value.text };
      break;
    case 'key':
      if (allowedKeys.has(value.key)) return { kind: value.kind, key: value.key };
      break;
  }
  throw new TransferError('invalid_cast_input', 422);
}

/** Ephemeral downlink. A stalled client cannot build up a queue of input. */
export class CastControl {
  response = null;
  heartbeat = null;
  times = [];

  get connected() { return !!this.response && !this.response.destroyed && !this.response.writableEnded; }

  attach(res) {
    if (this.connected) throw new TransferError('cast_input_connected', 409);
    this.response = res;
    res.writeHead(200, { 'Content-Type': 'application/x-ndjson; charset=utf-8', 'Cache-Control': 'no-store' });
    res.write('{"kind":"ping"}\n');
    this.heartbeat = setInterval(() => {
      if (this.connected && !res.writableNeedDrain) res.write('{"kind":"ping"}\n');
    }, 1500).unref();
    res.once('close', () => { if (this.response === res) this.close(); });
  }

  forward(command, viewport, now) {
    if (!this.connected) throw new TransferError('cast_input_unavailable', 409);
    this.times = this.times.filter(time => now - time < 1000);
    if (this.times.length >= 36 || this.response.writableNeedDrain) throw new TransferError('cast_input_busy', 429);
    this.times.push(now);
    this.response.write(JSON.stringify({ ...command, viewport }) + '\n');
  }

  close() {
    const response = this.response;
    this.response = null;
    clearInterval(this.heartbeat);
    this.times = [];
    if (response && !response.destroyed && !response.writableEnded) response.end();
  }
}
