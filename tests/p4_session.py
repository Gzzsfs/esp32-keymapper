"""同一份 RTC 記錄跨兩次啟動。新行程代表 BSS 清零，只交接上一段遊戲記錄。"""
from pathlib import Path
import subprocess
import tempfile

net = Path('p4-single/main/usb_net.c').read_text()
usb = Path('touch-side/main/usb.c').read_text()
main = Path('touch-side/main/main.c').read_text()
mode = net[net.index('#define NET_MAGIC'):net.index('void p4_net_reboot(')]
rtc = net[net.index('#define LAST_MAGIC'):net.index('// --------', net.index('#define LAST_MAGIC'))]
state = usb[usb.index('int usb_phone_state('):usb.index('bool usb_mounted(')]
call = main[main.index('        p4_session_save('):main.index('#endif',main.index('        p4_session_save('))]
source = """
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "usb_net.h"
#define RTC_NOINIT_ATTR
#define ESP_RST_SW 3
static int esp_reset_reason(void) { return ESP_RST_SW; }
static bool net, mounted, suspended, pending;
static bool ota_pending(void) { return pending; }
static bool linked(void) { return mounted; }
static bool tud_suspended(void) { return suspended; }
static uint32_t n, q;
static uint32_t usb_touch_reports(void) { return n; }
static uint16_t usb_phone_cuts(void) { return q; }
""" + mode + rtc + state + """
static void tick(void)
{
""" + call + """
}
int main(int argc, char **argv)
{
    assert(argc == 3);
    int boot = atoi(argv[1]);
    if (boot != 0) assert(fread(&last, sizeof last, 1, stdin) == 1);
    if (boot == 1 || boot == 3) net_boot = NET_MAGIC;
    pending = boot == 4;
    net = p4_net_mode();
    assert(net == (boot == 1 || boot == 3 || boot == 4));   // 4：剛更新完，記號讀不到也要進網頁
    if (boot == 0) {
        mounted = true;
        tick();
        n = 123456; q = 2; suspended = true;
        tick();
        suspended = false; mounted = false;
        tick();   // 進調鍵位前的斷線不能抹掉「曾經連上」
    }
    if (boot == 3) last.check ^= 1;
    for (int i = 0; i < atoi(argv[2]); i++) tick();
    int p;
    uint32_t reports;
    unsigned cuts;
    p4_session_last(&p, &reports, &cuts);
    fprintf(stderr, "%d %u %u\\n", p, (unsigned) reports, cuts);
    assert(fwrite(&last, sizeof last, 1, stdout) == 1);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp)/'session'
    subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all','-Ip4-single/main','-x','c','-','-o',exe],
                   input=source.encode(),check=True)
    def run(boot, ticks, last, expected):
        res = subprocess.run([exe,str(boot),str(ticks)], input=last, capture_output=True, check=True)
        actual = tuple(map(int,res.stderr.split()))
        if actual != expected:
            raise AssertionError(f'boot={boot} ticks={ticks} expected={expected} got={actual}')
        return res.stdout
    expected = (1,123456,2)
    saved = run(0,0,b'',expected)
    for i in [0,1,1000,300000]:
        if run(1,i,saved,expected) != saved:
            raise AssertionError('網頁模式更動上局記錄')
    run(3,1,saved,(-1,0,0))
    run(4,1000,saved,expected)
    failed = run(2,1,saved,(0,0,0))
    run(1,1000,failed,(0,0,0))
    print('P4 上局記錄通過，跨啟動、調鍵位五分鐘、校驗錯誤、下一局未連線')
