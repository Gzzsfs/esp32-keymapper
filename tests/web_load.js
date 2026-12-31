// 網頁讀取、保存鍵位的流程（touch-side/web/CHY.html）：沒讀到板子上的鍵位之前不能改也不能保存，會自動重試；
// 讀取中的修改、板子重新開機、保存後沒收到回覆，都不能讓鍵位變回預設。node tests/web_load.js <CHY.html>
'use strict';
const fs = require('fs'), assert = require('assert'), P = require('../touch-side/web/profile.js');
const html = fs.readFileSync(process.argv[2], 'utf8');
const cut = (a, b) => { const i = html.indexOf(a), j = html.indexOf(b, i); assert(i > 0 && j > i, a); return html.slice(i, j); };
const src = cut('let ready = false', 'let p = P.defaults()') + 'let p = P.defaults(), board = "", sel = null, flags = -1; const hist = [];' +
  cut('const unsaved = ', 'function dirty()') + cut('async function fetchProfile()', 'let polling = false');
const POLL = cut('    if (!ready) await loadFirst();', '    for (const [code, down] of r.k)');
const hex = b => Buffer.from(b).toString('hex');

function page(brd) {                                    // brd：{ bytes, rev, fail, late, lost }
  const said = [];
  const fetch = async (url, o = {}) => {
    if (brd.fail) throw Error('斷線');
    if (o.method === 'POST') {
      brd.bytes = new Uint8Array(o.body); brd.rev = brd.rev + 1 & 255; brd.posts = (brd.posts || 0) + 1;
      if (brd.lost) throw Error('沒收到回覆');
      return { json: async () => ({ result: 1, r: brd.rev }) };
    }
    const b = brd.cut ? brd.bytes.subarray(0, brd.cut) : brd.bytes, rev = brd.rev;
    if (brd.late) await brd.late();
    return { ok: !brd.bad, arrayBuffer: async () => new Uint8Array(b).buffer, headers: { has: () => true, get: k => k === 'X-Rev' ? '' + rev : brd.ios ? '1' : '0' } };
  };
  const nop = () => {};
  const api = new Function('P', 'hex', 'fetch', 'toast', 'commit', 'panel', 'rotation', 'layout', 'dirty', 'AbortSignal',
    src + `; return { loadFirst, load, save, waiting, unsaved, poll: async r => { ${POLL} }, get p() { return p; }, get ready() { return ready; }, get appChanged() { return appChanged; } };`)(
    P, hex, fetch, s => said.push(s), nop, nop, nop, nop, nop, {});
  api.said = said; api.tick = () => api.poll({ r: brd.rev });
  return api;
}
// 手機橫放方向：板子的四個方向都要選得到，選項名稱數量要對得上
{
  const rot = new Function(cut('const ROT = ', '//') + 'return ROT')(), names = cut('const rotTabs = tabs([', ']').split(',');
  assert.deepStrictEqual([...rot].sort(), [0, 1, 2, 3]); assert.strictEqual(names.length, 4); assert(html.includes('ROT.indexOf(p.rotation)'));
}
const mine = P.defaults();
mine.rotation = 3; mine.screenW = 2712; mine.screenH = 1220; mine.sensX = 1.5; mine.joyOn = false; mine.joyCodes = [0x52, 0x50, 0x51, 0x4F];
mine.nodes.push(P.node(P.HOLD, 8, .6, .6)); mine.nodes.forEach(n => n.size = .09);
const full = P.toFull(mine), core = P.toBytes(mine);

