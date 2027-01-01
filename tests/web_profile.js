// 網頁版鍵位編碼（touch-side/web/profile.js）要和 APP 的 Profile.java 逐位元組相同，並能讀回板子的格式。
// 用法：node tests/web_profile.js <Dump.java 寫出的 p1> <p2>
'use strict';
const fs = require('fs'), assert = require('assert');
const P = require('../touch-side/web/profile.js');
const [p1, p2, p3, p4, p5, p6, p7, p8] = process.argv.slice(2).map(f => new Uint8Array(fs.readFileSync(f)));

// 和 Dump.java 的 p 相同的內容
const p = P.defaults();
assert.strictEqual(p.lookMode, 0);
assert.strictEqual(P.defaultLook(false), 0);
assert.strictEqual(P.defaultLook(true), 1);
assert.strictEqual(P.fromBytes(P.toBytes(p)).lookMode, 0);
p.rotation = 3; p.screenW = 2712; p.screenH = 1220; p.sensX = 1.5; p.sensY = .05; p.lookMode = 1; p.sprintOn = true; p.sprintReach = 3.45;
const n = P.node(P.SWIPE, 0xE1, 1, 0); n.x2 = .25; n.y2 = 1; p.nodes.push(n);
p.cursorX = .25; p.cursorY = .75; p.sprintAngle = 30; p.touchMs = 4;
const m = P.node(P.MENU, 0x15, .6, .4); m.menuR = .2; m.menuSens = 1.5; m.size = .08; p.nodes.push(m);
assert.deepStrictEqual(Array.from(P.toBytes(p)), Array.from(p1), '網頁和 APP 寫出的鍵位不同');

// 讀回再寫出要一模一樣（APP 寫的、網頁寫的都一樣）
for (const b of [p1, p2]) assert.deepStrictEqual(Array.from(P.toBytes(P.fromBytes(b))), Array.from(b), '讀回後寫出不同');
const q = P.fromBytes(p1);
assert(q.sprintOn && q.lookMode === 1 && q.nodes[6].type === P.MENU && Math.abs(q.nodes[6].menuSens - 1.5) < 1e-9 && q.sprintAngle === 30 && q.touchMs === 4);
assert(P.fromBytes(p2).nodes.length === P.MAX_NODES && !P.fromBytes(p2).joyOn && !P.fromBytes(p2).lookOn);

// 版本 1（APP 1.9.4 以前）也讀得懂：游標在中心、斜跑 45°
const v1 = Uint8Array.from([...p1.slice(0, 36), ...p1.slice(44, 44 + 6 * 10)]);
v1[2] = 1; v1[5] = 6;
// adopt：內容換成板子的，按鍵大小和關閉的視角範圍留著
{
  const old = P.fromBytes(p1); old.lookW = .4; old.nodes[6].size = .09;
  const web = P.fromBytes(p1); web.lookOn = false; web.nodes.splice(1, 1); web.nodes[0].x = .3;
  const got = P.adopt(old, P.toBytes(web));
  assert.deepStrictEqual(Array.from(P.toBytes(got)), Array.from(P.toBytes(web)), 'adopt 後內容要和板子相同');
  assert(got.lookW === .4 && !got.lookOn && got.nodes[5].size === .09 && got.nodes[0].size === P.SIZE, 'adopt 要保留大小和視角範圍');
  assert.strictEqual(P.adopt(old, bad0()), null);
}
function bad0() { const b = p1.slice(); b[3] = 9; return b; }
const r = P.fromBytes(v1);
assert(r && r.nodes.length === 6 && r.sprintAngle === 45 && r.cursorX === .5);
v1[36 + 5 * 10] = P.MENU; assert.strictEqual(P.fromBytes(v1), null, '版本 1 不該有多功能鍵');

// 不合法的格式
assert.strictEqual(P.fromBytes(p1.slice(0, -1)), null);
const bad = p1.slice(); bad[3] = 4; assert.strictEqual(P.fromBytes(bad), null);
const zero = p1.slice(); zero[6] = zero[7] = 0; assert.strictEqual(P.fromBytes(zero), null);
assert.strictEqual(P.fromBytes(new Uint8Array(0)), null);

