'use strict';
(() => {
  const B = HubBatch, $ = id => document.getElementById(id);
  const say = (id, text) => { $(id).textContent = text; };
  const add = (parent, tag, text) => {
    const element = document.createElement(tag);
    if (text) element.textContent = text;
    parent.append(element);
    return element;
  };
  let rows = [], result = '';
  const terms = {'有线鼠标':'有線滑鼠','独立无线接收器':'獨立無線接收器','键鼠共用接收器':'鍵鼠共用接收器',
    '没有独立供电':'未獨立供電','有独立供电':'有獨立供電','带读卡器或网卡':'含讀卡器或網路卡','串接多个 Hub':'串接多個 Hub'};
  const describe = value => terms[value] || value;
  function read() {
    const raw = $('source').value;
    const oversize = raw.length > 1000000;
    const parsed = B.parse(oversize ? '' : raw);
    const issues = [];
    if (oversize) issues.push('超過一百萬字，請分批貼上。');
    if (parsed.invalid.length) issues.push('格式不符，已略過第 ' + parsed.invalid.slice(0,12).join('、') + ' 行等共 ' + parsed.invalid.length + ' 份。');
    if (parsed.detached.length) issues.push('摘要無法配對或格式不符，共 ' + parsed.detached.length + ' 份。');
    if (!oversize && raw.trim() && !parsed.rows.length) issues.push('找不到完整回報，請核對格式。');
    say('issues',issues.join(' '));
    rows = parsed.rows;
    const selected = $('category').value;
    $('category').replaceChildren(new Option('全部現象',''));
    for (const [key,n] of B.tally(rows,r => r.key)) $('category').add(new Option(B.names[key] + '（' + n + '）',key));
    if (rows.some(r => r.key === selected)) $('category').value = selected;
    const signal = $('signal').value;
    $('signal').replaceChildren(new Option('全部線索',''));
    for (const [name,match] of Object.entries(B.signals)) {
      const count = rows.filter(match).length;
      if (count) $('signal').add(new Option(name + '（' + count + '）',name));
    }
    if (signal && rows.some(B.signals[signal])) $('signal').value = signal;
    const stats = B.stats(rows);
    for (const k of ['total','single','first','recovered']) say(k, String(stats[k]));
    render();
  }
  function render() {
    const selected = $('category').value;
    const signal = $('signal').value;
    const group = rows.filter(r => (!selected || r.key === selected) && (!signal || B.signals[signal](r)));
    const s = B.stats(group);
    $('copy').disabled = !s.total; $('records').hidden = !s.total;
    $('groups').replaceChildren(); $('items').replaceChildren();
    say('status','');
    if (!group.length) {
      if (rows.length) {
        say('subject','沒有符合兩個條件的回報');
        say('observation','請放寬其中一項篩選條件。');
        return;
      }
      say('subject','等待回報');
      say('observation','先收一份有問題的接法和一份正常對照。沒有電腦也能回覆單插結果。');
      return;
    }
    const heading = [B.names[selected] || '全部現象',signal].filter(Boolean).join(' / ') + ' · ' + s.total + ' 份';
    const details = [
      '單插只有對照口失敗 ' + s.single + ' 份，其中同口接電腦可用 ' + s.pcOK + ' 份、不可用 ' + s.pcBad + ' 份。',
      '單插皆通且同接僅第 1 口有反應 ' + s.first + ' 份，後插恢復 ' + s.recovered + ' 份。',
      '附日誌 ' + s.logs + ' 份，出現枚舉失敗 ' + s.bad + ' 份、重置失敗 ' + s.reset + ' 份、通道分配失敗 ' + s.full + ' 份。',
      '控制請求失敗 ' + s.control + ' 份，其中插口控制遭拒並等待拔出 ' + s.halted + ' 份。' +
        (s.halted ? '舊版無法區分重複上電、重置或清除變化，也沒有指明實體口。' : ''),
      '通道最高達 8/8 的有 ' + s.peak + ' 份，單看峰值無法判定耗盡。過流提示 ' + s.stop + ' 份、欠壓 ' + s.low + ' 份。'
    ];
    say('subject',heading);
    say('observation',[B.note[selected],...details].filter(Boolean).join(' '));
    const lines = [heading,...details];
    const groups = [
      ['現象',r => B.names[r.key]], ['滑鼠連接',r => describe(r.d.mouse)], ['擴展塢類型',r => describe(r.d.hub)],
      ['供電',r => describe(r.d.power)], ['擴展塢型號',r => r.model || '未填'], ['A 板版本',r => r.log?.A版本 || '未知']
    ];
    for (const [title,get] of groups) {
      const list = B.tally(group,get), block = add($('groups'),'div');
      add(block,'h3',title);
      for (const [label,count] of list.slice(0,8)) {
        const item = add(block,'div'); item.className = 'entry';
        add(item,'span',label); add(item,'b',String(count));
      }
      if (list.length > 8) add(block,'p','其餘 ' + (list.length - 8) + ' 類請見逐份結果。');
      // 複製時不帶回報者自由填寫的型號或原始訊息。
      if (title !== '擴展塢型號') lines.push(title + '　' + list.map(([v,n]) => v + ' ' + n).join('、'));
    }
    result = [...lines,'以回報份數計算，同一人可重複，無法推算故障率。'].join('\n');
    for (const r of group.slice(0,500)) {
      const tr = add($('items'),'tr'), d = r.d;
      add(tr,'td',r.line + ' / ' + d.port);
      add(tr,'td',B.names[r.key] + (r.recovered && r.key !== 'cold' ? '，後插恢復' : ''));
      add(tr,'td',[r.model,describe(d.mouse),describe(d.hub),describe(d.power)].filter(Boolean).join(' · '));
      const tests = ['1 口 ' + d.one,'對照 ' + d.other];
      if (!HubCheck.shared(d)) tests.push('正接 ' + d.normal,'對調 ' + d.swap,'後插 ' + d.hot);
      tests.push('電腦 ' + d.pc,'介面 ' + d.app);
      add(tr,'td',tests.join(' · '));
      add(tr,'td',r.log ? Object.entries(r.log).map(([k,v]) => k + ' ' + v).join(' · ') || '未見可分類事件' : '未提供');
    }
    say('limit',group.length > 500 ? '逐份結果只列前 500 份，統計已含全部回報。' : '');
  }
  $('source').oninput = read;
  $('category').onchange = $('signal').onchange = render;
  $('clear').onclick = () => { $('source').value = ''; read(); $('source').focus(); };
  $('copy').onclick = async () => {
    try {
      await navigator.clipboard.writeText(result);
      say('status','統計已複製，不含型號和原始回報。');
    } catch (_) { window.prompt('請手動複製統計', result); }
  };
  read();
})();
