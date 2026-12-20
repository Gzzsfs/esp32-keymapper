'use strict';
(() => {
  const H = HubCheck, $ = id => document.getElementById(id);
  const say = (id, text) => { $(id).textContent = text; };
  const backup = '只复制当前对照口的结果，检查后手动发给售后。';
  const hasSerial = window.isSecureContext && !!navigator.serial;
  let port = '2', one = H.empty, cases = {}, logs = {}, session;
  const current = () => cases[port] || (cases[port] = H.defaultCase());
  const data = () => ({...current(), port, one, mouse:$('mouse').value, hub:$('hub').value,
    power:$('power').value, app:$('app').value});
  function button(parent, label, action) {
    const b = document.createElement('button');
    b.type = 'button'; b.textContent = label;
    b.addEventListener('click', action);
    parent.append(b);
    return b;
  }
  for (const k of ['mouse','hub','power','app']) {
    for (const value of H.choices[k]) $(k).add(new Option(value, value));
    $(k).addEventListener('change', () => {
      if (k === 'app') current().app = $('app').value;
      if (k === 'mouse') {
        if (H.shared(data())) for (const c of Object.values(cases)) for (const key of H.pairKeys) c[key] = H.empty;
        questions();
      }
      show();
    });
  }
  $('model').addEventListener('input', show);
  const fixed = document.createElement('span');
  fixed.textContent = '1 号基准'; fixed.className = 'fixed'; $('port').append(fixed);
  for (const p of H.choices.port) {
    const b = button($('port'), p + ' 号口', () => {
      port = p;
      $('app').value = current().app;
      questions(); show(); serialHint();
    });
    b.dataset.port = p;
  }

  function question(container, key, number, label) {
    const q = document.createElement('div'), title = document.createElement('div');
    const num = document.createElement('span'), buttons = document.createElement('div');
    q.className = 'question'; title.className = 'qtitle'; num.className = 'num';
    num.textContent = number; title.append(num,label); buttons.className = 'answers';
    buttons.setAttribute('role','group'); buttons.setAttribute('aria-label',label);
    for (const value of H.choices[key].slice(1)) {
      const b = button(buttons, value, () => {
        const next = data()[key] === value ? H.empty : value;
        if (key === 'one') one = next;
        else current()[key] = next;
        show();
      });
      b.dataset.key = key; b.value = value;
    }
    q.append(title,buttons); $(container).append(q);
  }
  function questions() {
    const shared = H.shared(data());
    say('stepsIntro', '每项先让整板和扩展坞断电，插好再上电，等 10 秒。' +
      (shared ? '共用接收器只测单插。' : '同时接键鼠时按住 W 并移鼠。') +
      '看实际动作，灯亮不算。再点一次可取消。');
    $('tests').replaceChildren(); $('pcTest').replaceChildren();
    question('tests','one','01','只在 1 号口插鼠标，其余口全空');
    question('tests','other','02','只在 ' + port + ' 号口插鼠标，1 号口也留空');
    if (!shared) {
      question('tests','normal','03','1 号口键盘，' + port + ' 号口鼠标');
      question('tests','swap','04','1 号口鼠标，' + port + ' 号口键盘');
      question('tests','hot','选测','键盘接 1 号口开机，5 秒后插 ' + port + ' 号口鼠标');
    }
    question('pcTest','pc','选测','扩展坞接电脑，鼠标单插 ' + port + ' 号口');
  }
  function show() {
    const d = data(), log = logs[port];
    const keys = H.shared(d) ? ['one','other'] : ['one','other','normal','swap'];
    const completed = keys.filter(k => d[k] !== H.empty).length;
    const a = H.advice(d, log && log.over), alarm = a.key === 'stop';
    say('count', '已测 ' + completed + ' / ' + keys.length);
    for (const b of document.querySelectorAll('[data-key]')) {
      b.setAttribute('aria-pressed', d[b.dataset.key] === b.value);
      b.disabled = alarm;
    }
    for (const b of document.querySelectorAll('[data-port]')) {
      b.setAttribute('aria-pressed', port === b.dataset.port); b.disabled = !!session;
    }
    $('badModel').hidden = !$('model').value.trim() || !!H.modelLabel($('model').value);
    say('finding',a.title); say('advice',a.text);
    $('finding').parentElement.classList.toggle('danger',alarm);
    $('logHint').hidden = !log;
    if (log) say('logHint', (log.halted ? '检测到扩展坞拒绝了插口控制请求，旧驱动随后等待拔出。无法只凭日志判断具体插口。' : '') +
      (log.confirmed ? '' : '缺少板型标记，请核对 A 板。') +
      '逻辑口和外壳编号不一定相同，H? 代表未知 Hub。活动只表示曾收到输入。');
    const ready = H.count(d) || log || d.app !== H.choices.app[0];
    $('preview').value = ready ? H.report(d, log, $('model').value) : '';
    $('preview').placeholder = '选好一项后，这里会显示可复制的内容。';
    $('copy').disabled = !ready || !!session;
    $('eraseLog').hidden = !log || !!session;
    $('clear').disabled = $('importLog').disabled = !!session;
    $('connect').hidden = !!session; $('connect').disabled = !hasSerial || alarm;
    $('stop').hidden = !session;
    say('status',backup);
  }
  function serialHint() {
    say('serialStatus', !hasSerial ? '当前浏览器无法直接读串口。可选本机日志，或跳过这一步。' :
      logs[port] ? '已附上当前对照口的摘要。' : '选择自己确认的 A 板 COM 口。串口型号无法区分 A、B 板。');
  }
  $('clear').onclick = () => {
    if (!window.confirm('清除所有插口的本次结果和日志摘要？')) return;
    cases = {}; logs = {}; port = '2'; one = H.empty;
    for (const id of ['app','mouse','hub','power']) $(id).selectedIndex = 0;
    $('model').value = ''; $('advanced').open = $('more').open = false;
    questions(); show(); serialHint();
  };
  $('copy').onclick = async () => {
    try {
      await navigator.clipboard.writeText($('preview').value);
      say('status','已复制。请手动发给售后，无需发送完整日志。');
    } catch (_) {
      $('preview').focus(); $('preview').select();
      say('status','请长按预览框或用 Ctrl / ⌘ + C 手动复制。');
    }
  };
  $('eraseLog').onclick = () => { delete logs[port]; show(); serialHint(); };
  async function capture(file) {
    if (session) return;
    say('serialStatus',file ? '正在分析…' : '等待选择串口…');
    // 新取樣確實開啟後才移除前一段，取消選擇不會丟掉已有結果。
    session = HubReader.start(summary => {
      delete logs[port];
      if (summary.status === 'a') logs[port] = summary;
      say('serialStatus', summary.over ? '请立即断电，停止测试。' :
        summary.status === 'a' ? '已收到输入侧日志。可停止，最长读取 45 秒。' : summary.text);
      show();
    }, file);
    show();
    try {
      const {reason, summary} = await session.done;
      if (summary && summary.status === 'a') logs[port] = summary;
      else if (summary) delete logs[port];
      say('serialStatus', [reason, summary && (summary.status === 'a' ?
        (summary.over ? '出现过流提示，请立即断电。' : '已附上摘要，请核对预览。') : summary.text)].filter(Boolean).join(' · '));
    } catch (_) {
      delete logs[port];
      say('serialStatus','这次未能读取。可跳过，不影响手动回报。');
    } finally { session = null; show(); }
  }
  $('connect').onclick = () => capture();
  $('stop').onclick = () => { if (session) session.stop(); };
  $('importLog').onclick = () => $('file').click();
  $('file').onchange = () => {
    const file = $('file').files[0];
    $('file').value = '';
    if (file) capture(file);
  };
  window.addEventListener('pagehide', () => { if (session) session.stop(); });
  questions(); show(); serialHint();
})();
