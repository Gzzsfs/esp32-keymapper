// 8K 滑鼠實驗版（idf.py -B build-8k -DKM_8K=1 build）：高速口改用 TinyUSB 當主機，取代 kminput.c（ESP-IDF 的 USB Host）。
// ESP-IDF 的主機驅動不支援「高速集線器下面接全速／低速設備」，所以一般版把高速口鎖在全速，滑鼠最多 1000 次/秒。
// TinyUSB 支援這種轉換（split transaction），高速 8K 滑鼠和普通鍵盤可以一起接在同一個集線器上。
// 手機那邊不變：全速口，最多 1000 次/秒；兩次送出之間的滑鼠位移會加在一起，不會少。
// 介面和 kminput.h 相同，其他程式不用改。
#include <inttypes.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_private/usb_phy.h"
#include "esp_timer.h"
#include "tusb.h"
#include "kminput.h"
#include "mouse_parser.h"

static const char *TAG = "input8k";

typedef struct {
    uint8_t daddr;                 // 0 = 空位
    uint8_t proto;                 // HID_ITF_PROTOCOL_KEYBOARD / HID_ITF_PROTOCOL_MOUSE
    bool boot_mouse;               // 看不懂描述符，改用 Boot 格式
    mouse_layout_t layout;
    uint8_t mods, keys[6], buttons;
} iface_t;

typedef struct { uint8_t daddr, idx; bool retry; } event_t;

static QueueHandle_t events;
static void (*changed)(void);
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;   // 保護以下狀態
static iface_t ifaces[CFG_TUH_HID];        // 編號就是 TinyUSB 的 idx（不分設備，全部共用一套編號）
static uint16_t acc_x, acc_y, acc_wheel;
static uint32_t mouse_reports, gap_max, gap_slow;      // 診斷：報告總數、最長間隔（微秒）、間隔超過 1 ms 的次數
static int64_t mouse_last;
static uint8_t transfer_errors;
static volatile uint8_t mouse_addr;        // 高速滑鼠的設備編號，給 stat_task 看讀取有沒有停住

static void release_keys(iface_t *f)
{
    portENTER_CRITICAL(&lock);
    f->mods = f->buttons = 0;
    memset(f->keys, 0, sizeof f->keys);
    portEXIT_CRITICAL(&lock);
}

// ---------------------------------------------------------------- TinyUSB 回呼（都在 host_task 裡執行，不能發會等待的控制請求）

void tuh_mount_cb(uint8_t daddr)
{
    static const char *const speed[] = {"全速", "低速", "高速"};
    uint16_t vid = 0, pid = 0;
    tuh_vid_pid_get(daddr, &vid, &pid);
    tusb_speed_t s = tuh_speed_get(daddr);
    ESP_LOGI(TAG, "設備 %u：%04X:%04X %s", daddr, vid, pid, s <= TUSB_SPEED_HIGH ? speed[s] : "?");
}

void tuh_hid_mount_cb(uint8_t daddr, uint8_t idx, const uint8_t *desc, uint16_t len)
{
    uint8_t proto = tuh_hid_interface_protocol(daddr, idx);
    // 電競鍵鼠的額外介面（燈光、驅動、媒體鍵）不讀，和 kminput.c 相同
    if (idx >= CFG_TUH_HID || (proto != HID_ITF_PROTOCOL_KEYBOARD && proto != HID_ITF_PROTOCOL_MOUSE)) return;
    iface_t f = {.daddr = daddr, .proto = proto};
    if (proto == HID_ITF_PROTOCOL_MOUSE && !(desc && mouse_parse_descriptor(desc, len, &f.layout))) {
        ESP_LOGW(TAG, "看不懂鼠標描述符，改用 Boot 格式（側鍵不可用）");
        f.boot_mouse = true;
        f.layout = (mouse_layout_t){.buttons = {0, 3}, .x = {8, 8}, .y = {16, 8}};
    }
    portENTER_CRITICAL(&lock);
    ifaces[idx] = f;
    portEXIT_CRITICAL(&lock);
    const event_t ev = {daddr, idx, false};
    xQueueSend(events, &ev, 0);
}

