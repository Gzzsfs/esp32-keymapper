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

// 網卡模式看上局資料，不能誤稱游標是遊戲觸控，也不能把未知當成失敗。
{
  const src = html.slice(html.indexOf('let why = 0, phoneOk ='), html.indexOf('function status(f,'));
  const el = { style:{},replaceChildren(){} };
  const render = new Function('P4','$','node','seg','flags','iosMode','isIOS','p','n','q',src+
    ';phoneOk=p;count=n;cuts=q;statusP4(true,true,true,false);return $("#detail").textContent;');
  const show = (p,n,q=0,f=55) => render(true,()=>el,()=>{},()=>{},f,true,true,p,n,q);
  assert(show(1,0).includes('完成 0 筆 HID'));
  assert(show(1,25,3).includes('完成 25 筆 HID 傳輸（含游標），嘗試重連 3 次'));
  assert(show(0,0,2).includes('未記錄到 USB 連線，嘗試重連 2 次'));
  assert(show(-1,0).includes('沒有可用的上次遊戲記錄'));
  assert(show(1,25,3,7).includes('先保存鍵位'));
  assert(!show(1,15).includes('次觸控'));
  assert(!show(0,undefined).includes('上次遊戲'));
}
