// 更新固件：認出選的檔案是哪塊板、哪一版，並取出要送給板子的部分。S3-B 和 P4 同一份（P4 編譯時不換字）。
// 固件庫的檔案是從 0x0 開始的完整固件（啟動程式＋分區表＋程式），網頁只送 0x10000 之後的程式，鍵位不會動。
(function (g) {
  const APP = 0x10000, TABLE = 0x8000;
  const BOARDS = { input_side: 'S3-A', touch_side: 'S3-B', p4_single: 'P4' };
  const MARK = 'KMOTA' + '=1';                        // 拆開寫：網頁本身也在固件檔裡，不要讓它被當成記號
  const bytes = s => Array.from(s, c => c.charCodeAt(0));
  function find(u8, text) {
    const t = bytes(text);
    for (let i = u8.indexOf(t[0]); i >= 0 && i + t.length <= u8.length; i = u8.indexOf(t[0], i + 1)) {
      let k = 1;
      while (k < t.length && u8[i + k] === t[k]) k++;
      if (k === t.length) return i;
    }
    return -1;
  }
  const str = (u8, at, n) => { let s = ''; for (let i = at; i < at + n && u8[i]; i++) s += String.fromCharCode(u8[i]); return s; };
  /** 沿著段檔頭算出程式該有多長；0 = 段檔頭不對或檔案少一截（下載沒完成） */
  function length(a) {
    const v = new DataView(a.buffer, a.byteOffset, a.length);
    let at = 24;
    for (let k = a[1]; k > 0; k--) { if (at + 8 > a.length) return 0; at += 8 + v.getUint32(at + 4, true); }
    const end = Math.floor((at + 16) / 16) * 16 + (a[23] ? 32 : 0);
    return a[1] && a[1] <= 16 && end <= a.length ? end : 0;
  }
  /** 回傳 { app, board, fw } 或 { error }。me：這塊板（'S3-B' 或 'P4'）；room：板子能放多大 */
  function parse(u8, me, room) {
    const app = u8[TABLE] === 0xAA && u8[TABLE + 1] === 0x50 ? u8.subarray(APP) : u8;
    if (app.length < 4096 || app[0] !== 0xE9 || app[32] !== 0x32 || app[33] !== 0x54 || app[34] !== 0xCD || app[35] !== 0xAB)
      return { error: '這不是固件檔。請從固件庫下載 ' + me + ' 的固件（.bin）。' };
    const board = BOARDS[str(app, 80, 32)];
    if (board !== me) return { error: board === 'S3-A' ? '這是 S3-A 的固件。S3-A 沒有無線更新，要用電腦或安卓手機燒錄。'
      : '這是' + (board ? ' ' + board + ' ' : '別的板子') + '的固件，這塊板是 ' + me + '。' };
    if (!length(app)) return { error: '固件檔不完整，請重新下載。' };
    if (find(app, MARK) < 0) return { error: '這一版固件太舊，還沒有無線更新，不能從網頁裝回去。要換回舊版請用電腦燒錄。' };
    if (app.length > room) return { error: '固件太大，這塊板放不下。' };
    const at = find(app, 'KMFW='), fw = at < 0 ? 0 : Number(str(app, at + 5, 10)) || 0;
    return { app, board, fw };
  }
  const WHY = { table: '這塊板還是舊的分區，要先用電腦或安卓手機燒一次完整固件，以後就能在這裡更新。', file: '這不是固件檔。', board: '這不是這塊板的固件。',
    size: '固件太大，這塊板放不下。', net: '傳到一半斷線了，板上還是原來的固件，請再試一次。', wait: '板子剛更新完還在確認，等 20 秒再試。',
    flash: '寫入閃存失敗，板上還是原來的固件，請再試一次。', old: '這一版固件太舊，還沒有無線更新。', bad: '固件檔損壞，請重新下載。板上還是原來的固件。' };
  const why = e => WHY[e] || '更新沒有完成，板上還是原來的固件，請再試一次。';
  /** 2026122501 → 2026-12-25 第 1 版 */
  const name = fw => fw > 2e9 ? String(fw).replace(/^(\d{4})(\d\d)(\d\d)(\d\d)$/, (_, y, m, d, n) => `${y}-${m}-${d} 第 ${+n} 版`) : '未知版本';
  g.Ota = { parse, why, name, find };
  if (typeof module !== 'undefined') module.exports = g.Ota;
})(typeof window !== 'undefined' ? window : globalThis);