void tuh_hid_umount_cb(uint8_t daddr, uint8_t idx)
{
    if (idx >= CFG_TUH_HID || ifaces[idx].daddr != daddr) return;
    if (daddr == mouse_addr) mouse_addr = 0;
    ESP_LOGI(TAG, "%s已拔出", ifaces[idx].proto == HID_ITF_PROTOCOL_KEYBOARD ? "鍵盤" : "鼠標");
    portENTER_CRITICAL(&lock);
    memset(&ifaces[idx], 0, sizeof ifaces[idx]);
    portEXIT_CRITICAL(&lock);
    if (changed) changed();
}

static void on_mouse(iface_t *f, const uint8_t *d, uint16_t len)
{
    int64_t t = esp_timer_get_time();
    mouse_report_t r;
    bool ok = mouse_decode(&f->layout, d, len, &r);
    portENTER_CRITICAL(&lock);
    if (ok) {
        f->buttons = r.buttons;
        acc_x += r.dx;
        acc_y += r.dy;
        acc_wheel += r.wheel;
        mouse_reports++;
        int64_t gap = t - mouse_last;
        if (gap < 20000) {                       // 更久的是滑鼠停著，不算
            if (gap > gap_max) gap_max = gap;
            if (gap > 1000) gap_slow++;
        }
        mouse_last = t;
    }
    portEXIT_CRITICAL(&lock);
}

void tuh_hid_report_received_cb(uint8_t daddr, uint8_t idx, const uint8_t *d, uint16_t len)
{
    if (idx >= CFG_TUH_HID || ifaces[idx].daddr != daddr) return;
    iface_t *f = &ifaces[idx];
    if (f->proto == HID_ITF_PROTOCOL_MOUSE) on_mouse(f, d, len);
    else if (len >= 8) {
        portENTER_CRITICAL(&lock);
        f->mods = d[0];
        if (d[2] != 1) memcpy(f->keys, &d[2], 6);            // 1 = 按太多鍵，保留上一次狀態
        portEXIT_CRITICAL(&lock);
    }
    if (!tuh_hid_receive_report(daddr, idx)) {               // 馬上排下一次，8K 時每 0.125 ms 一份；排不進去就隔一下再試
        const event_t ev = {daddr, idx, true};
        xQueueSend(events, &ev, 0);
    }
    if (changed) changed();
}

void tuh_hid_report_failed_cb(uint8_t daddr, uint8_t idx, xfer_result_t result)
{
    if (idx >= CFG_TUH_HID || ifaces[idx].daddr != daddr) return;
    release_keys(&ifaces[idx]);                              // 先當成全部放開（避免卡鍵），隔一下再重新開始收
    portENTER_CRITICAL(&lock);
    transfer_errors++;
    portEXIT_CRITICAL(&lock);
    const event_t ev = {daddr, idx, true};
    xQueueSend(events, &ev, 0);
    if (changed) changed();
}

// ---------------------------------------------------------------- 設備設定

// 印出讀取端點的間隔和封包大小：高速設備間隔 1 = 每 0.125 ms 可讀一次（8000 次/秒），4 = 1000 次/秒
static void log_endpoint(uint8_t daddr, uint8_t itf)
{
    static struct { TUH_EPBUF_DEF(b, 512); } buf;            // 只有 event_task 用
    if (tuh_descriptor_get_configuration_sync(daddr, 0, buf.b, sizeof buf.b) != XFER_RESULT_SUCCESS) return;
    int total = buf.b[2] | buf.b[3] << 8, cur = -1;
    if (total > 512) total = 512;
    for (int i = 0; i + 1 < total && buf.b[i] >= 2 && i + buf.b[i] <= total; i += buf.b[i]) {
        if (buf.b[i + 1] == TUSB_DESC_INTERFACE) cur = buf.b[i + 2];
        else if (buf.b[i + 1] == TUSB_DESC_ENDPOINT && cur == itf && buf.b[i + 2] & 0x80)
            ESP_LOGI(TAG, "設備 %u 介面 %u：端點 %02X 間隔 %u 封包 %u", daddr, itf, buf.b[i + 2], buf.b[i + 6], buf.b[i + 4] | (buf.b[i + 5] & 7) << 8);
    }
}

