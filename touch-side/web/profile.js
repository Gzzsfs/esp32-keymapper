// 網頁版的鍵位模型和按鍵名稱，與 android-app 的 Profile.java、Keys.java 一致。
// 二進位格式見 common/mapper/profile.c；改格式時三處一起改，再跑 tests/run.sh。
(function (root) {
  'use strict';
  const HOLD = 1, TOGGLE = 2, SWIPE = 3, MENU = 4, MAX_NODES = 40;
  const SIZE = .054;                                   // 按鍵圈預設半徑，相對螢幕短邊；只用來對準，不寫入板子
  // APP 用 32 位 float 計算，這裡照樣捨入，兩邊寫出的位元組才會完全相同
  const F = Math.fround, round = v => Math.floor(v + .5);

  // ------------------------------------------------------------ 按鍵名稱
  const KEYS = new Map();
  ['左鍵', '右鍵', '中鍵', '側鍵後', '側鍵前', '滾輪上', '滾輪下'].forEach((s, i) => KEYS.set(0xF0 + i, s));
  for (let i = 0; i < 26; i++) KEYS.set(0x04 + i, String.fromCharCode(65 + i));
  for (let i = 0; i < 10; i++) KEYS.set(0x1E + i, String((i + 1) % 10));
  ['Enter', 'Esc', '退格', 'Tab', '空格', '-', '=', '[', ']', '\\', '#', ';', "'", '`', ',', '.', '/', 'Caps']
    .forEach((s, i) => KEYS.set(0x28 + i, s));
  for (let i = 0; i < 12; i++) KEYS.set(0x3A + i, 'F' + (i + 1));
  ['Ins', 'Home', 'PgUp', 'Del', 'End', 'PgDn', '→', '←', '↓', '↑'].forEach((s, i) => KEYS.set(0x49 + i, s));
  ['左Ctrl', '左Shift', '左Alt', '左Win', '右Ctrl', '右Shift', '右Alt', '右Win'].forEach((s, i) => KEYS.set(0xE0 + i, s));

  const range = (...r) => { const o = []; for (let i = 0; i < r.length; i += 2) for (let c = r[i]; c <= r[i + 1]; c++) o.push(c); return o; };
  const GROUPS = [
    ['鼠標', range(0xF0, 0xF6)],
    ['常用', [0x2C, 0x2B, 0x28, 0x29, 0xE0, 0xE1, 0xE2, 0xE3, 0xE4, 0xE5, 0xE6, 0xE7, 0x39, 0x2A]],
    ['字母', range(0x04, 0x1D)],
    ['數字', range(0x1E, 0x27)],
    ['符號', range(0x2D, 0x38)],
    ['功能與方向', range(0x3A, 0x45, 0x49, 0x52)],
  ];
  const keyName = c => !c ? '未設定' : KEYS.get(c) || '0x' + c.toString(16).toUpperCase().padStart(2, '0');

  // 電腦鍵盤 KeyboardEvent.code -> HID usage（在電腦瀏覽器上直接按鍵綁定）
  const CODES = {};
  for (let i = 0; i < 26; i++) CODES['Key' + String.fromCharCode(65 + i)] = 0x04 + i;
  for (let i = 0; i < 10; i++) CODES['Digit' + ((i + 1) % 10)] = 0x1E + i;
  ['Enter', 'Escape', 'Backspace', 'Tab', 'Space', 'Minus', 'Equal', 'BracketLeft', 'BracketRight', 'Backslash', 'IntlHash',
    'Semicolon', 'Quote', 'Backquote', 'Comma', 'Period', 'Slash', 'CapsLock'].forEach((s, i) => CODES[s] = 0x28 + i);
  for (let i = 0; i < 12; i++) CODES['F' + (i + 1)] = 0x3A + i;
  ['Insert', 'Home', 'PageUp', 'Delete', 'End', 'PageDown', 'ArrowRight', 'ArrowLeft', 'ArrowDown', 'ArrowUp'].forEach((s, i) => CODES[s] = 0x49 + i);
  ['ControlLeft', 'ShiftLeft', 'AltLeft', 'MetaLeft', 'ControlRight', 'ShiftRight', 'AltRight', 'MetaRight'].forEach((s, i) => CODES[s] = 0xE0 + i);

  // ------------------------------------------------------------ 鍵位
  function node(type, code, x, y) {
    return { type, code, x, y, x2: Math.min(1, F(F(x) + F(.1))), y2: y, size: SIZE, menuR: .2, menuSens: 1 };
  }

  function blank() {
    return {
      rotation: 1, screenW: 2400, screenH: 1080,
      toggleCode: 0x35, cursorX: .5, cursorY: .5, sprintAngle: 45, touchMs: 0,
      joyOn: true, lookOn: true, joyCodes: [0x1A, 0x04, 0x16, 0x07],
      joyX: .17, joyY: .72, joyR: .14, sprintOn: false, sprintReach: 2.8,
      lookX: .48, lookY: .12, lookW: .34, lookH: .62, sensX: 1, sensY: 1, lookMode: 0,
      nodes: [],
    };
  }

  function defaults() {
    const p = blank();
    p.nodes.push(node(HOLD, 0xF0, .88, .62), node(HOLD, 0xF1, .80, .40), node(HOLD, 0x2C, .93, .80),
                 node(HOLD, 0x06, .84, .90), node(HOLD, 0x15, .74, .88));
    return p;
  }

  const sprintY = p => Math.max(0, p.joyY - p.joyR * p.sprintReach);

  function uses(p, code) {
    const u = [];
    if (!code) return u;
    const dir = ['移動・上', '移動・左', '移動・下', '移動・右'], type = ['', '按住', '切換', '滑動', '多功能'];
    if (p.joyOn) p.joyCodes.forEach((c, i) => { if (c === code) u.push(dir[i]); });
    if (p.joyOn && p.sprintOn && (code === 0xE1 || code === 0xE5)) u.push('Shift 奔跑');
    if (p.toggleCode === code) u.push('顯示／隱藏游標');
    for (const n of p.nodes) if (n.code === code) u.push('按鍵（' + type[n.type] + '）');
    return u;
  }

  // Java 的 Math.round：.5 往正無窮

  function toBytes(p) {
    const o = [];
    const u8 = v => o.push(v & 0xFF);
    const u16 = v => { v = Math.max(0, Math.min(65535, v)); o.push(v & 0xFF, v >> 8); };
    const frac = v => u16(round(F(F(v) * 65535)));
    const n = Math.min(p.nodes.length, MAX_NODES);
    u8(0x4B); u8(0x4D); u8(2);
    u8(p.rotation); u8(p.toggleCode); u8(n);
    u16(p.screenW); u16(p.screenH);
    for (const c of p.joyCodes) u8(p.joyOn ? c : 0);
    frac(p.joyX); frac(p.joyY); frac(p.joyR);
    frac(p.lookX); frac(p.lookY); frac(p.lookOn ? p.lookW : 0); frac(p.lookOn ? p.lookH : 0);
    u16(round(F(F(p.sensX) * 256))); u16(round(F(F(p.sensY) * 256)));
    u16(p.lookMode); u16(p.sprintOn ? round(F(F(p.sprintReach) * 100)) : 0);
    frac(p.cursorX); frac(p.cursorY);
    u8(Math.max(0, Math.min(80, p.sprintAngle))); u8(Math.max(0, Math.min(20, p.touchMs || 0))); u16(0);
    for (let i = 0; i < n; i++) {
      const k = p.nodes[i];
      u8(k.type); u8(k.code); frac(k.x); frac(k.y);
      if (k.type === MENU) { frac(k.menuR); u16(round(F(F(k.menuSens) * 256))); }
      else { frac(k.x2); frac(k.y2); }
    }
    return new Uint8Array(o);
  }

  // 板子上的鍵位 -> 模型。按鍵大小、關閉的輪盤和視角原本的位置不在二進位裡，用預設值。不合法時回傳 null。
  function fromBytes(b) {
    if (!b || b.length < 36 || b[0] !== 0x4B || b[1] !== 0x4D || (b[2] !== 1 && b[2] !== 2)) return null;
    const v2 = b[2] === 2, head = v2 ? 44 : 36, count = b[5];
    const u16 = i => b[i] | b[i + 1] << 8, f = i => u16(i) / 65535;
    if (b[3] > 3 || count > MAX_NODES || b.length !== head + count * 10 || !u16(6) || !u16(8)) return null;
    const p = blank();
    p.rotation = b[3]; p.toggleCode = b[4];
    p.screenW = u16(6); p.screenH = u16(8);
    const codes = [b[10], b[11], b[12], b[13]];
    p.joyOn = codes.some(c => c);
    if (p.joyOn) p.joyCodes = codes;
    p.joyX = f(14); p.joyY = f(16); p.joyR = f(18);
    p.lookOn = u16(24) > 0;
    p.lookX = f(20); p.lookY = f(22);
    if (p.lookOn) { p.lookW = f(24); p.lookH = f(26); }
    p.sensX = u16(28) / 256; p.sensY = u16(30) / 256;
    p.lookMode = b[32] <= 2 ? b[32] : 0;
    const reach = u16(34);
    p.sprintOn = !b[33] && reach >= 110 && reach <= 800;
    if (p.sprintOn) p.sprintReach = reach / 100;
    if (v2) { p.cursorX = f(36); p.cursorY = f(38); p.sprintAngle = Math.min(80, b[40]); p.touchMs = b[41] <= 20 ? b[41] : 0; }
    for (let i = 0; i < count; i++) {
      const o = head + i * 10, k = node(b[o], b[o + 1], f(o + 2), f(o + 4));
      if (k.type < HOLD || k.type > (v2 ? MENU : SWIPE)) return null;
      if (k.type === MENU) { k.menuR = f(o + 6); k.menuSens = u16(o + 8) / 256; }
      else { k.x2 = f(o + 6); k.y2 = f(o + 8); }
      p.nodes.push(k);
    }
    return p;
  }

  // 換成板子上的鍵位，保留只存在這裡的東西，和 Profile.java 的 adopt 相同：
  // 按鍵大小（類型和按鍵相同、位置最近的那個）、關閉的視角範圍和輪盤按鍵、關閉時的奔跑距離。不合法時回傳 null。
  function adopt(old, b) {
    const q = fromBytes(b);
    if (!q) return null;
    if (!q.lookOn) { q.lookW = old.lookW; q.lookH = old.lookH; }
    if (!q.joyOn) q.joyCodes = old.joyCodes.slice();
    if (!q.sprintOn) q.sprintReach = old.sprintReach;
    const used = new Set();
    for (const k of q.nodes) {
      let best = -1, bestD = Infinity;
      old.nodes.forEach((n, i) => {
        const d = (n.x - k.x) ** 2 + (n.y - k.y) ** 2;
        if (!used.has(i) && n.type === k.type && n.code === k.code && d < bestD) { best = i; bestD = d; }
      });
      if (best >= 0) { used.add(best); k.size = old.nodes[best].size; }
    }
    return q;
  }

  const api = { adopt, HOLD, TOGGLE, SWIPE, MENU, MAX_NODES, SIZE, KEYS, GROUPS, CODES, keyName, node, blank, defaults, sprintY, uses, toBytes, fromBytes };
  if (typeof module !== 'undefined') module.exports = api; else root.Profile = api;
})(this);
