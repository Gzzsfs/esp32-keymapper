#include "usb_watch.h"
#include "kmlink.h"

#define GONE_MS   1500      // 這麼久沒有東西才算真的沒插（重新上電時會短暫沒有）
#define FIRST_MS  4000      // 設備數沒有變化這麼久還沒認到，就重試。Hub 一層層認約 2–3 秒
#define LATER_MS  10000
#define SLOW_MS   30000
#define PART_MAX  2         // 鍵盤、鼠標已經有一個能用時，重試會讓它斷一下，所以只試這麼多次；第二次要等閒著
#define BLIND_MAX 3         // 沒有識別失敗、只是沒看到鍵鼠（空的 Hub、別的設備）時試這麼多次就好，不然燈會一直閃

bool usb_watch(usb_watch_t *w, const usb_seen_t *s, uint32_t now, uint8_t *diag)
{
    const uint8_t have = s->kbd | s->mouse << 1;
    // 只有認到以前沒認到的、或用戶自己拔了東西，才重新計次數。以前一有變化就清零，而重新連接本身就會讓鍵盤消失再回來，
    // 結果一個設備一直識別失敗時，正常的鍵盤每 6 秒被斷開一次，沒有上限（2026-12-17）
    if (!w->cut && s->ready < w->ready) { w->tries = 0; w->best = have; }
#ifdef KM_P4_HUB
    // 拔掉枚舉失敗的設備時 ready 不會減少。整座重連造成的計數歸零不算拔插。
    if (!w->cut && have && s->conn && s->fails < w->fails) { w->tries = 0; w->best = have; }
    if (s->pending != w->pending || s->fails != w->fails) {
        w->pending = s->pending;
        w->fails = s->fails;
        w->since = now;
    }
#endif
    if (have & ~w->best) { w->tries = 0; w->best |= have; }
    w->cut = false;
    w->ready = s->ready;
    if (have != w->have) { w->have = have; w->since = now; }
    if (s->devices != w->devices) { w->devices = s->devices; w->since = now; }      // 還在一個個認，不要打斷
    if (s->conn) w->gone = now;

    const bool full = s->channels >= USB_CHANNELS;
    bool failed = s->devices > s->ready || s->fails;
#ifdef KM_P4_HUB
    if (s->over) { *diag = KMLINK_D_OVERCURRENT; w->since = now; return false; }
    if (s->pending && have != 3 && s->conn) {
        if (!s->fails && now - w->since < FIRST_MS) { *diag = KMLINK_D_TRYING; return false; }
        failed = true;
    }
#endif
    if (have == 3) { *diag = KMLINK_D_OK; return false; }
    // Hub 本體讀取已在驅動重試，只更新提示。不要為了它重連另一座正在用的鍵鼠。
#ifdef KM_P4_HUB
    const bool report_failed = failed || s->hub_error;
#else
    const bool report_failed = failed;
#endif
#ifndef KM_P4_HUB
    if (s->over) { *diag = KMLINK_D_OVERCURRENT; w->since = now; return false; }    // 限流開關自己會恢復
#endif

    if (have) {
        *diag = full ? KMLINK_D_FULL : report_failed ? KMLINK_D_FAILED : KMLINK_D_OK;
#ifdef KM_P4_HUB
        // 下游口已經個別重試。整座重連必須等到現有鍵鼠閒置，第一次也一樣。
        if (!s->idle && (s->hubs || s->pending || s->fails)) return false;
#endif
        if (!failed || (w->tries && !s->idle) || w->tries >= PART_MAX || now - w->since < FIRST_MS) return false;
    } else {
        if (!s->conn) {
            w->since = now;
            if (now - w->gone < GONE_MS) { *diag = KMLINK_D_TRYING; return false; }
            w->tries = w->best = 0;
            *diag = KMLINK_D_NONE;
            return false;
        }
        *diag = !w->tries || (w->best && now - w->since < FIRST_MS) ? KMLINK_D_TRYING : full ? KMLINK_D_FULL : report_failed || !s->devices ? KMLINK_D_FAILED
              : s->ready == s->hubs ? KMLINK_D_HUB_ONLY : KMLINK_D_NOT_HID;
        if (s->devices && !failed && !full && w->tries >= BLIND_MAX) return false;
        if (now - w->since < (w->tries < 3 ? FIRST_MS : w->tries < 8 ? LATER_MS : SLOW_MS)) return false;
    }
    w->since = now;
    w->cut = true;
    if (w->tries < 255) w->tries++;
    return true;
}

bool usb_config_useful(const uint8_t *d, size_t len)
{
    for (size_t i = 0; i + 2 <= len && d[i] >= 2; i += d[i])
        if (d[i + 1] == 4 && d[i] >= 9 && i + 9 <= len && (d[i + 5] == 3 || d[i + 5] == 9)) return true;   // 介面描述符：3 = HID，9 = Hub
    return false;
}

void usb_config_trim(uint8_t *d, size_t len)
{
    uint8_t *hid = NULL;
    for (size_t i = 0; i + 2 <= len && d[i] >= 2 && i + d[i] <= len; i += d[i]) {
        if (d[i + 1] == 4 && d[i] >= 9) {
            hid = d[i + 5] == 3 ? d + i : NULL;
            // usb_host_hid 只肯打開協議值 0..2 的介面。3 以上是保留值，當成 0 照描述符認，不是鍵鼠自然會關掉
            if (hid && hid[7] > 2) hid[7] = 0;
        }
        if (!hid || d[i + 1] != 5 || d[i] < 7) continue;
        if (!(d[i + 2] & 0x80)) { d[i + 1] = 0xFF; hid[4]--; }          // 換成沒人認得的描述符類型，長度不變
        else if (!d[i + 6]) d[i + 6] = 10;
    }
}