// 選鍵分組剛好涵蓋全部按鍵，電腦鍵盤的代碼都有名稱
const all = P.GROUPS.flatMap(g => g[1]);
assert(all.length === P.KEYS.size && new Set(all).size === all.length && all.every(c => P.KEYS.has(c)));
assert(Object.values(P.CODES).every(c => P.KEYS.has(c)));
// 版本 3：和 Dump.java 的 v3sample 相同，要逐位元組一樣；沒用到新功能時維持版本 2
assert.strictEqual(P.toBytes(p)[2], 2);
const v = JSON.parse(JSON.stringify(p));
v.joyRangeOn = true; v.joyRangeX = .05; v.joyRangeY = .4; v.joyRangeW = .3; v.joyRangeH = .55;
v.nodes[0].mode = P.MODE_REPEAT; v.nodes[0].repeatMs = 120;
v.nodes[1].mode = P.MODE_TAP_RELEASE; v.nodes[1].holdMs = 300;
v.nodes[2].holdMs = 250;
v.nodes[3].mode = P.MODE_TAP_PRESS; v.nodes[3].holdMs = 100;
v.nodes[4].radius = 12; v.nodes[6].radius = 20;
assert.deepStrictEqual(Array.from(P.toBytes(v)), Array.from(p3), '版本 3：網頁和 APP 寫出的鍵位不同');
for (const b of [p3, p4]) assert.deepStrictEqual(Array.from(P.toBytes(P.fromBytes(b))), Array.from(b), '版本 3 讀回後寫出不同');
const r3 = P.fromBytes(p3);
assert(r3.joyRangeOn && r3.nodes[0].mode === P.MODE_REPEAT && r3.nodes[0].repeatMs === 120 && r3.nodes[1].mode === P.MODE_TAP_RELEASE &&
       r3.nodes[2].holdMs === 250 && r3.nodes[3].mode === P.MODE_TAP_PRESS && r3.nodes[4].radius === 12 && r3.nodes[5].radius === P.RADIUS);
{ const b = p3.slice(); b[43] = 1; assert.strictEqual(P.fromBytes(b), null); }
{ const old = P.fromBytes(p3); old.joyRangeX = .2; const web = P.fromBytes(p1); const got = P.adopt(old, P.toBytes(web));
  assert(!got.joyRangeOn && got.joyRangeX === .2, 'adopt 要保留關閉的隨機框'); }
