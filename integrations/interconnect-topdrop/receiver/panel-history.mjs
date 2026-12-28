import fs from 'node:fs';
import path from 'node:path';
import { randomUUID } from 'node:crypto';
import { TransferError } from './file-transfer.mjs';

const SCOPES = new Set(['files', 'notifications', 'call', 'sms']);
const FILE_KEY = /^(?:incoming|outgoing):[0-9a-f-]{36}$/i;
const NOTICE_KEY = /^[a-f0-9]{24}:\d{1,16}$/;
const MAX_HIDDEN_NOTICES = 1024;
const fileKey = row => row.direction + ':' + row.id;
const noticeKey = row => row.id + ':' + row.at;
const blank = () => ({ files: new Set(), notices: new Set() });

/** Hides rows independently of the file transfer journal and Android's active notices. */
export class PanelHistory {
  constructor(directory) {
    this.file = path.join(directory, 'panel-history.json');
    this.owner = null;
    this.hidden = blank();
    if (!fs.existsSync(this.file)) return;
    try {
      if (fs.statSync(this.file).size > 64 * 1024) throw Error('history index too large');
      const saved = JSON.parse(fs.readFileSync(this.file, 'utf8'));
      if (saved.version !== 1 || typeof saved.owner !== 'string' || !/^[0-9a-f-]{36}:[0-9a-f]{64}$/i.test(saved.owner)
        || !Array.isArray(saved.files) || saved.files.length > 128 || !saved.files.every(value => typeof value === 'string' && FILE_KEY.test(value))
        || !Array.isArray(saved.notices) || saved.notices.length > MAX_HIDDEN_NOTICES
        || !saved.notices.every(value => typeof value === 'string' && NOTICE_KEY.test(value))) throw Error('invalid history index');
      this.owner = saved.owner;
      this.hidden = { files: new Set(saved.files), notices: new Set(saved.notices) };
    } catch {
      this.unavailable = true;
    }
  }

  files(owner, rows) {
    return owner === this.owner ? rows.filter(row => !this.hidden.files.has(fileKey(row))) : rows;
  }

  notifications(owner, snapshot) {
    return owner === this.owner
      ? { ...snapshot, entries: snapshot.entries.filter(row => !this.hidden.notices.has(noticeKey(row))) }
      : snapshot;
  }

  remove(owner, request, fileRows, snapshot) {
    if (!owner) throw new TransferError('pair_phone_first', 409);
    if (this.unavailable) throw new TransferError('history_unavailable', 500);
    const scope = request?.scope;
    const all = request?.all === true;
    if (!SCOPES.has(scope) || Array.isArray(request) || Object.keys(request).length !== 2
      || (all ? Object.hasOwn(request,'key') : typeof request.key !== 'string' || Object.hasOwn(request,'all'))) {
      throw new TransferError('invalid_history_request', 400);
    }
    const keys = scope === 'files'
      ? this.files(owner, fileRows).map(fileKey)
      : this.notifications(owner, snapshot).entries
        .filter(row => scope === 'notifications' || row.kind === scope).map(noticeKey);
    const remove = all ? keys : keys.filter(key => key === request.key);
    if (!all && !remove.length) throw new TransferError('history_record_not_found', 404);
    if (!remove.length) return 0;

    const existing = owner === this.owner ? this.hidden : blank();
    const knownFiles = new Set(fileRows.map(fileKey));
    const next = {
      files: [...new Set([...existing.files, ...(scope === 'files' ? remove : [])])].filter(key => knownFiles.has(key)),
      notices: scope === 'files' ? [...existing.notices] : [...new Set([...existing.notices, ...remove])].slice(-MAX_HIDDEN_NOTICES)
    };
    const temp = this.file + '.pending-' + randomUUID();
    let fd;
    try {
      fd = fs.openSync(temp, 'wx', 0o600);
      fs.writeFileSync(fd, JSON.stringify({ version: 1, owner, ...next }));
      fs.fsyncSync(fd);
      fs.closeSync(fd);
      fd = undefined;
      fs.renameSync(temp, this.file);
    } catch {
      throw new TransferError('history_unavailable', 500);
    } finally {
      if (fd !== undefined) { try { fs.closeSync(fd); } catch {} }
      try { fs.unlinkSync(temp); } catch {}
    }
    this.owner = owner;
    this.hidden = { files: new Set(next.files), notices: new Set(next.notices) };
    return remove.length;
  }
}
