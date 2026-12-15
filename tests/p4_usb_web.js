// 在編譯後的 P4 頁面上模擬六個開關與 API。網卡模式不應重啟或中斷其餘設定。
const fs = require('fs'), assert = require('assert');
const html = fs.readFileSync(process.argv[2], 'utf8');
const web = fs.readFileSync('touch-side/main/web.c', 'utf8');
const main = fs.readFileSync('touch-side/main/main.c','utf8');
const start = html.indexOf('const snWait =');
const end = html.indexOf("fetch('/api/info')",start);
assert(start > 0 && end > start && html.includes('const P4 = true;'));
const nodes = {}, calls = [];
function $(id) {
  assert(html.includes('id="'+id.substring(1)+'"'));
  return nodes[id] ||= { replaceChildren() { delete this.set; } };
}
const show = new Function('P4','$','toggle','ask','fetch','toast',
  html.slice(start,end)+';return showSn')(true,$,
  (el,title,value,set)=>Object.assign(el,{value,set}), async()=>true,
  async (path,opts)=>{ calls.push([path,opts.method,opts.body]);return {json:async()=>({ok:1})}; }, ()=>{});
const fields = {rename:'PRODUCT',fresh:'SERIAL',maker:'MAKER',iface:'INTERFACE',revision:'REVISION',pair:'PAIR'};
(async()=>{
  const state = {pairs:51};
  for (const k in fields) state[k]=1;
  show(state);
  for (const next of [false,true]) for (const k in fields) {
    const el=$(k==='fresh'?'#sn':'#'+k);
    assert(!el.hidden && el.value!==next);
    await el.set(next);
    assert.deepStrictEqual(calls.pop(),['/api/'+k,'POST',next?'1':'0']);
    assert.strictEqual(el.value,next);
    assert(!$('#snSec').inert);
    const route=web.split('\n').find(line=>line.includes('"/api/'+k+'"'));
    assert(route && route.includes('post_usb_option') && route.includes('ID_'+fields[k]));
    assert(main.includes('[ID_'+fields[k]+']="'+k+'"'));
  }
  show({...state,pairs:1});
  assert($('#pair').hidden);
  console.log('P4 USB web: six settings and NVS key mappings OK');
})().catch(err=>{console.error(err); process.exitCode=1});
