// S3-A：USB Host 讀取鍵鼠（可經 Hub），把狀態經 UART 送給 S3-B。
// 骨架來自 ESP-IDF 官方範例 examples/peripherals/usb/host/hid（Unlicense / CC0-1.0）。
//
// 接線：A GPIO17(TX) -> B GPIO18(RX)，A GPIO18(RX) <- B GPIO17(TX)，GND 相連
#include <inttypes.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_random.h"
#include "usb/hid_host.h"
#include "usb/hid_usage_keyboard.h"
#include "usb/usb_host.h"
#include "soc/usb_dwc_struct.h"
#include "kmlink.h"
#include "mouse_parser.h"

static const char *TAG = "input";

#define LINK_UART   UART_NUM_1
#define LINK_TX     17
#define LINK_RX     18
#define KB_FLG      4            // 一體板：鍵鼠口限流開關的過流旗標，低電位 = 過流（開發板上沒接，內部上拉讀到高）
#define MAX_IFACES  4            // S3 只有 8 個 USB 通道，接 Hub 後最多也就夠開這些介面

typedef struct {
    hid_host_device_handle_t handle;   // NULL = 空位
    uint8_t proto;                     // HID_PROTOCOL_KEYBOARD / HID_PROTOCOL_MOUSE
    mouse_layout_t layout;
    uint8_t mods, keys[6], buttons;
} iface_t;

typedef struct {
    enum { EV_CONNECTED, EV_RECOVER } type;
    hid_host_device_handle_t handle;
} event_t;

static QueueHandle_t events;
static TaskHandle_t sender;
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;   // 保護以下狀態
static iface_t ifaces[MAX_IFACES];
static uint16_t acc_x, acc_y, acc_wheel;
static uint32_t mouse_reports;
static uint8_t transfer_errors;              // 診斷：USB 傳輸錯誤次數，經 flags 高 6 位送給 S3-B

// ---------------------------------------------------------------- HID 報告

// 診斷（2026-12-09 iOS 測試：按住兩鍵時手指一起放開又按下）：鍵盤原始報告有變化、或 USB 傳輸出錯時，
// 從 COM 口印一行。內容只有按鍵碼。查完把 KBD_TRACE 改成 0。
#define KBD_TRACE 0
#if KBD_TRACE
static uint8_t trace_last[MAX_IFACES][8];
static uint32_t trace_same[MAX_IFACES];
#endif

static void on_keyboard(iface_t *f, const uint8_t *d, size_t len)
{
#if KBD_TRACE
    const int fi = f - ifaces;
    if (len >= 8 && memcmp(trace_last[fi], d, 8)) {
        ESP_LOGI(TAG, "RAW 介面%d len=%u 重複%" PRIu32 " | %02X %02X | %02X %02X %02X %02X %02X %02X", fi, (unsigned)len,
                 trace_same[fi], d[0], d[1], d[2], d[3], d[4], d[5], d[6], d[7]);
        memcpy(trace_last[fi], d, 8);
        trace_same[fi] = 0;
    } else if (len >= 8) trace_same[fi]++;
    else ESP_LOGI(TAG, "RAW 介面%d 太短 len=%u", fi, (unsigned)len);
#endif
    if (len < 8) return;
    portENTER_CRITICAL(&lock);
    f->mods = d[0];
    if (d[2] != HID_KEY_ROLLOVER) memcpy(f->keys, &d[2], 6);   // 按太多鍵時保留上一次狀態
    portEXIT_CRITICAL(&lock);
}

static void on_mouse(iface_t *f, const uint8_t *d, size_t len)
{
    mouse_report_t r;
    if (!mouse_decode(&f->layout, d, len, &r)) return;
    portENTER_CRITICAL(&lock);
    f->buttons = r.buttons;
    acc_x += r.dx;
    acc_y += r.dy;
    acc_wheel += r.wheel;
    mouse_reports++;
    portEXIT_CRITICAL(&lock);
}

static void release_keys(iface_t *f)
{
    portENTER_CRITICAL(&lock);
    f->mods = f->buttons = 0;
    memset(f->keys, 0, sizeof f->keys);
    portEXIT_CRITICAL(&lock);
}

