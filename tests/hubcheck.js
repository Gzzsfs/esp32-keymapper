// 離線回報、舊韌體日誌與串口資源釋放。所有串口均為測試替身。
'use strict';
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const os = require('node:os');
const {execFileSync} = require('node:child_process');
const src = path.resolve(__dirname, '../tools/hubcheck');
const load = file => fs.readFileSync(path.join(src,file),'utf8');
const serial = {};
let timeout;
const {H,B,R} = vm.runInNewContext(['core.js','batch.js','read.js'].map(load).join('\n') +
  '\n;({H:HubCheck,B:HubBatch,R:HubReader})', {TextDecoder, navigator:{serial},
    setTimeout(fn,ms) { assert.equal(ms,45000); timeout=fn; return 1; },
    clearTimeout() { timeout=null; }});
const base = H.defaultCase(), yes = H.choices.one[1], no = H.choices.one[2];
const [,both,keyboard,mouse,neither] = H.choices.normal;
const c = { ...base,one:yes,other:yes };
for (const [updates,key] of [
  [base,'start'], [{normal:both},'incomplete'], [{one:yes,other:no},'single'],
  [{one:no,other:yes},'oneBad'], [{one:no,other:no},'bothBad'],
  [{normal:keyboard,swap:mouse},'first'], [{normal:mouse,swap:keyboard},'other'],
  [{normal:keyboard,swap:keyboard},'followsK'], [{normal:mouse,swap:mouse},'followsM'],
  [{normal:neither,hot:both},'cold'], [{normal:both,hot:keyboard},'hot'],
  [{normal:neither,swap:neither},'mixed'], [{normal:both,swap:both},'ok'],
  [{normal:keyboard,swap:mouse,hot:both},'first'], [{mouse:H.choices.mouse[3]},'only'],
  [{app:H.choices.app[4],one:no,other:no},'stop']
]) {
  const d = {...c,...updates};
  assert.equal(H.classify(d),key);
  assert.ok(H.advice(d,false).text && B.names[key]);
  assert.equal(H.classify(d,true),'stop');
}
assert.match(H.advice({...c,port:'4',other:no,pc:no}).title,/4 号口/);
assert.match(H.advice({...c,port:'4',other:no,pc:no}).text,/电脑/);

let combos = 0;
for (const port of H.choices.port)
for (const one of H.choices.one)
for (const other of H.choices.other)
for (const normal of H.choices.normal)
for (const swap of H.choices.swap)
for (const hot of H.choices.hot)
for (const pc of H.choices.pc) {
  const d = {...base,port,one,other,normal,swap,hot,pc};
  const text = H.report(d);
  const p = B.parse(text);
  assert.equal(p.rows.length,1); assert.equal(p.rows[0].key,H.classify(d));
  assert.equal(H.report(p.rows[0].d),text);
  combos++;
}
assert.equal(combos,10125);
for (const mouse of H.choices.mouse)
for (const app of H.choices.app)
for (const hub of H.choices.hub)
for (const power of H.choices.power) {
  const d = {...c,mouse,hub,power,app,normal:keyboard,swap:H.choices.swap[3],hot:both};
  // 共用接收器不能沿用其他接法的雙裝置結果。
  const report = H.report(d,null,'测试 Hub X-4');
  assert.equal(report.includes('正接='),!H.shared(d));
  const r = B.parse(report).rows[0];
  assert.equal(H.report(r.d,null,r.model),report);
}
for (const x of ['abc@x','123-4567-8901','１２３４５６７８９','<b>test</b>','A\nB','x｜正接=仅鼠标','姓名李']) {
  assert.equal(H.modelLabel(x),'');
}
const ascii = B.parse('S3 2 能 不能\nS3 2 能 能 仅键盘 仅鼠标 有线\nS3 4 能 能 - - 共用\nS3 3 能 能 都能 都能 无线 型号=X-4');
assert.equal(ascii.rows.map(r => r.key).join(','),'single,first,only,ok');
assert.equal(B.stats(ascii.rows).first,1);
assert.equal(ascii.rows[3].model,'X-4');
const full = H.report({...c,normal:keyboard,swap:mouse,hot:both});
assert.equal(B.stats(B.parse(full+'\n'+full).rows).recovered,2);
assert.equal(B.stats(B.parse('S3 2 - - 仅键盘 仅鼠标').rows).first,0);
for (const x of ['S3 1 能 能','S3 2 不能','S3 8 能 不能','S3 2 能 不能 仅鼠标',
  'S3 2 能 能 仅鼠标 都能 共用','S3 2 能 能 仅鼠标 都能 其他', 'S3 2 能 能 - - 有线 <x>',
  'S3 2 - - - -','S3 2 能 能 __proto__ 都能',full.slice(0,-1),full+'｜1单=能移动',
  full+'｜多余=1', full+'｜型号=<script>', full+'｜constructor=x', full.replace('正接=仅键盘','正接=能移动')]) {
  const p = B.parse(x);
  assert.equal(p.rows.length,0); assert.equal(p.invalid.length,1);
}
assert.equal(B.parse('【A板】过流=1').detached.length,1);
assert.equal(B.parse(full+'\n无关聊天\n【A板】过流=1').rows[0].log,undefined);
assert.equal(B.parse(full+'\n【A板】逻辑口=H9/32:FS').detached.length,1);
assert.equal(B.parse(full+'\n【A板】通道最高=8/8｜通道最高=7/8').detached.length,1);
assert.equal(B.parse(full+'\n【A板】通道最高=9/8').detached.length,1);