(async () => {
  // 第一次讀取失敗（斷線、錯誤回覆、收到一半）：擋住修改和保存，板子上的不動；連上後自動讀到
  for (const why of [{ fail: true }, { bad: true }, { cut: 60 }, { cut: 200 }]) {
    const b = { bytes: full, rev: 7, ...why }, w = page(b);
    await w.loadFirst(); await w.tick(); await w.save();
    assert(!w.ready && w.waiting() && !w.unsaved() && !b.posts && hex(b.bytes) === hex(full), JSON.stringify(why));
    b.fail = b.bad = b.cut = 0;
    await w.tick();
    assert(w.ready && !w.waiting() && !w.unsaved() && w.p.rotation === 3 && w.p.nodes.length === 6 && Math.abs(w.p.nodes[0].size - .09) < 1e-4 && w.p.joyCodes[0] === 0x52);
  }
  // 重新整理後大小和關掉的功能都在；改一點再保存，其他不變
  {
    const b = { bytes: full, rev: 7 }; let w = page(b);
    await w.loadFirst(); w.p.nodes[0].x = .5; w.p.nodes[1].size = .12; assert(w.unsaved());
    await w.save(); assert(!w.unsaved()); w = page(b); await w.loadFirst();
    assert(w.p.rotation === 3 && w.p.screenW === 2712 && Math.abs(w.p.nodes[1].size - .12) < 1e-4 && Math.abs(w.p.nodes[2].size - .09) < 1e-4 && !w.p.joyOn && w.p.joyCodes[3] === 0x4F);
  }
  // 舊固件存的鍵位（沒有編輯資料）：照舊讀，不會一打開就說沒保存；保存後帶上
  {
    const b = { bytes: core, rev: 7 }, w = page(b);
    await w.loadFirst(); assert(w.ready && !w.unsaved() && w.p.rotation === 3 && w.p.nodes[0].size === P.SIZE);
    await w.save(); assert(b.bytes.length === full.length);
  }
  // 板子重新開機（版本變了、內容一樣）：不重讀，沒保存的修改還在，也不誤報 APP 改過
  {
    const b = { bytes: full, rev: 7 }, w = page(b);
    await w.loadFirst(); w.p.rotation = 0; b.rev = 200; await w.tick(); await w.tick();
    assert(w.p.rotation === 0 && w.unsaved() && !w.appChanged && !w.said.length);
  }
  // APP 真的改了：沒有修改就更新；有修改就問；正在讀的時候動手改，也算有修改
  {
    const next = P.fromBytes(full); next.rotation = 1; const nb = P.toFull(next);
    let b = { bytes: full, rev: 7 }, w = page(b);
    await w.loadFirst(); b.bytes = nb; b.rev = 8; await w.tick(); assert(w.p.rotation === 1 && !w.unsaved());
    b = { bytes: full, rev: 7 }; w = page(b);
    await w.loadFirst(); w.p.sensX = 2; b.bytes = nb; b.rev = 8; await w.tick(); assert(w.appChanged && w.p.sensX === 2 && w.p.rotation === 3);
    b = { bytes: full, rev: 7 }; w = page(b);
    await w.loadFirst(); b.bytes = nb; b.rev = 8; b.late = async () => { w.p.sensX = 2; }; await w.tick(); assert(w.appChanged && w.p.sensX === 2);
    b.late = null; await w.load(); assert(!w.appChanged && w.p.rotation === 1 && !w.unsaved());
  }
  // 保存成功但沒收到回覆：下次輪詢認出就是這份
  {
    const b = { bytes: full, rev: 7 }, w = page(b);
    await w.loadFirst(); w.p.sensX = 2; b.lost = true; await w.save(); assert(w.unsaved());
    await w.tick(); assert(!w.unsaved() && !w.appChanged && w.p.sensX === 2);
  }
  // 空白板：放預設按鍵，視角照輸出模式；可以保存
  for (const ios of [false, true]) {
    const b = { bytes: new Uint8Array(0), rev: 7, ios }, w = page(b);
    await w.loadFirst(); assert(w.ready && w.unsaved() && w.p.lookMode === (ios ? 1 : 0));
    await w.save(); assert(b.posts === 1 && !w.unsaved());
  }
  // 會改鍵位的入口都要先擋
  for (const s of ['if (edOpen || waiting()) return;', 'if (f && !waiting()) loadShot(', 'if (!waiting()) p.rotation =', 'if (!f || waiting()) return;', "$('#dlBtn').onclick = () => {\n  if (waiting()) return;"]) assert(html.includes(s), s);
  assert(cut('function commit()', 'const unsaved = ').includes('if (!ready && hist.length)'), '沒讀到之前，任何修改都要退回');
  assert(cut('function undo()', "$('#undoBtn').onclick").includes('rotation();'), '復原後要更新畫面方向');
  assert(!html.includes('P.toBytes('), '寫入和備份要用 toFull');
  console.log('網頁讀取與保存鍵位：失敗重試、不蓋掉板子、大小保留');
})().catch(e => { console.error(e); process.exit(1); });
