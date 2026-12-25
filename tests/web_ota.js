// 網頁認固件檔（touch-side/web/ota.js）和更新流程（CHY.html）。node tests/web_ota.js <CHY.html> <S3-B 或 P4> [編好的固件…]
const fs = require('fs'), assert = require('assert');
const Ota = require('../touch-side/web/ota.js');
const [page, me, ...files] = process.argv.slice(2);
const html = fs.readFileSync(page, 'utf8'), other = me === 'P4' ? 'S3-B' : 'P4';
const PROJECT = { 'S3-A': 'input_side', 'S3-B': 'touch_side', P4: 'p4_single' };
const ROOM = 0x1F0000;
function app(board, { mark = true, fw = 2026122501, size = 9008 } = {}) {
  const b = Buffer.alloc(size);
  b[0] = 0xE9; b.set([0x32, 0x54, 0xCD, 0xAB], 32); b.write(PROJECT[board] || board, 80);
  if (mark) b.write('KKMOTA' + '=1', 5000);
  b.write('KMFW=' + fw, 6000);
  b[1] = 1; b[23] = 1; b.writeUInt32LE(size - 32 - 32 - 16, 28);           // 一段，後面是校驗和 SHA-256
  return new Uint8Array(b);
}
function full(a) { const b = new Uint8Array(0x10000 + a.length).fill(0xFF); b.set([0xAA, 0x50], 0x8000); b.set(a, 0x10000); return b; }
const good = Ota.parse(app(me), me, ROOM);
assert(good.app.length === 9008 && good.fw === 2026122501 && !good.error);
const f = Ota.parse(full(app(me)), me, ROOM);
assert.deepStrictEqual(Buffer.from(f.app), Buffer.from(app(me)));             // 完整固件只取程式，前面的分區表和鍵位區不送
assert(Ota.parse(app('S3-A'), me, ROOM).error.includes('S3-A'));
assert(Ota.parse(app(other), me, ROOM).error.includes(other));
assert(Ota.parse(app('xx'), me, ROOM).error.includes('別的板子'));
assert(Ota.parse(app(me, { mark: false }), me, ROOM).error.includes('太舊'));
assert(Ota.parse(app(me, { size: ROOM + 16 }), me, ROOM).error.includes('太大'));
assert(Ota.parse(app(me).subarray(0, 8000), me, ROOM).error.includes('不完整'));
for (const bad of [new Uint8Array(0), new Uint8Array(20), new Uint8Array(9000), new Uint8Array(70000).fill(255)]) assert(Ota.parse(bad, me, ROOM).error.includes('不是固件'));
assert.strictEqual(Ota.name(2026122501), '2026-12-25 第 1 版');
for (const p of files) { const r = Ota.parse(new Uint8Array(fs.readFileSync(p)), me, ROOM); assert(!r.error, p + '：' + r.error); console.log(`${p.split('/').pop()}：${r.board} ${Ota.name(r.fw)}，程式 ${r.app.length} byte`); }

// 板子回的每種錯誤，網頁都要有說法
const c = fs.readFileSync('touch-side/main/ota.c', 'utf8');
const codes = new Set([...c.matchAll(/return "(\w+)"|\] = "(\w+)"/g)].map(m => m[1] || m[2]));
assert(codes.size >= 9); for (const k of codes) assert(Ota.why(k) !== Ota.why('nope'), '沒有說明：' + k);

// 用假的板子跑整個流程
const src = html.slice(html.indexOf('let otaInfo = null;'), html.indexOf("$('#reloadBtn').onclick"));
assert(html.includes('const P4 = ' + (me === 'P4') + ';'), '頁面沒有定義 P4，更新區塊會出錯不顯示');
assert(html.indexOf('const P4 = ') < html.indexOf("fetch('/api/info')") && html.includes('  showOta(i);'));
assert(src.length > 1000 && html.includes('<script src="/ota.js"></script>'));
async function run({ reply = { ok: 1 }, drop = false, after = { slot: 'ota_1', up: 3, fw: 2026122502 }, file, yes = true, room = ROOM }) {
  const nodes = {}, log = { sent: 0, polls: 0, asked: '' };
  const $ = id => { assert(html.includes('id="' + id.slice(1) + '"'), id); return nodes[id] ||= { style: {}, hidden: false, textContent: '' }; };
  let clock = 0, info = { fw: 2026122501, slot: 'ota_0', up: 100, room };
  class XHR { constructor() { this.upload = {}; this.h = {}; } open(m, u) { assert(m === 'POST' && u === '/api/ota'); } setRequestHeader(k, v) { this.h[k] = v; }
    async send(blob) { assert(this.h['X-CHY-OTA']); log.sent = blob.size; if (drop) return this.onerror(new Error('斷線'));
      this.upload.onprogress({ lengthComputable: true, loaded: 1, total: 2 }); this.responseText = JSON.stringify(reply); if (reply.ok) info = after && { room, ...after }; this.onload(); } }
  const api = new Function('$', 'P4', 'Ota', 'XMLHttpRequest', 'fetch', 'ask', 'toast', 'poll', 'setTimeout', 'clearTimeout', 'Date', 'AbortSignal',
    'let otaBusy = false, pollTimer;' + src + '; return { showOta, busy: () => otaBusy };')($, me === 'P4', Ota, XHR,
    async () => { if (!info) throw Error('連不上'); return { json: async () => info }; }, async (t, m) => { log.asked = t + m; return yes; }, () => {}, () => log.polls++,
    (fn, ms) => { clock += ms; Promise.resolve().then(fn); }, () => {}, { now: () => clock }, {});
  api.showOta(info);
  if (room) await $('#otaFile').onchange({ target: { value: '', files: [{ arrayBuffer: async () => { const u = file || full(app(me, { fw: 2026122502 })); return u.buffer.slice(u.byteOffset, u.byteOffset + u.length); } }] } });
  assert(!api.busy());
  return { ...log, note: $('#otaNote').textContent, pick: !$('#otaPick').hidden, now: $('#otaNow').textContent };
}
(async () => {
  let r = await run({}); assert(r.sent === 9008 && r.note.includes('已更新到 2026-12-25 第 2 版') && r.now.includes('第 2 版') && r.polls === 1 && r.pick);
  r = await run({ after: { slot: 'ota_0', up: 5, fw: 2026122501 } }); assert(r.note.includes('已退回'));
  r = await run({ after: null }); assert(r.note.includes('沒有連回來'));
  r = await run({ drop: true }); assert(r.note.includes('斷線') && r.polls === 1 && r.pick);
  r = await run({ reply: { ok: 0, e: 'bad' } }); assert(r.note.includes('損壞'));
  r = await run({ yes: false }); assert(!r.sent);
  r = await run({ file: full(app('S3-A')) }); assert(!r.sent && r.note.includes('S3-A'));
  r = await run({ file: app(me, { fw: 2026122401 }) }); assert(r.asked.includes('比現在的舊'));
  r = await run({ room: 0 }); assert(!r.pick && r.note.includes('舊的分區'));
  console.log(me + ' 網頁更新固件通過');
})().catch(e => { console.error(e); process.exitCode = 1; });