const old = [
  '\x1b[0;32mI (100) app_init: Project name:     input_side\x1b[0m',
  'I (104) app_init: App version:      v0.4.0-37-g739161c',
  'W (305) input: Hub 第 2 口的設備識別失敗',
  'E (306) EXT_PORT: [1:2] Port disabled, reset attempts=1',
  'I (308) input: USB 狀態：設備識別失敗，自動重試中（設備 3、完成 2、失敗 1、Hub 1、通道 8/8）',
  'I (310) input: 修飾鍵 00  按鍵 1A 00 00 00 00 00  鼠標鍵 00',
  'I (320) input: 鼠標 1000 Hz  位移 (-4312, 67)',
  'I (330) input: IGNORE-THIS 11:22:33:44:55:66'
].join('\r\n');
const current = [
  'I (118) app_init: Project name: input_side',
  'I (120) app_init: App version: v0.4.0-52-g6ecaf63',
  'I (250) input: Hub 1 第 3 口 → 設備 4，LS，通道 5/8',
  'I (251) input: Hub 1 第 4 口 → 設備 5，FS，通道 6/8',
  'W (280) EXT_PORT: Hub 2 第 2 口的設備識別失敗，LS，EP0 通道滿，通道 8/8',
  'W (281) EXT_PORT: [2:2] 單口重新枚舉 1/3，通道 4/8',
  'E (290) EXT_PORT: [2:2] Unable to reset the device (status=0x0101, 7/8)',
  'W (300) EXT_HUB: [2:2] 埠控制失敗 req=1 feature=1 status=2 bytes=3',
  'I (301) input: USB 狀態：正常（設備 3、完成 3、失敗 0、Hub 2、通道 7/8）常駐 6、EP0 忙 1 未綁 2 等待 1',
  'E (302) HCD_DWC: No more HCD channels available (EP0, 8/8)',
  'W (309) input: 鍵鼠口過流已解除',
  'W (310) EXT_PORT: [2:2] 埠過流已解除'
].join('\n');
function decode(text,n=1) {
  const d = new TextDecoder(), p = H.newLog(), bytes = Buffer.from(text);
  for (let i=0;i<bytes.length;i+=n) p.feed(d.decode(bytes.subarray(i,i+n),{stream:true}));
  p.feed(d.decode()); return p.finish();
}
const before = decode(old), after = decode(current);
assert.equal(before.status,'a');
assert.match(before.text,/A版本=12-19/); assert.match(before.text,/逻辑口=H\?\/2:失败/);
assert.match(before.text,/停用端口=1/); assert.match(before.text,/活动=键盘和鼠标/);
assert.doesNotMatch(before.text,/1A|4312|IGNORE|11:22|通道耗尽|重置失败/);
assert.match(after.text,/A版本=r5/); assert.match(after.text,/等待最高=1/);
assert.match(after.text,/H1\/3:LS,H1\/4:FS,H2\/2:失败\/LS\/重置失败\/控制失败/);
assert.match(after.text,/通道耗尽=1/); assert.equal(after.over,false);
for (const n of [2,3,7,31,256,1024,8192]) {
  assert.equal(decode(old,n).text,before.text); assert.equal(decode(current,n).text,after.text);
}
assert.match(decode('Hub 第 2 口的設備識別失敗').text,/板型=未核实/);
assert.equal(decode('I (10) input: 鼠標 1 Hz  位移 (0, 0)').text.includes('活动'),false);
assert.equal(decode('X'.repeat(2500)+' input: Hub 第 2 口的設備識別失敗\n').status,'empty');
assert.equal(decode(old.replace('37-g739161c','34-g89cb109-dirty')).text.includes('A版本=12-18'),true);
assert.equal(decode(old.replace('739161c','aaaaaaa')).text.includes('A版本'),false);
for (const other of ['Project name: touch_side','Project name: p4_single','I (1) touch:','通道 6/16','ESP-ROM:esp32p4']) {
  const s = decode(old+'\n'+other);
  assert.equal(s.status,'other'); assert.equal(H.report(c,s),H.report(c));
}
for (const marker of ['鍵鼠口過流（','埠過流，暫停辨識','整座過流=1','USB 狀態：過流']) {
  assert.equal(decode(old+'\n'+marker).over,true);
}
// 對照未修補 IDF 的完整錯誤順序。相同的三行也會在 CLEAR_FEATURE 失敗時出現。
const refused = ['E (55) EXT_HUB: [1] Control request bad transfer status 4',
  'E (56) EXT_HUB: Stage PORT_FEATURE FAILED',
  'E (57) EXT_HUB: [1] Device is not working properly, wait device removal'].join('\n');
