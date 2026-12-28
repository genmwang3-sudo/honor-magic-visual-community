import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
import {execFileSync} from 'node:child_process';
import fs from 'node:fs';
import http from 'node:http';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

function read(url, cookie) {
  const target = new URL(url);
  assert.equal(target.protocol, 'http:');
  assert.equal(target.hostname, '127.0.0.1');
  return new Promise((resolve, reject) => {
    const request = http.get(target, {agent:false, headers:cookie ? {cookie} : {}}, response => {
      const chunks = [];
      response.on('data', bytes => chunks.push(bytes));
      response.on('error', reject);
      response.on('end', () => resolve({status:response.statusCode, headers:response.headers, bytes:Buffer.concat(chunks)}));
    });
    request.setTimeout(6000, () => request.destroy(Error('owned download timeout')));
    request.on('error', reject);
  });
}

export async function checkAndroidDelivery(batch, install, nativeState, java, zxing) {
  const lock = JSON.parse(fs.readFileSync(path.join(install,'interconnect-managed.lock.json'),'utf8'));
  const row = lock.files.find(file => file.input === 'android');
  const hash = bytes => createHash('sha256').update(bytes).digest('hex').toUpperCase();
  const panel = new URL(nativeState.panel);
  const entry = await read(new URL('/android', panel));
  assert.equal(entry.status, 200);
  assert.match(entry.bytes.toString(), /<title>互传<\/title>/);
  const cookie = entry.headers['set-cookie'][0].split(';')[0];
  const local = route => read(new URL(route,panel),cookie);
  const glyph = await local('/icons/download.svg');
  assert.equal(glyph.status,200);
  assert.equal(glyph.headers['content-type'],'image/svg+xml');
  assert.match(glyph.bytes.toString(),/<svg\b/);
  const metadata = JSON.parse((await local('/api/android')).bytes);
  assert.equal(metadata.sha256.toUpperCase(), row.sha256);
  assert.equal(metadata.phoneAvailable, true);
  for (const route of ['/api/android','/api/android-apk','/api/android-download-qr.png'])
    assert.equal((await read(new URL(route,panel))).status,401);

  const qr = await local('/api/android-download-qr.png');
  assert.equal(qr.status, 200);
  assert.equal(qr.headers['content-type'], 'image/png');
  // Decode the PNG pixels independently of the production QR encoder.
  const png = path.join(batch,'android-download.png');
  fs.writeFileSync(png,qr.bytes);
  const decoder = fileURLToPath(new URL('./DecodeDownloadQr.java',import.meta.url));
  const url = new URL(execFileSync(java,['-Djava.awt.headless=true','--class-path',zxing,decoder,png],{encoding:'utf8',timeout:15000,windowsHide:true}));
  assert.ok(url.pathname==='/' && !url.search && !url.hash && !url.username && !url.password);
  assert.notDeepEqual(qr.bytes,Buffer.from(nativeState.qr,'base64'),'install QR and authenticated pairing QR must stay distinct');
  const landing = await read(url);
  assert.equal(landing.status, 200);
  const html = landing.bytes.toString();
  assert.ok(html.includes(metadata.sha256));
  const href = html.match(/<a href="([^"]+)"/)[1];
  const canonical = new URL(href,url);
  assert.equal(canonical.origin,url.origin);
  const phone = await read(canonical);
  const desktop = await local('/api/android-apk');
  for (const response of [phone,desktop]) {
    assert.equal(response.status,200);
    assert.equal(response.headers['content-type'],'application/vnd.android.package-archive');
    assert.equal(Number(response.headers['content-length']),response.bytes.length);
    assert.equal(response.headers['cache-control'],'no-store');
    assert.equal(hash(response.bytes),row.sha256);
  }
  const shipped = fs.readFileSync(path.join(install,'companions/interconnect',row.path));
  assert.ok(phone.bytes.equals(shipped) && desktop.bytes.equals(shipped));
  fs.writeFileSync(path.join(batch,'android-download.json'),JSON.stringify({
    allPass:true, package:lock.androidPackage, versionCode:lock.androidVersionCode, versionName:lock.androidVersionName,
    signedInputSha256:row.sha256, qrDownloadSha256:hash(phone.bytes), settingsDownloadSha256:hash(desktop.bytes),
    bytes:shipped.length, qrDecodedWith:'ZXing', rejectedMissingSession:true,
    separatePairingQr:true, downloadIconServed:true, realReceiver:true, ownedLoopbackOnly:true
  },null,2));
}