// 背包鍵與游標按住才顯示：和 Dump.java 的 g 相同
{
  const g = JSON.parse(JSON.stringify(v));
  assert.strictEqual(P.toBytes(g)[42], 0);
  g.cursorHold = true; g.sprintToggle = true; g.cursorSens = 2;
  const bag = P.node(P.BAG, 0x2B, .3, .25); bag.x2 = .75; bag.y2 = .1; bag.bagHold = true; bag.stopRun = true; g.nodes.push(bag);
  assert.deepStrictEqual(Array.from(P.toBytes(g)), Array.from(p5), '背包鍵：網頁和 APP 寫出的鍵位不同');
  const r = P.fromBytes(p5);
  for (let v = 0; v < 64; v++) assert.strictEqual(P.snapCursorSens(v ? Math.pow(2, (v - 32) / 16) : 1), v ? Math.fround(Math.pow(2, (v - 32) / 16)) : 1);
  assert(r.cursorHold && r.sprintToggle && r.cursorSens === 2 && r.nodes[7].type === P.BAG && r.nodes[7].bagHold && r.nodes[7].stopRun && !r.nodes[0].stopRun && r.nodes[7].mode === P.MODE_HOLD);
  assert.deepStrictEqual(Array.from(P.toBytes(r)), Array.from(p5));
  assert(P.uses(r, 0x2B).includes('按鍵（背包）') && P.uses(r, 0x35).includes('按住顯示游標'));
  const b = p5.slice(); b[52 + 7 * 18] = 6; assert.strictEqual(P.fromBytes(b), null);
}
// 輪盤和奔跑鈕分開調大小：改輪盤大小時奔跑鈕的位置和大小不變；adopt 保留奔跑鈕大小
{ const q = P.blank(); q.joyOn = q.sprintOn = true; q.joyY = .7; q.joyR = .14; q.sprintReach = 2.8;
  const sy = P.sprintY(q), sr = P.sprintR(q);
  P.setJoyR(q, .2);
  assert(Math.abs(P.sprintY(q) - sy) < 1e-6 && Math.abs(P.sprintR(q) - sr) < 1e-9 && q.joyR === .2, '改輪盤大小不動奔跑鈕');
  q.sprintSize = .05; const got = P.adopt(q, P.toBytes(q)); assert(got.sprintSize === .05, 'adopt 保留奔跑鈕大小');
}
// 編輯資料：和 APP 逐位元組相同（內容同 Dump.java 的 fullSample），每一項都原樣還原
{
  const r = P.fromBytes(p3);
  r.joyOn = r.lookOn = r.sprintOn = false; r.joyCodes = [0x52, 0x50, 0x51, 0x4F];
  r.sprintSize = .09; r.sprintReach = 4.2; r.lookW = .21; r.lookH = .33;
  const b = P.node(P.BAG, 0x2B, .3, .25);
  Object.assign(b, { x2: .75, y2: .1, bagHold: true, stopRun: true, menuR: .31, menuSens: 2.25, holdMs: 700, repeatMs: 90, mode: P.MODE_REPEAT });
  r.nodes[1].holdMs = 300;                             // 「放開才點」不用等待時間，只有編輯資料留著
  r.nodes.push(b);
  r.nodes.forEach((k, i) => k.size = .03 + i * .02);
  assert.deepStrictEqual(Array.from(P.toFull(r)), Array.from(p6), '網頁和 APP 寫出的編輯資料不同');
  const g = P.fromBytes(p6);
  assert.deepStrictEqual(P.fromBytes(P.toFull(g)), g);
  for (const k of ['joyOn', 'lookOn', 'sprintOn', 'joyRangeOn', 'joyCodes', 'sprintReach', 'rotation', 'screenW']) assert.deepStrictEqual(g[k], r[k], k);
  for (const k of ['sprintSize', 'lookW', 'lookH', 'joyRangeX', 'joyRangeW', 'joyRangeH']) assert(Math.abs(g[k] - r[k]) < 1e-4, k);
  g.nodes.forEach((n, i) => { for (const k in n) assert(Math.abs(n[k] - r.nodes[i][k]) < 1e-4, i + k); });
  // 按鍵大小照板子的，不留這裡的；沒有編輯資料才留這裡的
  const mine = P.fromBytes(p6); mine.nodes.forEach(n => n.size = .2);
  assert(Math.abs(P.adopt(mine, p6).nodes[0].size - .03) < 1e-4 && P.adopt(mine, P.toBytes(g)).nodes[0].size === .2);
  for (let i = 0; i < p6.length; i++) if (i !== P.toBytes(g).length) assert.strictEqual(P.fromBytes(p6.subarray(0, i)), null, '截斷 ' + i);
  assert.strictEqual(P.fromBytes(new Uint8Array(0)), null);
  for (const b of [p1, p2, p3, p4, p5]) assert.deepStrictEqual(Array.from(P.toFull(P.fromBytes(P.toFull(P.fromBytes(b))))), Array.from(P.toFull(P.fromBytes(b))));
}
// 組合鍵（版本 4）：和 Dump.java 的 comboSample 相同
{
  const r = P.fromBytes(p3);
  r.nodes[1].combo = [0xE0]; r.nodes[4].combo = [0xF1, 0x14, 0xE1, 0x14, 0xF5, r.nodes[4].code];   // 重複、滾輪、主鍵自己都不算
  const bag = P.node(P.BAG, 0x09, .3, .3), door = P.node(P.HOLD, 0x09, .6, .6);
  bag.x2 = .7; bag.y2 = .2; r.nodes.push(bag, door);
  assert(P.uses(r, 0x09).length === 2 && !P.hasCombo(P.fromBytes(p3)));
  door.combo = [0xE0];
  assert(P.hasCombo(r) && P.nodeName(door) === '左Ctrl+F' && P.nodeName(bag) === 'F');
  assert.deepStrictEqual(P.uses(r, 0x09), ['按鍵（背包）']); assert.strictEqual(P.uses(r, 0x09, [0xE0]).length, 1);
  assert.strictEqual(P.comboWarn(r, door), '');
  r.nodes[5].code = 0xE0; assert(P.comboWarn(r, door).startsWith('「左Ctrl」自己也用於：')); r.nodes[5].code = 0xE1;
  assert(P.comboNote(door).includes('先按住「左Ctrl」，再按「F」') && P.comboNote(bag).includes('左Ctrl'));
  const b = P.toFull(r);
  assert.deepStrictEqual(Array.from(b), Array.from(p7), '組合鍵：網頁和 APP 寫出的鍵位不同');
  const g = P.fromBytes(p7);
  assert(b[2] === 4 && String(g.nodes[4].combo) === String([0x14, 0xE1, 0xF1]) && String(g.nodes[8].combo) === '224' && !g.nodes[7].combo.length);
  assert.deepStrictEqual(Array.from(P.toFull(g)), Array.from(p7));
  for (let i = 0; i < p7.length; i++) if (i !== P.toBytes(g).length) assert.strictEqual(P.fromBytes(p7.subarray(0, i)), null, '截斷 ' + i);
  for (const [at, v] of [[21, 1], [18, 0xF5]]) { const x = p7.slice(); x[52 + at] = v; assert.strictEqual(P.fromBytes(x), null); }
  // 同一個主鍵兩個按鍵：沿用大小時認得出哪個是哪個
  const mine = P.fromBytes(p7); mine.nodes[7].size = .11; mine.nodes[8].size = .12;
  const web = P.fromBytes(p7); web.nodes[8].x = .3; web.nodes[8].y = .3; web.nodes[7].type = P.HOLD; mine.nodes[7].type = P.HOLD;
  const got = P.adopt(mine, P.toBytes(web)); assert(got.nodes[7].size === .11 && got.nodes[8].size === .12);
  // 舊存檔沒有 combo 這一項
  const o = JSON.parse(JSON.stringify(r)); o.nodes.forEach(n => delete n.combo);
  assert(P.toBytes(o)[2] === 3 && P.comboOf(o.nodes[0]).length === 0);
}
// 長短按和專用按鈕（版本 5）：和 Dump.java 的 press 相同
{
  const r = P.fromBytes(p3), bag = P.node(P.BAG, 0x09, .3, .3); bag.x2 = .7; bag.y2 = .2; bag.bagHold = true; r.nodes.push(bag);
  assert(!P.hasPress(r) && !P.pairOf(r, bag));
  bag.press = P.SHORT; bag.split = 300; bag.role = 7;
  const l = P.addPair(r, bag);
  assert(l.press === P.LONG && l.split === 300 && P.pairOf(r, bag) === l && P.pairOf(r, l) === bag);
  assert(P.uses(r, 9, [], P.SHORT).length === 1 && P.uses(r, 9, [], P.LONG).length === 1 && P.uses(r, 9).length === 2);
  l.holdMs = 500; P.setSplit(r, l, 183); assert(bag.split === 180 && l.split === 180);
  const c = P.node(P.HOLD, 0x09, .5, .1); c.combo = [0xE0]; c.press = P.LONG; c.split = 400; c.mode = P.MODE_REPEAT; r.nodes.push(c);
  assert(P.splitOf(r, c) === 400 && P.splitOf(r, bag) === 180 && !P.pairOf(r, c));
  const w = P.node(P.HOLD, 0xF5, .1, .1), m = P.node(P.MENU, 0x0B, .1, .2); w.press = P.SHORT; m.press = P.LONG; r.nodes.push(w, m);
  const [z, fresh] = P.addRole(r, 5, .9, .9); z.press = P.SHORT; z.mode = P.MODE_TAP_PRESS;
  assert(fresh && z.code === 0x1D && z.stopRun && P.caption(z) === '趴下・短按' && P.caption(bag) === '互動・短按' && P.caption(l) === '長按' && P.caption(r.nodes[0]) === '');
  assert(P.pressNote(r, bag).includes('180 ms 以內放開') && P.pressNote(r, l).startsWith('按滿 180 ms'));
  assert.deepStrictEqual(Array.from(P.toFull(r)), Array.from(p8), '長短按：網頁和 APP 寫出的鍵位不同');
  const g = P.fromBytes(p8);
  assert(p8[2] === 5 && g.nodes[7].press === P.SHORT && g.nodes[7].bagHold && g.nodes[7].role === 7 && g.nodes[8].split === 180 && g.nodes[8].holdMs === 500 && g.nodes[12].role === 5);
  assert.deepStrictEqual(Array.from(P.toFull(g)), Array.from(p8));
  for (let i = 0; i < p8.length; i++) if (i !== P.toBytes(g).length) assert.strictEqual(P.fromBytes(p8.subarray(0, i)), null, '截斷 ' + i);
  { const x = p8.slice(); x[52 + 7 * 22 + 10] = 96; assert.strictEqual(P.fromBytes(x), null); }
  { const x = p8.slice(); x[52 + 7 * 22 + 16] = 200; assert.strictEqual(P.fromBytes(x).nodes[7].role, 0); }
  const d = P.defaults(), [f, isNew] = P.addRole(d, 1, .5, .5);
  assert(!isNew && f === d.nodes[0] && d.nodes.length === 5 && P.toBytes(d)[2] === 3 && P.roleName(P.fromBytes(P.toBytes(d)).nodes[0]) === '開火');
  assert(P.addRole(d, 1, .5, .5)[0].code === 0 && d.nodes.length === 6 && P.addRole(d, 8, .5, .5)[0].type === P.BAG);
  const roles = P.ROLES.map((o, i) => o ? `${i}${o[0]},${o[1]},${o[2]},${o[3]};` : '').join('');
  assert.strictEqual(roles, fs.readFileSync(process.argv[9] + '.roles', 'utf8'), '專用按鈕的清單和 APP 不同');
}
console.log('網頁鍵位格式與 APP 一致');