const signal = decode(refused);
assert.equal(signal.halted,true); assert.equal(signal.confirmed,false);
assert.doesNotMatch(signal.text,/逻辑口|上电|通道耗尽|重置失败/);
const affected = B.parse(H.report({...c,other:no,app:'显示正常'},signal)).rows;
assert.equal(B.stats(affected).halted,1);
assert.ok(B.signals['插口控制中止'](affected[0]));
assert.ok(B.signals['介面顯示正常但有操作失敗'](affected[0]));
assert.ok(!B.signals['通道分配失敗'](affected[0]));
assert.match(decode(old+'\n'+current).text,/A版本=多版混合/);
for (const other of [refused.replace('status 4','status 2'),refused.replace('PORT_FEATURE','PORT_STATUS_REQUEST'),
  refused.replace('[1] Device','[2] Device'),refused.replace('\n','\nProject name: input_side\n'),
  refused.replace('\n','\n'+'other line\n'.repeat(8)),refused.split('\n').slice(0,2).join('\n')]) {
  assert.equal(decode(other).halted,false);
}
assert.equal(decode('E (55) EXT_HUB: Device has overcurrent!').over,true);
const attached = B.parse(H.report(c,before)+'\n'+H.report(c,after));
const stats = B.stats(attached.rows);
assert.equal(stats.logs,2); assert.equal(stats.peak,2); assert.equal(stats.full,1);
assert.equal(stats.bad,2); assert.equal(stats.reset,1); assert.equal(stats.stop,0);

