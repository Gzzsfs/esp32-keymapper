#include "applink.h"
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "profile.h"
#include "hand.h"
#include "tinyusb.h"
#include "version.h"
#include "usbid.h"
#include "usb_pairs.h"
#include "web.h"

static QueueHandle_t key_events;
static volatile uint8_t cursor_ms = 4;          // 送出游標位置的間隔，預設 120 幀 × 2

void app_cursor_rate(uint8_t fps)
{
    if (fps < 30) fps = 30;
    if (fps > 240) fps = 240;
    uint8_t ms = 500 / fps;                      // 畫面每幀至少收到兩次新位置
    cursor_ms = ms < 2 ? 2 : ms;
}

// 上一幀送到一半 APP 就沒在讀了，還欠的部分。要先補完才能送下一幀，否則 APP 會把後面的幀當成這一幀的內容，
// 一直湊不齊，以為板子沒回應。只有 app_task 會用到
#define FRAME_MAX (5 + PROFILE_MAX_LEN)         // 最長的回覆是鍵位
static uint8_t tx[FRAME_MAX];
static uint16_t tx_len, tx_off;

// 送出 tx 剩下的部分，最多等 200 ms；送完回傳 true
static bool push_tx(void)
{
    TickType_t start = xTaskGetTickCount();
    while (tx_off < tx_len) {
        uint32_t n = tud_vendor_write(tx + tx_off, tx_len - tx_off);
        tx_off += n;
        if (n) continue;
        tud_vendor_write_flush();
        if (!tud_mounted()) tx_len = tx_off = 0;                                // 重新插線後從頭開始
        if (!tx_len || xTaskGetTickCount() - start > pdMS_TO_TICKS(200)) {      // APP 沒在讀
            if (!tx_off) tx_len = 0;                                            // 一個 byte 都沒送：整幀不要了
            return false;
        }
        vTaskDelay(1);
    }
    tx_len = tx_off = 0;
    tud_vendor_write_flush();
    return true;
}

static void send_frame(uint8_t cmd, const uint8_t *data, uint16_t len)
{
    if (5 + len > FRAME_MAX || !push_tx()) return;
    const uint8_t head[5] = {0xAB, 0xCD, cmd, len & 0xFF, len >> 8};
    memcpy(tx, head, sizeof head);
    memcpy(tx + sizeof head, data, len);
    tx_len = sizeof head + len;
    push_tx();
}

static TickType_t edit_heard;                   // 最後一次收到「保持編輯」
static bool edit_on;                            // APP 正在編輯

static void handle(uint8_t cmd, const uint8_t *d, uint16_t len)
{
    static uint8_t buf[PROFILE_MAX_LEN];
    switch (cmd) {
    case APP_CURSOR_ENABLE:
        if (len == 1) app_cursor_enable(d[0] != 0);
        break;
    case APP_CURSOR_RATE:
        if (len == 1) app_cursor_rate(d[0]);
        break;
    case APP_SET_PROFILE: {
        uint8_t ok = app_on_set_profile(EDIT_APP, d, len);
        send_frame(0x81, &ok, 1);
        break;
    }
    case APP_GET_PROFILE:
    {
        uint16_t n = app_on_get_profile(buf, sizeof buf);
        if (len != 1 || !d[0]) n = profile_core_len(buf, n);
        send_frame(0x82, buf, n);
        break;
    }
    case APP_SET_HAND: {
        uint8_t ok = app_on_set_hand(EDIT_APP, d, len);
        send_frame(0x88, &ok, 1);
        break;
    }
    case APP_GET_HAND: {
        uint8_t r[5];
        app_hand_info(r);
        send_frame(0x89, r, sizeof r);
        break;
    }
    case APP_SET_EDIT:
        if (len != 1) break;
        app_on_edit(EDIT_APP, d[0]);
        edit_on = d[0];
        edit_heard = xTaskGetTickCount();
        break;
    case APP_PING: {
        uint8_t r[12] = {APP_PROTOCOL_VERSION, app_on_flags()};
        app_profile_rev(r + 2);
        for (int i = 0; i < 4; i++) r[4 + i] = (uint32_t)FW_BUILD >> 8 * i;
        r[8] = app_on_diag();
        app_joy_rev(r + 9);
        r[11] = 1 | 2;                          // 鍵位後面可以接編輯資料、有板子設定的指令
        send_frame(0x84, r, sizeof r);
        break;
    }
    case APP_SET_JOY_CFG: {
        uint8_t ok = 0;
        if (len == 10) {
            uint16_t cfg[8] = {d[1], d[2], d[3], d[4], d[5], (uint16_t)(d[6] | ((uint16_t)d[7] << 8)), d[8], d[9]};
            ok = app_set_joy_cfg(EDIT_APP, d[0], cfg);
        }
        send_frame(0x92, &ok, 1);
        break;
    }
    case APP_GET_JOY_CFG: {
        uint8_t st;
        uint16_t jc[8];
        app_get_joy_cfg(&st, jc);
        uint8_t r[10] = {
            st, (uint8_t)jc[0], (uint8_t)jc[1], (uint8_t)jc[2], (uint8_t)jc[3],
            (uint8_t)jc[4], (uint8_t)(jc[5] & 0xFF), (uint8_t)(jc[5] >> 8),
            (uint8_t)jc[6], (uint8_t)jc[7],
        };
        send_frame(0x93, r, sizeof r);
        break;
    }
    case APP_GET_BOARD: {
        uint8_t r[3 + 32] = {app_usb_options(), ID_COUNT, USB_PAIR_COUNT};
        uint16_t n = 3;
#ifndef KM_SINGLE
        const char *name = web_ssid();
        while (*name && n < sizeof r) r[n++] = *name++;
#endif
        send_frame(0x94, r, n);
        break;
    }
    case APP_SET_USB_ID: {
        uint8_t ok = len == 1 && d[0] < ID_BIT(ID_COUNT);
        const unsigned now = app_usb_options();
        for (unsigned i = 0; ok && i < ID_COUNT; i++)
            if ((d[0] ^ now) & ID_BIT(i)) ok = app_set_usb_option(i, d[0] & ID_BIT(i));
        send_frame(0x95, &ok, 1);
        if (ok && d[0] != now) app_request_restart();
        break;
    }
    case APP_SET_WIFI: {
        uint8_t ok = 0;
#ifndef KM_SINGLE
        ok = web_set_pass(d, len);
#endif
        send_frame(0x96, &ok, 1);
        break;
    }
    case APP_SET_ROTATION:
        if (len == 1 && d[0] <= 3) app_on_rotation(d[0]);
        break;
    case APP_SET_PANEL:
        app_on_panel(d, len);
        break;
    case APP_PROBE:
        app_on_probe(d, len);
        break;
    }
}