static bool class_request(uint8_t daddr, uint8_t itf, uint8_t request, uint16_t value)
{
    const tusb_control_request_t req = {
        .bmRequestType_bit = {.recipient = TUSB_REQ_RCPT_INTERFACE, .type = TUSB_REQ_TYPE_CLASS, .direction = TUSB_DIR_OUT},
        .bRequest = request, .wValue = value, .wIndex = itf, .wLength = 0,
    };
    tuh_xfer_t x = {.daddr = daddr, .ep_addr = 0, .setup = &req};      // 沒有 complete_cb = 等到做完
    return tuh_control_xfer(&x) && x.result == XFER_RESULT_SUCCESS;
}

static void event_task(void *arg)
{
    event_t ev;
    while (xQueueReceive(events, &ev, portMAX_DELAY)) {
        if (ev.retry) vTaskDelay(pdMS_TO_TICKS(10));
        else for (int i = 0; i < 200 && tuh_connected(ev.daddr) && !tuh_mounted(ev.daddr); i++) vTaskDelay(pdMS_TO_TICKS(5));   // 等整個設備設定完
        if (!tuh_mounted(ev.daddr) || ifaces[ev.idx].daddr != ev.daddr) continue;                         // 已拔出
        const iface_t *f = &ifaces[ev.idx];
        if (!ev.retry) {
            tuh_itf_info_t info;
            if (!tuh_hid_itf_get_info(ev.daddr, ev.idx, &info)) continue;
            uint8_t itf = info.desc.bInterfaceNumber;
            bool kbd = f->proto == HID_ITF_PROTOCOL_KEYBOARD;
            if (!class_request(ev.daddr, itf, HID_REQ_CONTROL_SET_PROTOCOL, kbd || f->boot_mouse ? HID_PROTOCOL_BOOT : HID_PROTOCOL_REPORT) && kbd)
                ESP_LOGW(TAG, "鍵盤不接受 Boot 協議，按鍵可能不正確");
            // 鍵盤每 100 ms 重送一次目前狀態，傳輸出錯被清掉的按鍵會自己恢復（和 kminput.c 相同）
            if (kbd && !class_request(ev.daddr, itf, HID_REQ_CONTROL_SET_IDLE, 25 << 8)) class_request(ev.daddr, itf, HID_REQ_CONTROL_SET_IDLE, 0);
            ESP_LOGI(TAG, "設備 %u 介面 %u：%s就緒%s", ev.daddr, itf, kbd ? "鍵盤" : "鼠標", f->boot_mouse ? "（Boot 格式）" : "");
            log_endpoint(ev.daddr, itf);
            if (!kbd && tuh_speed_get(ev.daddr) == TUSB_SPEED_HIGH) mouse_addr = ev.daddr;
        }
        if (!tuh_hid_receive_report(ev.daddr, ev.idx) && tuh_hid_receive_ready(ev.daddr, ev.idx)) {
            const event_t again = {ev.daddr, ev.idx, true};
            xQueueSend(events, &again, 0);
        }
        if (changed) changed();
    }
}

static void host_task(void *arg)
{
    const usb_phy_config_t phy = {.controller = USB_PHY_CTRL_OTG, .target = USB_PHY_TARGET_UTMI, .otg_mode = USB_OTG_MODE_HOST, .otg_speed = USB_PHY_SPEED_UNDEFINED};
    usb_phy_handle_t handle;
    ESP_ERROR_CHECK(usb_new_phy(&phy, &handle));
    tuh_hid_set_default_protocol(HID_PROTOCOL_REPORT);
    const tusb_rhport_init_t host = {.role = TUSB_ROLE_HOST, .speed = TUSB_SPEED_HIGH};
    if (!tusb_rhport_init(1, &host)) ESP_LOGE(TAG, "高速口主機啟動失敗");
    xTaskNotifyGive(arg);
    while (true) tuh_task_ext(portMAX_DELAY, false);
}

// 高速口控制器（DWC2）的主機通道暫存器，只讀不寫
#define HUSB(off)  (*(volatile uint32_t *)(0x50000000u + (off)))
#define HCH(n, r)  HUSB(0x500 + 0x20 * (n) + (r))       // r：0 HCCHAR、4 HCSPLT、8 HCINT、C HCINTMSK、10 HCTSIZ

