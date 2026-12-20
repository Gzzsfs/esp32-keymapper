// 與 P4 的 watch_usb 一樣每 250 ms 取樣。整座重連造成的短暫消失不算使用者拔插。
#include <assert.h>
#include <stdio.h>
#include "usb_watch.h"
#include "kmlink.h"

static uint32_t time_ms;
static unsigned samples(usb_watch_t *w, usb_seen_t s, unsigned ticks, uint8_t diag)
{
    unsigned cut = 0;
    while (ticks--) {
        uint8_t d = 0xff;
        cut += usb_watch(w, &s, time_ms += 250, &d);
        assert(d == diag);
    }
    return cut;
}

static void partial(bool keyboard, uint32_t start)
{
    time_ms = start;
    usb_watch_t w = {0};
    usb_seen_t s = {.conn=true, .hubs=1, .devices=2, .ready=2, .channels=4,
                    .kbd=keyboard, .mouse=!keyboard, .idle=true};
    assert(!samples(&w, s, 24, KMLINK_D_OK));
    // 其他埠尚未有 EP0，不能當作識別成功。每次有進度應重新計時。
    for (s.pending = 4; s.pending; s.pending--)
        assert(!samples(&w, s, 14, KMLINK_D_TRYING));
    assert(!samples(&w, s, 20, KMLINK_D_OK));
    // 失敗的埠不再佔 EP0，devices == ready。現有鍵鼠持續活動時不可整座重連。
    s.fails = 1;
    s.idle = false;
    assert(!samples(&w, s, 2400, KMLINK_D_FAILED));
    s.idle = true;
    for (int i = 0; i < 2; i++) {
        if (i) assert(!samples(&w, s, 16, KMLINK_D_FAILED));
        assert(samples(&w, s, 1, KMLINK_D_FAILED) == 1);
        assert(!samples(&w, (usb_seen_t){0}, 1, KMLINK_D_TRYING));
        usb_seen_t hub = {.conn=true, .hubs=1, .devices=1, .ready=1, .pending=4};
        assert(!samples(&w, hub, 2, KMLINK_D_TRYING));
    }
    assert(!samples(&w, s, 2400, KMLINK_D_FAILED));
    // 真的拔掉故障裝置時，ready 也不變。換另一件後應恢復重試機會。
    s.fails = 0;
    assert(!samples(&w, s, 24, KMLINK_D_OK));
    s.fails = 1;
    assert(samples(&w, s, 20, KMLINK_D_FAILED) == 1);
    s.kbd = s.mouse = true;
    assert(!samples(&w, s, 64, KMLINK_D_OK));
    s.over = true;
    assert(!samples(&w, s, 64, KMLINK_D_OVERCURRENT));
    s.over = false;
    assert(!samples(&w, s, 64, KMLINK_D_OK));
}

// Hub 本體已取得位址但類別描述符讀不到。回報故障，不為此打斷另一座上的鍵鼠。
static void test_hub_setup_failure(void)
{
    usb_watch_t w = {0};
    usb_seen_t s = {.conn = true, .idle = true, .devices = 1, .ready = 1, .hubs = 1, .hub_error = true};
    uint8_t d;
    unsigned cuts = 0;
    for (unsigned t = 250; t <= 60000; t += 250) cuts += usb_watch(&w, &s, t, &d);
    assert(cuts == 3 && d == KMLINK_D_FAILED);
    s.hub_error = false;
    assert(!usb_watch(&w, &s, 60250, &d) && d == KMLINK_D_HUB_ONLY);
    s.hub_error = true;
    s.devices = s.ready = 3;
    s.hubs = 2;
    s.kbd = true;
    for (unsigned t = 60500; t <= 120000; t += 250) {
        s.idle = t > 90000;
        assert(!usb_watch(&w, &s, t, &d) && d == KMLINK_D_FAILED);
    }
    s.channels = USB_CHANNELS;
    assert(!usb_watch(&w, &s, 120250, &d) && d == KMLINK_D_FULL);
    s.mouse = true;
    assert(!usb_watch(&w, &s, 120500, &d) && d == KMLINK_D_OK);
    s.over = true;
    assert(!usb_watch(&w, &s, 120750, &d) && d == KMLINK_D_OVERCURRENT);
}

int main(void)
{
    assert(USB_CHANNELS == 16);
    test_hub_setup_failure();
    for (unsigned k = 0; k < 2; k++) {
        partial(k, 0);
        partial(k, UINT32_MAX - 12000);
    }
    usb_watch_t w = {0};
    usb_seen_t s = {.conn=true, .kbd=true, .pending=1, .devices=2, .ready=2, .hubs=1, .idle=false};
    assert(!samples(&w, s, 16, KMLINK_D_TRYING));
    assert(!samples(&w, s, 24, KMLINK_D_FAILED));
    s.channels = 16;
    assert(!samples(&w, s, 24, KMLINK_D_FULL));
    s.over = true;
    s.idle = true;
    assert(!samples(&w, s, 48, KMLINK_D_OVERCURRENT));
    s.over = false;
    assert(!samples(&w, s, 15, KMLINK_D_TRYING));
    assert(samples(&w, s, 1, KMLINK_D_FULL) == 1);
    puts("P4 Hub 進度與閒置重連通過（鍵盤、滑鼠、計時回繞、過流、重試上限、故障裝置換插）");
}