// 在 HID 驅動的任務裡執行，不能在這裡發 USB 控制請求
static void interface_cb(hid_host_device_handle_t h, const hid_host_interface_event_t event, void *arg)
{
    iface_t *f = arg;
    switch (event) {
    case HID_HOST_INTERFACE_EVENT_INPUT_REPORT: {
        uint8_t data[64];
        size_t len = 0;
        if (hid_host_device_get_raw_input_report_data(h, data, sizeof data, &len) != ESP_OK) return;
        if (f->proto == HID_PROTOCOL_KEYBOARD) on_keyboard(f, data, len);
        else on_mouse(f, data, len);
        break;
    }
    case HID_HOST_INTERFACE_EVENT_TRANSFER_ERROR: {
        // 先當成全部放開（避免卡鍵）；鍵盤設了 SET_IDLE 會定時重送目前狀態，按著的鍵約 100 ms 內自己回來
#if KBD_TRACE
        ESP_LOGW(TAG, "ERR 介面%d 傳輸錯誤，先全部放開", (int)(f - ifaces));
        memset(trace_last[f - ifaces], 0, 8);
#endif
        release_keys(f);
        portENTER_CRITICAL(&lock);
        transfer_errors++;
        portEXIT_CRITICAL(&lock);
        const event_t ev = {EV_RECOVER, h};
        xQueueSend(events, &ev, 0);
        break;
    }
    case HID_HOST_INTERFACE_EVENT_DISCONNECTED:
        ESP_LOGI(TAG, "%s已拔出", f->proto == HID_PROTOCOL_KEYBOARD ? "鍵盤" : "鼠標");
        release_keys(f);
        hid_host_device_close(h);
        portENTER_CRITICAL(&lock);
        f->handle = NULL;
        portEXIT_CRITICAL(&lock);
        break;
    default:
        return;
    }
    xTaskNotifyGive(sender);
}

// ---------------------------------------------------------------- 設備連接

static void setup_mouse(hid_host_device_handle_t h, iface_t *f)
{
    size_t len = 0;
    const uint8_t *desc = hid_host_get_report_descriptor(h, &len);
    if (desc && mouse_parse_descriptor(desc, len, &f->layout)) {
        hid_class_request_set_protocol(h, HID_REPORT_PROTOCOL_REPORT);
        ESP_LOGI(TAG, "鼠標：%u 鍵，X/Y %u 位，滾輪%s", f->layout.buttons.size, f->layout.x.size,
                 f->layout.wheel.size ? "有" : "無");
        return;
    }
    ESP_LOGW(TAG, "看不懂鼠標描述符，改用 Boot 格式（側鍵不可用）");
    hid_class_request_set_protocol(h, HID_REPORT_PROTOCOL_BOOT);
    f->layout = (mouse_layout_t){.buttons = {0, 3}, .x = {8, 8}, .y = {16, 8}};
}