// 看滑鼠的讀取通道還有沒有在跑：沒有新數據時也會每個微框重排一次，HCCHAR 的奇偶位會一直變。回傳 4 ms 內變化次數，0 = 停住
static int polling(uint8_t addr)
{
    int n = 0;
    uint32_t last = 0;
    for (int i = 0; i < 60; i++, esp_rom_delay_us(67)) {
        uint32_t v = 0;
        for (int c = 0; c < 16; c++) {
            uint32_t h = HCH(c, 0);
            if ((h >> 22 & 0x7F) == addr && (h >> 18 & 3) == 3) v ^= h + c;      // 18-19 = 3：中斷端點
        }
        if (i && v != last) n++;
        last = v;
    }
    return n;
}

// 每秒：滑鼠有動就印實際回報率（最長間隔比 125 us 大很多 = 漏了時槽）；讀取停住就印控制器狀態；每 10 秒報一次輪詢是否正常
static void stat_task(void *arg)
{
    uint32_t last = 0;
    for (uint32_t sec = 1;; sec++) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        portENTER_CRITICAL(&lock);
        uint32_t n = mouse_reports, g = gap_max, s = gap_slow;
        uint8_t e = transfer_errors;
        gap_max = gap_slow = 0;
        portEXIT_CRITICAL(&lock);
        if (n != last) printf("#KM8K 滑鼠 %" PRIu32 " 次/秒  最長間隔 %" PRIu32 " us  超過 1 ms %" PRIu32 " 次  USB 錯誤累計 %u\n", n - last, g, s, e);
        last = n;
        uint8_t addr = mouse_addr;
        if (!addr) continue;
        int p = polling(addr);
        if (p && sec % 10) continue;
        printf("#KM8K 輪詢%s（4 ms 內變化 %d 次）總數 %" PRIu32 "\n", p ? "正常" : "停住", p, n);
        if (p) continue;
        printf("#KM8K GINTSTS %08" PRIx32 " HFNUM %08" PRIx32 " HPTXSTS %08" PRIx32 " HAINT %08" PRIx32 "/%08" PRIx32 "\n",
               HUSB(0x14), HUSB(0x408), HUSB(0x410), HUSB(0x414), HUSB(0x418));
        for (int c = 0; c < 16; c++) if (HCH(c, 0) >> 22 & 0x7F)
            printf("#KM8K 通道 %d %08" PRIx32 " %08" PRIx32 " %08" PRIx32 " %08" PRIx32 " %08" PRIx32 "\n", c, HCH(c, 0), HCH(c, 4), HCH(c, 8), HCH(c, 0xC), HCH(c, 0x10));
    }
}

// ---------------------------------------------------------------- kminput.h

void kminput_snapshot(kmlink_state_t *s)
{
    int n = 0;
    s->mods = s->buttons = s->flags = 0;
    memset(s->keys, 0, sizeof s->keys);
    portENTER_CRITICAL(&lock);
    for (int i = 0; i < CFG_TUH_HID; i++) {
        const iface_t *f = &ifaces[i];
        if (!f->daddr) continue;
        s->flags |= f->proto == HID_ITF_PROTOCOL_KEYBOARD ? KMLINK_F_KEYBOARD : KMLINK_F_MOUSE;
        s->mods |= f->mods;
        s->buttons |= f->buttons;
        for (int k = 0; k < 6 && n < 6; k++) if (f->keys[k]) s->keys[n++] = f->keys[k];
    }
    s->flags |= transfer_errors << KMLINK_F_ERR_SHIFT;
    s->diag = KMLINK_D_UNKNOWN;              // TinyUSB 主機沒有做自動重試，也不判斷原因
    s->x = acc_x;
    s->y = acc_y;
    s->wheel = acc_wheel;
    portEXIT_CRITICAL(&lock);
}

void kminput_on_restart(void (*restart)(void), int max_restarts) {}
void kminput_overcurrent_pin(int gpio) {}

uint32_t kminput_mouse_reports(void) { return mouse_reports; }

void kminput_start(unsigned peripheral_map, int core, void (*on_change)(void))
{
    changed = on_change;
    events = xQueueCreate(16, sizeof(event_t));
    assert(events);
    xTaskCreatePinnedToCore(event_task, "kminput", 4096, NULL, 8, NULL, core);
    xTaskCreatePinnedToCore(host_task, "tuh", 4096, xTaskGetCurrentTaskHandle(), 10, NULL, core);
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    xTaskCreatePinnedToCore(stat_task, "stat8k", 3072, NULL, 2, NULL, core);
    ESP_LOGI(TAG, "8K 實驗版：等待鍵鼠接入");
}