static void app_task(void *arg)
{
    enum { RX_MAX = PROFILE_MAX_LEN > HAND_MAX_LEN ? PROFILE_MAX_LEN : HAND_MAX_LEN };
    static uint8_t rx[5 + RX_MAX];
    uint16_t n = 0;
    TickType_t last_rx = 0, sampled = 0, sent = 0;
    uint8_t prev[5] = {0};
    while (true) {
        uint8_t ev[2];
        while (xQueueReceive(key_events, ev, 0)) if (tud_mounted()) send_frame(APP_KEY_EVENT, ev, 2);

        TickType_t now = xTaskGetTickCount();
        // 只送最新位置，避免 USB 壅塞時排隊播放過期軌跡。
        if (now - sampled >= pdMS_TO_TICKS(cursor_ms)) {
            sampled = now;
            uint8_t cur[5];
            app_cursor_state(cur);
            if (tud_mounted() && (cur[0] || prev[0]) &&
                (memcmp(cur, prev, sizeof cur) || now - sent >= pdMS_TO_TICKS(250))) {
                send_frame(APP_CURSOR, cur, sizeof cur);
                memcpy(prev, cur, sizeof cur);
                sent = now;
            }
        }
        // APP 編輯中每 0.5 秒送一次「保持編輯」，3 秒沒收到就恢復遊戲（APP 關掉、當掉，或 2.6.2 以前收起動畫時漏送結束）。
        // 只看這個心跳，不看其他指令：APP 平常一直在送旋轉、游標心跳，看全部指令的話永遠不會逾時
        if (edit_on && now - edit_heard > pdMS_TO_TICKS(3000)) { edit_on = false; app_on_edit(EDIT_APP, false); }
        if (tx_len && !tud_mounted()) tx_len = tx_off = 0;                   // 拔線了，欠的不用補
        if (n && now - last_rx > pdMS_TO_TICKS(200)) n = 0;                  // 丟棄不完整的幀

        uint8_t b;
        if (!tud_vendor_available()) { vTaskDelay(1); continue; }
        while (tud_vendor_available() && tud_vendor_read(&b, 1) == 1) {
            last_rx = now;
            if ((n == 0 && b != 0xAB) || (n == 1 && b != 0xCD)) { n = b == 0xAB; rx[0] = b; continue; }
            rx[n++] = b;
            if (n < 5) continue;
            uint16_t len = rx[3] | rx[4] << 8;
            if (len > RX_MAX) { n = 0; continue; }
            if (n < 5 + len) continue;
            handle(rx[2], rx + 5, len);
            n = 0;
        }
    }
}

void applink_start(void)
{
    key_events = xQueueCreate(32, 2);
    assert(key_events);
    xTaskCreatePinnedToCore(app_task, "app", 4096, NULL, 4, NULL, 0);
}

void applink_key_event(uint8_t code, bool down)
{
    if (!key_events) return;                // 沒有 APP 通道（P4 調鍵位模式）
    const uint8_t ev[2] = {code, down};
    xQueueSend(key_events, ev, 0);
}
