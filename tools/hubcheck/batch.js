/* 匯總只讀明確的回報格式。未知欄位、被截斷的回覆或混雜其他對話時，避免自行補猜。 */
'use strict';
const HubBatch = (() => {
  const H = HubCheck;
  const names = {
    single:'僅對照口單插失敗', oneBad:'僅第 1 口單插失敗', bothBad:'兩口單插皆失敗',
    first:'兩件同接僅第 1 口有反應', other:'兩件同接僅對照口有反應',
    followsK:'對調後仍只有鍵盤', followsM:'對調後仍只有滑鼠', hot:'後插才失敗',
    cold:'後插恢復', mixed:'兩件同接異常，尚未分型', ok:'四項皆通過', only:'共用接收器兩口皆通過',
    start:'只有補充資訊', incomplete:'對照不足', stop:'有過流提示'
  };
  const note = {
    single:'先查同一隻滑鼠在電腦上能否使用該口。若能用，對照 A 板的上電、重置和枚舉日誌。',
    first:'看兩個口單插是否都通。兩口都通才優先對照通道分配、同時枚舉及低速排程。',
    followsK:'先查滑鼠直連與複合接收器的介面。', followsM:'先查鍵盤直連及複合介面。',
    cold:'比較一起開機和延後接入。', hot:'檢查熱插拔通知和可用通道。',
    stop:'請現場先斷電，停止換插。電壓不足重啟也可能觸發相同提示。'
  };
  const byField = Object.fromEntries(Object.entries(H.fields).map(([k,label]) => [label,k]));
  const pairs = {双:'都能用',都能:'都能用',都能用:'都能用',仅键盘:'仅键盘',仅鼠标:'仅鼠标',都不能:'都不能','-':H.empty,未测:H.empty};
  const single = {能:'能移动',不能:'不能移动','-':H.empty,未测:H.empty};
  const receivers = ['未知','有线','无线','共用'];

  function unpack(line) {
    const d = H.defaultCase();
    let model = '';
    const seen = new Set();
    for (const x of line.split(/[｜|]/)) {
      const [name, value, extra] = x.trim().split('=');
      if (!name || !value || extra !== undefined || seen.has(name)) return;
      seen.add(name);
      if (name === '型号') {
        model = H.modelLabel(value);
        if (!model) return;
      } else {
        const k = name === '对照口' ? 'port' : byField[name];
        if (!Object.hasOwn(H.choices, k) || !H.choices[k].includes(value)) return;
        d[k] = value;
      }
    }
    if (!seen.has('对照口')) return;
    for (const [k,name] of Object.entries(H.fields)) {
      if (seen.has(name) === (H.shared(d) && H.pairKeys.includes(k))) return;
    }
    return {d, model};
  }
  function brief(line) {
    const [tag, port, a, b, n, r, mouse, ...tail] = line.trim().split(/\s+/);
    if (tag !== 'S3' || !H.choices.port.includes(port) || !Object.hasOwn(single,a) || !Object.hasOwn(single,b)) return;
    if (n && (!Object.hasOwn(pairs,n) || !Object.hasOwn(pairs,r))) return;
    if (mouse && !receivers.includes(mouse)) return;
    const d = H.defaultCase();
    Object.assign(d,{port, one:single[a], other:single[b], normal:n ? pairs[n] : H.empty, swap:r ? pairs[r] : H.empty,
      mouse:H.choices.mouse[receivers.indexOf(mouse || '未知')]});
    if (!H.count(d) || (H.shared(d) && (d.normal !== H.empty || d.swap !== H.empty))) return;
    const model = H.modelLabel(tail.join(' ').replace(/^型号=/,''));
    if (tail.length && !model) return;
    return {d,model};
  }
  const portTokens = ['LS','FS','失败','重置失败','控制失败'];
  function parseLog(text) {
    const values = {};
    if (text === '已见A板，未见可归类事件') return values;
    for (const part of text.split(/[｜|]/)) {
      const [k,v,extra] = part.split('=');
      if (!k || !v || extra !== undefined || Object.hasOwn(values,k)) return;
      if (H.statKeys.includes(k)) {
        if (!/^[1-9]\d{0,6}$/.test(v)) return;
      } else if (k === '板型') {
        if (v !== '未核实') return;
      } else if (k === 'A版本') {
        if (v !== '多版混合' && !Object.values(H.builds).includes(v)) return;
      } else if (k === '通道最高') {
        if (!/^[0-8]\/8$/.test(v)) return;
      } else if (['Hub数最高','EP0忙最高','等待最高'].includes(k)) {
        if (!/^\d{1,3}$/.test(v) || +v > (k === 'EP0忙最高' ? 8 : 127)) return;
      } else if (k === '活动') {
        if (!['键盘','鼠标','键盘和鼠标'].includes(v)) return;
      } else if (k === '逻辑口') {
        const labels = v.split(',');
        if (labels.length > 16) return;
        for (const label of labels) {
          const m = label.match(/^H(\?|\d{1,3})\/(\d{1,2}):(.+)$/);
          if (!m || (m[1] !== '?' && (+m[1] < 1 || +m[1] > 127)) || +m[2] < 1 || +m[2] > 31 ||
              !m[3].split('/').every(x => portTokens.includes(x))) return;
        }
      } else return;
      values[k] = v;
    }
    return values;
  }
  function parse(text) {
    const rows = [], invalid = [], detached = [];
    let recent;
    for (const [i, raw] of text.split(/\r\n?|\n/).entries()) {
      const line = raw.trim();
      if (!line) continue;
      if (line.startsWith('【A板】')) {
        const log = line.length <= 2500 && parseLog(line.slice('【A板】'.length));
        if (log && recent) recent.log = log;
        else detached.push(i+1);
        recent = null;
        continue;
      }
      recent = null;
      const marker = '【S3自检】';
      const at = line.indexOf(marker);
      if (at < 0 && !/^S3\s/.test(line)) continue;
      const row = line.length <= 700 && (at < 0 ? brief(line) : unpack(line.slice(at+marker.length)));
      if (row) {
        row.line = i + 1; rows.push(row); recent = row;
      } else invalid.push(i+1);
    }
    for (const row of rows) {
      row.key = H.classify(row.d, !!row.log?.过流);
      row.recovered = !H.shared(row.d) && H.choices.normal.indexOf(row.d.normal) > 1 && row.d.hot === '都能用';
      row.both = row.d.one === '能移动' && row.d.other === '能移动';
    }
    return {rows, invalid, detached};
  }
  function tally(rows, get) {
    const counts = new Map();
    for (const r of rows) {
      const value = get(r);
      if (value) counts.set(value, (counts.get(value)||0)+1);
    }
    return Array.from(counts).sort((a,b) => b[1]-a[1]);
  }
  // 同一份回報的主要現象與板端訊號分開，避免把舊版的正常提示當作接法已通過。
  const signals = {
    '插口控制中止':r => !!r.log?.端口控制中止,
    '控制請求失敗':r => !!r.log?.控制失败,
    '枚舉或重置失敗':r => !!(r.log?.枚举失败 || r.log?.重置失败),
    '通道分配失敗':r => !!r.log?.通道耗尽,
    '介面顯示正常但有操作失敗':r => r.d.app === H.choices.app[6] &&
      ['one','other','normal','swap','hot'].some(k => H.choices[k].indexOf(r.d[k]) > 1),
    '後插恢復':r => r.recovered
  };
  function stats(rows) {
    const criterion = f => rows.filter(f).length;
    return {
      total:rows.length, single:criterion(r => r.key === 'single'),
      first:criterion(r => r.key === 'first' && r.both),
      recovered:criterion(r => r.recovered), logs:criterion(r => !!r.log),
      pcOK:criterion(r => r.key === 'single' && r.d.pc === '能移动'),
      pcBad:criterion(r => r.key === 'single' && r.d.pc === '不能移动'),
      bad:criterion(r => r.log?.枚举失败), reset:criterion(r => r.log?.重置失败),
      halted:criterion(r => r.log?.端口控制中止), control:criterion(r => r.log?.控制失败),
      full:criterion(r => r.log?.通道耗尽), peak:criterion(r => r.log?.通道最高 === '8/8'),
      stop:criterion(r => r.key === 'stop'), low:criterion(r => r.log?.欠压)
    };
  }
  return {names,note,parse,tally,signals,stats};
})();
