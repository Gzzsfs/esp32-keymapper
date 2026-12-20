/* 同一套測試判讀用於現場頁及本機匯總。切勿把原始日誌或聊天內容放入回報。 */
'use strict';
const HubCheck = (() => {
  const empty = '未测';
  const solo = [empty, '能移动', '不能移动'];
  const pair = [empty, '都能用', '仅键盘', '仅鼠标', '都不能'];
  const choices = {
    port: ['2', '3', '4'],
    mouse: ['不清楚', '有线鼠标', '独立无线接收器', '键鼠共用接收器'],
    hub: ['不清楚', '普通 USB 2.0', '普通 USB 3.x', '带读卡器或网卡', '串接多个 Hub', '其他'],
    power: ['不清楚', '没有独立供电', '有独立供电'],
    app: ['没查看', '识别失败', '只认到 Hub', '设备太多', '过流或已限流', '收不到 A 板', '显示正常', '其他'],
    one: solo, other: solo, normal: pair, swap: pair, hot: pair, pc: solo
  };
  const resultKeys = ['one', 'other', 'normal', 'swap', 'hot', 'pc'];
  const pairKeys = ['normal', 'swap', 'hot'];
  const shared = data => data.mouse === choices.mouse[3];
  const defaultCase = () => Object.fromEntries(Object.entries(choices).map(([k, values]) => [k, values[0]]));
  const tested = (data, k) => choices[k].indexOf(data[k]) > 0;
  const count = data => resultKeys.filter(k => tested(data, k) && !(shared(data) && pairKeys.includes(k))).length;
  const titles = {
    stop: '出现过流提示', first: '两件同接时仅 1 号口有输入', other: '两件同接时仅对照口有输入', single: '对照口单插失败',
    oneBad: '1 号口单插失败', bothBad: '两个口单插都失败', followsK: '对调后仍只有键盘可用',
    followsM: '对调后仍只有鼠标可用', hot: '后插才失败', cold: '后插后恢复', mixed: '两件同接时异常',
    ok: '本轮未复现', only: '单插测试完成', incomplete: '还需要一次对照', start: '等待测试结果'
  };
  const notes = {
    stop: '先断电，停止反复插拔。保留扩展坞型号和供电方式。',
    single: '用同一只鼠标单独换口就有差异。先排查该口是否支持数据和扩展坞的启动过程。',
    oneBad: '同一只鼠标在对照口能用。检查 1 号口的数据连接。',
    bothBad: '先查鼠标直连 A 板能否使用，再查转接线和供电。',
    first: '键鼠对调后，可用的设备仍在 1 号口。请保留两次接法和单插结果。',
    other: '键鼠对调后，可用的设备仍在对照口。检查 1 号口单插和接线。',
    followsK: '鼠标换到 1 号口也没响应。先查鼠标、接收器和同时接入时的识别过程。',
    followsM: '键盘换到对照口也没响应。先查键盘模式和同时接入时的识别过程。',
    hot: '同时开机正常。请记录键盘先开机、再插鼠标时的表现。',
    cold: '键盘先开机，等 5 秒再插鼠标，这轮能同时使用。可暂时沿用这个顺序。',
    mixed: '先确认两个口单插能否使用，再对调键鼠。仅凭这一轮无法确定原因。',
    ok: '保留这次的扩展坞和键鼠信息，方便对照其他组合。',
    only: '共用接收器只占一个口，这轮只比较了单插。',
    incomplete: '不方便测试的项可以留空，已测部分也能复制。',
    start: '先从 1 号口单插开始。灯亮不代表能传数据。'
  };
  function classify(d, over = false) {
    const single = shared(d);
    const [a, b, n, r, h] = ['one', 'other', 'normal', 'swap', 'hot'].map(k => choices[k].indexOf(d[k]));
    if (over || d.app === choices.app[4]) return 'stop';
    if (a === 2 && b === 2) return 'bothBad';
    if (a === 1 && b === 2) return 'single';
    if (a === 2 && b === 1) return 'oneBad';
    if (!single) {
      if (n === 2 && r === 3) return 'first';
      if (n === 3 && r === 2) return 'other';
      if (n === 2 && r === 2) return 'followsK';
      if (n === 3 && r === 3) return 'followsM';
      if (n > 1 && h === 1) return 'cold';
      if (n === 1 && h > 1) return 'hot';
      if (n > 1 || r > 1 || h > 1) return 'mixed';
    }
    if (a === 1 && b === 1) {
      if (single) return 'only';
      if (n === 1 && r === 1) return 'ok';
    }
    return count(d) ? 'incomplete' : 'start';
  }
  function advice(d, over) {
    const key = classify(d, over);
    const details = [notes[key]];
    if (key !== 'stop' && d.pc === solo[2]) details.push('电脑上同一口也不通，请先核对扩展坞的数据口。');
    if (key !== 'stop' && !shared(d) && d.normal !== empty && d.normal !== pair[1] && d.hot === pair[1] && key !== 'cold') {
      details.push('这次键盘先开机、5 秒后再插鼠标能恢复。');
    }
    if (d.app === choices.app[6] && ['single','first','other','followsK','followsM','oneBad','bothBad'].includes(key)) {
      details.push('旧版即使只收到一件设备也可能显示正常，请以实际操作为准。');
    }
    if (key !== 'stop' && d.app === choices.app[5]) details.push('请先确认 A、B 板的连接和供电，暂时无法区分扩展坞与板间连接问题。');
    return {key, title: titles[key].replace('对照口', d.port + ' 号口'), text: details.join(' ')};
  }

  // 僅保留計數及有限的邏輯埠標記，嚴禁輸出原始行、按鍵值、位移、MAC 或其他裝置識別資料。
  const builds = {'f4c4807':'12-10', 'a9a1e88':'12-15', 'dd37e26':'12-16或17',
    '89cb109':'12-18', '739161c':'12-19', '9578cdb':'r1', '21f84f0':'r1',
    'b47fde9':'r2', '0a6e7c6':'r3', '7d5f5bb':'r4', '6ecaf63':'r5'};
  const statKeys = ['枚举失败','重置失败','控制失败','通道耗尽','常驻已满','接口拒开','传输错误','重试','过流','欠压','忽略非键鼠','停用端口','供电中断','描述符异常','EP0满提示','枚举中止','仅见Hub提示','通道不足提示','识别失败提示','根口已连接','控制STALL','端口控制中止','Hub等待拔出','中断端点异常'];
  function newLog() {
    const stats = Object.fromEntries(statKeys.map(x => [x, 0]));
    const ports = new Map();
    let lines = 0, board = '', build = '', version = '', high = -1, busy = -1, wait = -1, hubs = -1;
    let key = false, motion = false, confirmed = false, remain = '', dropping = false;
    // 舊版 Stage PORT_FEATURE 包含 SET 和 CLEAR。只辨識同一 Hub 的短序列，不能推論特定埠或特定請求。
    let stalled = null;
    function place(hub, port, type) {
      const h = hub ? Number(hub) : 0, p = Number(port);
      if (h > 127 || p < 1 || p > 31) return;
      const name = (h ? 'H' + h : 'H?') + '/' + p;
      if (!ports.has(name) && ports.size < 16) ports.set(name, new Set());
      if (ports.has(name)) ports.get(name).add(type);
    }
    function line(text) {
      const s = text.replace(/\x1b\[[0-9;]*[a-z]/ig, '').trim();
      if (!s || s.length > 1500) return;
      lines++;
      if (/Project name:\s*(touch_side|p4_single|touch_test)|(?:^|\s)(?:touch|p4test):|#TOUCH |#SCHED |esp32[-_]?p4|通道\s*\d+\/16\b/i.test(s)) {
        board = 'other';
        return;
      }
      if (board === 'other') return;
      if (/Project name:\s*input_side|(?:^|\s)input:|等待鍵鼠接入|USB 狀態：|USB端口：|Hub (?:\d+ )?第 \d+ 口的設備識別失敗/.test(s)) board = 'a';
      if (/Project name:\s*input_side|USB端口：供電位=|通道\s*[0-8]\/8\b/.test(s)) confirmed = true;
      const v = s.match(/App version:\s*v[\d.]+-\d+-g([a-f0-9]{7})(?:-dirty)?\b/i);
      if (v) {
        const id = v[1].toLowerCase();
        if (version && version !== id) version = 'mixed';
        else version = id;
        build = builds[version] || '';
      }
      const old = s.match(/Hub (?:(\d{1,3}) )?第 (\d{1,3}) 口的設備識別失敗/);
      const tag = s.match(/\[(\d{1,3}):(\d{1,3})\]/);
      const cfg = s.match(/Hub (\d{1,3}) 第 (\d{1,3}) 口 → 設備 \d{1,3}，(LS|FS)\b/);
      if (old) {
        stats.枚举失败++; place(old[1], old[2], '失败');
        const speed = s.match(/識別失敗，(LS|FS)，/);
        if (speed) place(old[1], old[2], speed[1]);
      }
      if (tag && /(?:LS|FS) Reset \d+\/\d+/.test(s)) place(tag[1], tag[2], s.includes('LS Reset') ? 'LS' : 'FS');
      if (cfg) place(cfg[1], cfg[2], cfg[3]);
      // IDF 舊版在已 ENABLED 的埠被要求停用時也會列印 reset attempts，不能算重置失敗。
      if (/Port disabled, reset attempts=|已停用該口/.test(s)) stats.停用端口++;
      if (/電源中斷=1/.test(s)) stats.供电中断++;
      if (/Hub 描述符不完整|Hub Descriptor has wrong bDescriptorType/.test(s)) stats.描述符异常++;
      if (/EP0 通道滿/.test(s)) stats.EP0满提示++;
      if (/枚舉中止/.test(s)) stats.枚举中止++;
      if (/Unable to reset the device/.test(s)) {
        stats.重置失败++; if (tag) place(tag[1], tag[2], '重置失败');
      }
      if (/埠控制失敗|無法確認關口|Hub 中斷重啟失敗/.test(s)) {
        stats.控制失败++; if (tag) place(tag[1], tag[2], '控制失败');
      }
      const failed = s.match(/\[(\d{1,3})\] Control request bad transfer status (\d+)\b/);
      const waiting = s.match(/\[(\d{1,3})\] Device is not working properly, wait device removal/);
      if (stalled && (lines - stalled.at > 6 || /ESP-ROM:|Project name:|App version:|重新連接 USB 口/.test(s))) stalled = null;
      if (failed) {
        board = 'a'; stats.控制失败++;
        stalled = failed[2] === '4' ? {hub:failed[1], at:lines, feature:false} : null;
        if (stalled) stats.控制STALL++;
      } else if (stalled && /Stage \S+ FAILED/.test(s)) {
        if (s.includes('Stage PORT_FEATURE FAILED') && !stalled.feature) stalled.feature = true;
        else stalled = null;
      } else if (waiting) {
        board = 'a'; stats.Hub等待拔出++;
        if (stalled && stalled.hub === waiting[1] && stalled.feature) stats.端口控制中止++;
        stalled = null;
      }
      if (/EXT_HUB:.*(?:EP1 (?:Error|STALL)|Interrupt transfer failed|Failed to submit in urb)/.test(s)) stats.中断端点异常++;
      if (/USB 狀態：只認到 Hub/.test(s)) stats.仅见Hub提示++;
      if (/USB 狀態：設備太多，USB 通道用完/.test(s)) stats.通道不足提示++;
      if (/USB 狀態：設備識別失敗/.test(s)) stats.识别失败提示++;
      if (/USB端口：供電位=\d 已連接=1/.test(s)) stats.根口已连接++;
      if (/No more HCD channels available/.test(s)) stats.通道耗尽++;
      if (/常駐端點已滿/.test(s)) stats.常驻已满++;
      if (/設備 \d+ 介面 \d+ 打不開/.test(s)) stats.接口拒开++;
      if (/設備 \d+ 傳輸錯誤/.test(s)) stats.传输错误++;
      if (/單口重新枚舉|重新連接 USB 口|USB 驅動沒有反應/.test(s)) stats.重试++;
      if (/鍵鼠口過流（|埠過流，|整座過流=1|USB 狀態：過流|EXT_HUB:.*Device has overcurrent!/.test(s)) {
        board = 'a'; stats.过流++;
      }
      if (/電壓不足重啟|Brownout detector was triggered/i.test(s)) stats.欠压++;
      if (/略過非鍵鼠|Hub 上有不是鍵鼠的設備/.test(s)) stats.忽略非键鼠++;
      const channels = s.match(/通道\s*([0-8])\/8\b/);
      if (channels) high = Math.max(high, Number(channels[1]));
      const hd = s.match(/USB 狀態：.*?、Hub (\d{1,3})、通道/);
      if (hd && +hd[1] <= 127) hubs = Math.max(hubs, +hd[1]);
      const ep = s.match(/常駐 (\d+)、EP0 忙 (\d+) 未綁 (\d+) 等待 (\d+)/);
      if (ep && channels && +ep[1] <= 7 && +ep[1] + +ep[2] <= +channels[1] && +ep[4] <= +ep[3] && +ep[3] <= 127) {
        busy = Math.max(busy, +ep[2]); wait = Math.max(wait, +ep[4]);
      }
      const k = s.match(/修飾鍵 ([A-Fa-f0-9]{2})\s+按鍵 ((?:[A-Fa-f0-9]{2}\s+){6})鼠標鍵/);
      if (k && /[1-9a-f]/i.test(k[1] + k[2])) key = true;
      const m = s.match(/鼠標 \d+ Hz\s+位移 \((-?\d+),\s*(-?\d+)\)/);
      if (m && (+m[1] !== 0 || +m[2] !== 0)) motion = true;
    }
    function feed(chunk) {
      // 只暫存尚未換行的一小段。過長的二進位或非日誌資料整行略過。
      const parts = chunk.split(/\r\n|[\r\n]/);
      for (let i = 0; i < parts.length; i++) {
        if (!dropping) {
          remain += parts[i];
          if (remain.length > 1800) { dropping = true; remain = ''; }
        }
        if (i < parts.length - 1) {
          if (!dropping) line(remain);
          remain = ''; dropping = false;
        }
      }
    }
    function snapshot() {
      if (board === 'other') return {status: 'other', text: '像是 B 板或 P4，未加入报告。请核对 S3-A 的 COM 口。'};
      if (board !== 'a') return {status: 'empty', text: lines ? '尚未看到 A 板标记，请检查接线。' : '还没收到 A 板日志，可先插入扩展坞。'};
      const fields = [];
      if (!confirmed) fields.push('板型=未核实');
      if (version === 'mixed') fields.push('A版本=多版混合');
      else if (build) fields.push('A版本=' + build);
      if (hubs >= 0) fields.push('Hub数最高=' + hubs);
      if (high >= 0) fields.push('通道最高=' + high + '/8');
      if (busy >= 0) fields.push('EP0忙最高=' + busy, '等待最高=' + wait);
      for (const [name, n] of Object.entries(stats)) if (n) fields.push(name + '=' + n);
      if (ports.size) fields.push('逻辑口=' + Array.from(ports, ([name, types]) => name + ':' + Array.from(types).join('/')).join(','));
      if (key || motion) fields.push('活动=' + (key && motion ? '键盘和鼠标' : key ? '键盘' : '鼠标'));
      return {status: 'a', text: fields.length ? fields.join('｜') : '已见A板，未见可归类事件', over: stats.过流 > 0, halted: stats.端口控制中止 > 0, confirmed};
    }
    return {feed, snapshot, finish() { feed('\n'); return snapshot(); }};
  }

  const fields = {one:'1单', other:'对照单', normal:'正接', swap:'对调', hot:'后插', pc:'电脑', mouse:'鼠标', hub:'扩展坞', power:'供电', app:'界面'};
  function modelLabel(text) {
    const xm = String(text || '').trim();
    if (!xm) return '';
    if (!/^[\p{L}\p{N}][\p{L}\p{N} .()（）+/_-]{0,31}$/u.test(xm) ||
        /[0-9]{9,}|(?:密码|密碼|账号|帳號|电话|電話|姓名|微信|序列号|序號|邮箱|郵箱)/.test(xm.normalize('NFKC').replace(/[\s()+._/-]/g, ''))) return '';
    return xm;
  }
  function report(d, log, model) {
    const parts = ['【S3自检】对照口=' + d.port];
    for (const [k, name] of Object.entries(fields)) {
      if (shared(d) && pairKeys.includes(k)) continue;
      parts.push(name + '=' + d[k]);
    }
    if (modelLabel(model)) parts.push('型号=' + modelLabel(model));
    const result = [parts.join('｜')];
    if (log && log.status === 'a') result.push('【A板】' + log.text);
    return result.join('\n');
  }
  return {empty, choices, resultKeys, pairKeys, shared, defaultCase, count, titles, classify, advice, newLog, statKeys,
    fields, modelLabel, report, builds};
})();