static void on_connected(hid_host_device_handle_t h)
{
    hid_host_dev_params_t p;
    if (hid_host_device_get_params(h, &p) != ESP_OK) return;

    // 電競鍵鼠常帶多個額外介面（燈光、驅動、媒體鍵），每開一個就佔一個 USB 通道，所以略過
    if (p.sub_class != HID_SUBCLASS_BOOT_INTERFACE ||
        (p.proto != HID_PROTOCOL_KEYBOARD && p.proto != HID_PROTOCOL_MOUSE)) {
        ESP_LOGI(TAG, "設備 %u 介面 %u：非鍵鼠主介面，略過", p.addr, p.iface_num);
        return;
    }

    iface_t *f = NULL;
    portENTER_CRITICAL(&lock);
    for (int i = 0; i < MAX_IFACES && !f; i++) if (!ifaces[i].handle) f = &ifaces[i];
    if (f) *f = (iface_t){.handle = h, .proto = p.proto};
    portEXIT_CRITICAL(&lock);
    if (!f) { ESP_LOGW(TAG, "介面太多，略過"); return; }

    const hid_host_device_config_t cfg = {.callback = interface_cb, .callback_arg = f};
    esp_err_t err = hid_host_device_open(h, &cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "設備 %u 介面 %u 打不開：%s（可能 USB 通道不足，請拔掉多餘設備）",
                 p.addr, p.iface_num, esp_err_to_name(err));
        portENTER_CRITICAL(&lock);
        f->handle = NULL;
        portEXIT_CRITICAL(&lock);
        return;
    }

    if (p.proto == HID_PROTOCOL_KEYBOARD) {
        if (hid_class_request_set_protocol(h, HID_REPORT_PROTOCOL_BOOT) != ESP_OK)
            ESP_LOGW(TAG, "鍵盤不接受 Boot 協議，按鍵可能不正確");
        // 每 100 ms（25 × 4 ms）重送一次目前狀態，不只在按鍵改變時才送：傳輸出錯被清掉的按鍵會自己恢復，
        // 不用放開重按。不支援的鍵盤會回錯誤，那就維持只在改變時送。
        if (hid_class_request_set_idle(h, 25, 0) != ESP_OK) hid_class_request_set_idle(h, 0, 0);
    } else {
        setup_mouse(h, f);
    }

    err = hid_host_device_start(h);
    ESP_LOGI(TAG, "設備 %u 介面 %u：%s %s", p.addr, p.iface_num,
             p.proto == HID_PROTOCOL_KEYBOARD ? "鍵盤" : "鼠標", err == ESP_OK ? "就緒" : esp_err_to_name(err));
}

static void device_cb(hid_host_device_handle_t h, const hid_host_driver_event_t event, void *arg)
{
    const event_t ev = {EV_CONNECTED, h};
    if (event == HID_HOST_DRIVER_EVENT_CONNECTED) xQueueSend(events, &ev, 0);
}

static void usb_lib_task(void *arg)
{
    const usb_host_config_t cfg = {.intr_flags = ESP_INTR_FLAG_LEVEL1};
    ESP_ERROR_CHECK(usb_host_install(&cfg));
    xTaskNotifyGive(arg);
    while (true) {
        uint32_t flags;
        usb_host_lib_handle_events(portMAX_DELAY, &flags);
    }
}

// ---------------------------------------------------------------- 發送

static void snapshot(kmlink_state_t *s)
{
    int n = 0;
    s->mods = s->buttons = s->flags = 0;
    memset(s->keys, 0, sizeof s->keys);
    portENTER_CRITICAL(&lock);
    for (int i = 0; i < MAX_IFACES; i++) {
        const iface_t *f = &ifaces[i];
        if (!f->handle) continue;
        s->flags |= f->proto == HID_PROTOCOL_KEYBOARD ? KMLINK_F_KEYBOARD : KMLINK_F_MOUSE;
        s->mods |= f->mods;
        s->buttons |= f->buttons;
        for (int k = 0; k < 6 && n < 6; k++) if (f->keys[k]) s->keys[n++] = f->keys[k];
    }
    s->flags |= transfer_errors << KMLINK_F_ERR_SHIFT;
    s->x = acc_x;
    s->y = acc_y;
    s->wheel = acc_wheel;
    portEXIT_CRITICAL(&lock);
}

static void sender_task(void *arg)
{
    kmlink_state_t s = {.session = (uint8_t)esp_random()};
    uint8_t frame[KMLINK_FRAME_LEN];
    while (true) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(KMLINK_KEEPALIVE_MS));   // 有新報告立刻送，否則送保活
        snapshot(&s);
        s.seq++;
        kmlink_encode(&s, frame);
        uart_write_bytes(LINK_UART, frame, sizeof frame);
    }
}

// 診斷：USB 根端口狀態改變時輸出，用來區分「沒供電／數據線沒通」和「枚舉失敗」
static void log_port(void)
{
    static uint32_t prev = UINT32_MAX;
    const usb_dwc_hprt_reg_t r = {.val = USB_DWC.hprt_reg.val};
    uint32_t key = r.prtpwr << 4 | r.prtconnsts << 3 | r.prtena << 2 | r.prtlnsts;
    if (key == prev) return;
    prev = key;
    ESP_LOGI(TAG, "USB端口：供電位=%d 已連接=%d 已啟用=%d D+=%d D-=%d 速率=%d", (int)r.prtpwr, (int)r.prtconnsts,
             (int)r.prtena, (int)(r.prtlnsts & 1), (int)(r.prtlnsts >> 1), (int)r.prtspd);
}

