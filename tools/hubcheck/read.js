/* 只處理使用者選取的串口或文字檔。COM 晶片的廠商只用來篩選，不能代替辨認板型。 */
'use strict';
const HubReader = (() => {
  const vendors = [0x1a86, 0x10c4, 0x0403];
  const limit = 8 * 1024 * 1024;

  function start(onUpdate, file) {
    let reader, timer, reason = '', closed = false;
    const log = HubCheck.newLog();
    const decoder = new TextDecoder();
    function stop(why = '手动停止') {
      if (reason || closed) return;
      reason = why;
      if (reader) reader.cancel().catch(() => {});
    }
    async function run() {
      let port, opened = false, size = 0;
      try {
        if (file) {
          if (file.size > limit) return {reason:'文件超过 8 MB，请改选一小段文字日志。'};
          reader = file.stream().getReader();
        } else {
          port = await navigator.serial.requestPort({filters:vendors.map(usbVendorId => ({usbVendorId}))});
          if (!vendors.includes(port.getInfo().usbVendorId)) return {reason:'请核对 A 板的 COM 口。'};
          if (reason) return {reason};
          await port.open({baudRate:115200});
          opened = true;
          reader = port.readable.getReader();
          timer = setTimeout(() => stop('已读满 45 秒'), 45000);
        }
        onUpdate(log.snapshot());
        while (!reason) {
          const {value, done} = await reader.read();
          if (done) break;
          size += value.byteLength;
          if (size > limit) { stop('已达 8 MB 上限'); break; }
          log.feed(decoder.decode(value, {stream:true}));
          const summary = log.snapshot();
          onUpdate(summary);
          if (summary.status === 'other') stop('板型不符');
          if (!file && summary.over) stop('出现过流提示，立即断电');
        }
      } catch (e) {
        if (!reason) reason = file ? '读取失败，请使用 UTF-8 文字日志' :
          opened ? '读取中断，请检查接线' : e.name === 'NotFoundError' ? '未选择串口' : '无法打开，请检查串口占用或权限';
      } finally {
        closed = true;
        clearTimeout(timer);
        if (reader) reader.releaseLock();
        if (opened) {
          try { await port.close(); }
          catch (_) { reason = '串口已拔出或关闭失败，请检查连接'; }
        }
      }
      if (!reader) return {reason};
      log.feed(decoder.decode());
      return {reason:reason || (file ? '已读完文件' : '串口已断开'), summary:log.finish()};
    }
    return {stop, done:run()};
  }
  return {start};
})();