async function transitions() {
  const encoded = new TextEncoder();
  for (const flow of ['manual','timer','data','other','over','error','cancel','unsupported','busy','unplug']) {
    let unlocked = false, closed = false, cancelled = false, opened = false, requested = false;
    let pull, count = 0;
    const reader = {
      async read() {
        if (flow === 'error') throw new Error();
        if (count++) return {done:true};
        if (flow === 'manual' || flow === 'timer') return new Promise(resolve => { pull=resolve; });
        const extra = flow === 'other' ? '\nI (1) touch: test' : flow === 'over' ? '\n整座過流=1' : '';
        return {done:false,value:encoded.encode(old + extra + '\n')};
      },
      async cancel() { cancelled = true; if (pull) pull({done:true}); },
      releaseLock() { unlocked = true; }
    };
    serial.requestPort = async ({filters}) => {
      requested = filters.map(f => f.usbVendorId).join(',') === [0x1a86,0x10c4,0x0403].join(',');
      if (flow === 'cancel') throw {name:'NotFoundError'};
      return {
        getInfo:() => ({usbVendorId:flow === 'unsupported' ? 0 : 0x1a86}),
        async open({baudRate}) { if (flow === 'busy') throw new Error(); opened=baudRate===115200; },
        readable:{getReader:() => reader},
        async close() { closed=unlocked; if (flow === 'unplug') throw new Error(); }
      };
    };
    const job = R.start(() => {});
    await new Promise(resolve => setImmediate(resolve));
    if (flow === 'manual') job.stop();
    if (flow === 'timer') timeout();
    const result = await job.done;
    assert.equal(requested,true);
    const ok = !['cancel','unsupported','busy'].includes(flow);
    assert.equal(opened,ok); assert.equal(closed,ok); assert.equal(unlocked,ok);
    assert.equal(cancelled,['manual','timer','other','over'].includes(flow));
    assert.ok(!timeout);
    if (flow === 'data') assert.equal(result.summary.text,before.text);
    if (flow === 'other') assert.equal(result.summary.status,'other');
    if (flow === 'over') assert.equal(result.summary.over,true);
    if (flow === 'unplug') assert.match(result.reason,/关闭失败/);
  }
  const log = await R.start(()=>{},new Blob([current])).done;
  assert.equal(log.summary.text,after.text);
  assert.ok(!(await R.start(()=>{},{size:9*1024*1024}).done).summary);
}

function packaging() {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(),'hubcheck-'));
  try {
    execFileSync('python3',[path.join(src,'build.py'),dir]);
    for (const name of ['扩展坞自检.html','回報匯總.html']) {
      const html = fs.readFileSync(path.join(dir,name),'utf8');
      assert.match(html,/connect-src 'none'/);
      assert.doesNotMatch(html,/https?:|\.writable|setSignals|\.getWriter|localStorage|sessionStorage|innerHTML|fetch\(|XMLHttpRequest|sendBeacon|\/\* [A-Z]+ \*\//);
      if (name.startsWith('回')) assert.doesNotMatch(html,/navigator\.serial/);
      new vm.Script([...html.matchAll(/<script>([\s\S]+?)<\/script>/g)].map(m=>m[1]).join('\n'));
    }
    execFileSync('python3',['-c',[
      'from pathlib import Path',
      'from zipfile import ZipFile',
      'from hashlib import sha256',
      'z=ZipFile("S3扩展坞自检.zip")',
      'assert sorted(z.namelist())==sorted(["扩展坞自检.html","群内排查.txt"])',
      'for f in z.namelist(): assert z.read(f)==Path(f).read_bytes()',
      'for line in Path("SHA256SUMS").read_text().splitlines():',
      '  digest,name=line.split("  "); assert digest==sha256(Path(name).read_bytes()).hexdigest()'
    ].join('\n')],{cwd:dir});
  } finally { fs.rmSync(dir,{recursive:true,force:true}); }
}
const guard = setTimeout(() => { throw new Error('模擬串口未釋放'); }, 10000);
transitions().then(() => {
  packaging();
  console.log('S3-A 離線自檢通過，'+combos+' 組對照、舊版及 r5 日誌、10 種模擬串口流程、離線封裝');
}).catch(e => {console.error(e);process.exitCode=1;}).finally(() => clearTimeout(guard));