// 鍵鼠口過流：限流開關會自己限流並在解除後恢復，這裡只負責提示
static void log_overcurrent(void)
{
    static int prev = 1;
    int now = gpio_get_level(KB_FLG);
    if (now == prev) return;
    prev = now;
    if (!now) ESP_LOGW(TAG, "鍵鼠口過流（超過 1A 或短路），已自動限流；請拔掉耗電大的設備或改用帶電源的 Hub");
    else ESP_LOGI(TAG, "鍵鼠口過流已解除");
}

// 經 COM 口輸出狀態，方便不接 S3-B 時單獨測試
static void log_task(void *arg)
{
    kmlink_state_t now, prev = {0};
    uint32_t last_reports = 0;
    uint16_t last_x = 0, last_y = 0;
    for (int tick = 1;; tick++) {
        vTaskDelay(pdMS_TO_TICKS(10));
        snapshot(&now);
        if (now.mods != prev.mods || now.buttons != prev.buttons || memcmp(now.keys, prev.keys, 6))
            ESP_LOGI(TAG, "修飾鍵 %02X  按鍵 %02X %02X %02X %02X %02X %02X  鼠標鍵 %02X", now.mods, now.keys[0],
                     now.keys[1], now.keys[2], now.keys[3], now.keys[4], now.keys[5], now.buttons);
        prev = now;
        if (tick % 100) continue;
        log_port();
        log_overcurrent();
        uint32_t n = mouse_reports;
        if (n != last_reports)
            ESP_LOGI(TAG, "鼠標 %" PRIu32 " Hz  位移 (%d, %d)", n - last_reports,
                     (int16_t)(now.x - last_x), (int16_t)(now.y - last_y));
        last_reports = n;
        last_x = now.x;
        last_y = now.y;
    }
}

void app_main(void)
{
    const uart_config_t uart = {
        .baud_rate = KMLINK_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_ERROR_CHECK(uart_driver_install(LINK_UART, 256, 0, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(LINK_UART, &uart));
    ESP_ERROR_CHECK(uart_set_pin(LINK_UART, LINK_TX, LINK_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));

    const gpio_config_t flg = {.pin_bit_mask = 1ULL << KB_FLG, .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE};
    ESP_ERROR_CHECK(gpio_config(&flg));

    events = xQueueCreate(16, sizeof(event_t));
    assert(events);
    // USB 在核心 0，發送在核心 1，互不搶佔
    xTaskCreatePinnedToCore(sender_task, "sender", 3072, NULL, 10, &sender, 1);
    xTaskCreatePinnedToCore(log_task, "log", 3072, NULL, 1, NULL, 1);
    xTaskCreatePinnedToCore(usb_lib_task, "usb_lib", 4096, xTaskGetCurrentTaskHandle(), 9, NULL, 0);
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

    const hid_host_driver_config_t hid = {
        .create_background_task = true,
        .task_priority = 10,
        .stack_size = 4096,
        .core_id = 0,
        .callback = device_cb,
    };
    ESP_ERROR_CHECK(hid_host_install(&hid));
    ESP_LOGI(TAG, "等待鍵鼠接入");

    event_t ev;
    while (xQueueReceive(events, &ev, portMAX_DELAY)) {
        if (ev.type == EV_CONNECTED) {
            on_connected(ev.handle);
        } else {
            vTaskDelay(pdMS_TO_TICKS(10));
            hid_host_dev_params_t p;
            if (hid_host_device_get_params(ev.handle, &p) != ESP_OK) continue;   // 已拔出
            ESP_LOGW(TAG, "設備 %u 傳輸錯誤，重新啟動", p.addr);
            if (hid_host_device_stop(ev.handle) == ESP_OK) hid_host_device_start(ev.handle);
        }
    }
}