// 直接試首次讀板子的流程，空板依系統決定，已存的 0/1/2 不受預設值影響。
async function checkInitialLook() {
  const html = fs.readFileSync('touch-side/web/CHY.html', 'utf8');
  const body = html.slice(html.indexOf('async function fetchProfile()'), html.indexOf('async function load()'));
  assert(html.includes('\nloadFirst();\n') && body.includes('function loadFirst()'));
  const read = new Function('P', 'fetch', 'initial', `
    "use strict";
    let p = P.defaults(), rev, board, seen, appChanged, sel, loading = null, ready = !initial;
    const hist = [], hex = String, commit = () => {}, panel = commit, rotation = commit, layout = commit;
    function toast(message) { throw new Error(message); }
    ${body}
    return loadFirst().then(() => { if (!ready) throw new Error('沒讀到'); return p.lookMode; });
  `);
  for (const mode of [0, 1]) {
    const headers = new Map([['X-Look-Mode', String(mode)]]);
    const get = b => async () => ({ ok: true, headers, arrayBuffer: async () => new Uint8Array(b).buffer });
    assert.strictEqual(await read(P, get([]), true), mode);
    assert.strictEqual(await read(P, get([]), false), 0);
    for (const lookMode of [0, 1, 2]) {
      const b = P.toBytes({ ...P.defaults(), lookMode });
      assert.strictEqual(await read(P, get(b), true), lookMode);
    }
  }
}
checkInitialLook().catch(err => { console.error(err); process.exitCode = 1; });
