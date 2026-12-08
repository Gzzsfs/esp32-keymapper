// S3-B：從 S3-A 接收鍵鼠狀態，按鍵位設定轉成觸控，經 USB 送給手機。
// 接線：B GPIO18(RX) <- A GPIO17(TX)，B GPIO17(TX) -> A GPIO18(RX)，GND 相連
// COM 口（2 Mbps）也接受同樣的 kmlink 幀：Windows 版從這裡送鍵鼠，不用 S3-A。S3-A 在線時優先。
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "nvs_flash.h"
#include "applink.h"
#include "kmlink.h"
#include "mapper.h"
#include "usb.h"
#include "web.h"

static const char *TAG = "touch";

typedef struct {
    uart_port_t port;
    kmlink_rx_t rx;
    kmlink_state_t state;
    uint32_t last_ms;
    uint32_t max_gap;               // 診斷：兩幀之間的最長間隔，讀取後歸零
    bool seen;
} source_t;

// 0 = S3-A（GPIO18），1 = COM 口（電腦程式，或測試時用電腦模擬輸入）。兩邊都有資料時用 A。
static source_t sources[2] = {{.port = UART_NUM_1}, {.port = UART_NUM_0}};
static volatile int8_t active_src = -1;     // 目前用哪個來源，-1 = 都沒有
static portMUX_TYPE src_lock = portMUX_INITIALIZER_UNLOCKED;

static SemaphoreHandle_t lock;              // 保護以下設定和映射狀態
static profile_t profile;
static uint8_t raw[PROFILE_MAX_LEN];        // 原始 profile，供 APP 讀回
static uint16_t raw_len;
static volatile uint8_t revision;           // 每寫入一次加一；開機時隨機，APP 和網頁看到變了就重新讀取
static volatile uint8_t writer;             // 最後是誰寫入的：EDIT_APP、EDIT_WEB，0 = 不知道
static mapper_t mapper;
static bool edit_mode;
static uint8_t edit_src;                    // EDIT_APP | EDIT_WEB
static uint32_t web_edit_ms;                // 網頁最後一次要求保持編輯的時間
static volatile bool link_up;
static volatile uint8_t link_flags;

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

// ---------------------------------------------------------------- 設定

static bool apply(const uint8_t *d, uint16_t len)
{
    static profile_t p;
    if (!profile_parse(d, len, &p)) return false;
    xSemaphoreTake(lock, portMAX_DELAY);
    profile = p;
    memcpy(raw, d, len);
    raw_len = len;
    mapper_release(&mapper);
    mapper.game_mode = true;
    xSemaphoreGive(lock);
    return true;
}

uint8_t app_on_set_profile(uint8_t source, const uint8_t *d, uint16_t len)
{
    if (!apply(d, len)) return 0;
    writer = source;
    revision++;
    nvs_handle_t h;
    esp_err_t err = nvs_open("keymap", NVS_READWRITE, &h);
    if (err == ESP_OK) {
        err = nvs_set_blob(h, "profile", d, len);
        if (err == ESP_OK) err = nvs_set_u8(h, "writer", source);
        if (err == ESP_OK) err = nvs_commit(h);
        nvs_close(h);
    }
    ESP_LOGI(TAG, "%s寫入鍵位：%u 個按鍵，存檔 %s", source == EDIT_WEB ? "網頁" : "APP ", profile.node_count, esp_err_to_name(err));
    return err == ESP_OK ? 1 : 2;
}

void app_profile_rev(uint8_t out[2]) { out[0] = revision; out[1] = writer; }

static void load_profile(void)
{
    static uint8_t buf[PROFILE_MAX_LEN];
    size_t len = sizeof buf;
    nvs_handle_t h;
    bool ok = false;
    if (nvs_open("keymap", NVS_READONLY, &h) == ESP_OK) {
        ok = nvs_get_blob(h, "profile", buf, &len) == ESP_OK && apply(buf, len);
        uint8_t w = 0;
        if (ok && nvs_get_u8(h, "writer", &w) == ESP_OK) writer = w;
        nvs_close(h);
    }
    revision = (uint8_t)esp_random();
    if (!ok) mapper.game_mode = false;      // 還沒設定鍵位時不輸出觸控
    ESP_LOGI(TAG, "%s", ok ? "已載入鍵位" : "沒有鍵位，等待 APP 寫入");
}

uint16_t app_on_get_profile(uint8_t *out, uint16_t max)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    uint16_t n = raw_len <= max ? raw_len : 0;
    memcpy(out, raw, n);
    xSemaphoreGive(lock);
    return n;
}

// 需持有 lock
static void set_edit(uint8_t src)
{
    edit_src = src;
    bool on = src != 0;
    if (on == edit_mode) return;
    edit_mode = on;
    mapper_release(&mapper);
    mapper.game_mode = !on && raw_len;
    ESP_LOGI(TAG, "編輯模式 %s", on ? "開" : "關");
}

void app_on_edit(uint8_t source, bool on)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    if (on && source == EDIT_WEB) web_edit_ms = now_ms();
    set_edit(on ? edit_src | source : edit_src & ~source);
    xSemaphoreGive(lock);
}

void app_touches(touch_t out[MAPPER_SLOTS])
{
    xSemaphoreTake(lock, portMAX_DELAY);
    memcpy(out, mapper.touch, sizeof mapper.touch);
    xSemaphoreGive(lock);
}

void app_on_rotation(uint8_t r)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    if (profile.rotation != r) { mapper_release(&mapper); profile.rotation = r; }
    xSemaphoreGive(lock);
}

uint8_t app_on_flags(void)
{
    return link_up | (link_flags & KMLINK_F_KEYBOARD ? 2 : 0) | (link_flags & KMLINK_F_MOUSE ? 4 : 0) |
           edit_mode << 3 | mapper.game_mode << 4 | (raw_len ? 32 : 0);
}

// 懸浮窗在線時才能顯示游標。USB 傳輸在鎖外執行。
static bool cursor_requested;
static uint32_t cursor_request_ms;

void app_cursor_enable(bool on)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    cursor_requested = on;
    cursor_request_ms = now_ms();
    xSemaphoreGive(lock);
}

void app_cursor_state(uint8_t out[5])
{
    xSemaphoreTake(lock, portMAX_DELAY);
    uint16_t x = mapper.cursor_x * 65535 + .5f, y = mapper.cursor_y * 65535 + .5f;
    out[0] = mapper.cursor_active ? (mapper.touch[1].down ? 3 : 1) : 0;
    out[1] = x; out[2] = x >> 8;
    out[3] = y; out[4] = y >> 8;
    xSemaphoreGive(lock);
}

// ---------------------------------------------------------------- 接收

static void rx_task(void *arg)
{
    source_t *s = arg;
    uint8_t buf[64];
    while (true) {
        int n = uart_read_bytes(s->port, buf, 1, portMAX_DELAY);      // 先等 1 byte，再取走已到的
        if (n <= 0) continue;
        size_t avail = 0;
        uart_get_buffered_data_len(s->port, &avail);
        if (avail > sizeof buf - 1) avail = sizeof buf - 1;
        if (avail) n += uart_read_bytes(s->port, buf + 1, avail, 0);
        for (int i = 0; i < n; i++) {
            kmlink_state_t st;
            if (!kmlink_feed(&s->rx, buf[i], &st)) continue;
            portENTER_CRITICAL(&src_lock);
            uint32_t t = now_ms();
            if (s->seen && t - s->last_ms > s->max_gap) s->max_gap = t - s->last_ms;
            s->state = st;
            s->last_ms = t;
            s->seen = true;
            portEXIT_CRITICAL(&src_lock);
        }
    }
}

static void open_uart(source_t *s, int baud, int tx, int rx)
{
    const uart_config_t cfg = {
        .baud_rate = baud, .data_bits = UART_DATA_8_BITS, .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1, .flow_ctrl = UART_HW_FLOWCTRL_DISABLE, .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_ERROR_CHECK(uart_driver_install(s->port, 1024, 0, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(s->port, &cfg));
    ESP_ERROR_CHECK(uart_set_pin(s->port, tx, rx, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
    // 一幀 22 byte：收到 22 byte 或線路空閒 2 個字元時間就立刻中斷，降低延遲
    ESP_ERROR_CHECK(uart_set_rx_full_threshold(s->port, KMLINK_FRAME_LEN));
    ESP_ERROR_CHECK(uart_set_rx_timeout(s->port, 2));
    xTaskCreatePinnedToCore(rx_task, "rx", 3072, s, 12, NULL, 1);
}

static bool get_input(kmlink_state_t *out, uint32_t now)
{
    bool ok = false;
    portENTER_CRITICAL(&src_lock);
    for (int i = 0; i < 2 && !ok; i++) {
        // rx_task 可能剛更新過時間，用有號數比較避免回繞
        if (sources[i].seen && (int32_t)(now - sources[i].last_ms) < KMLINK_TIMEOUT_MS) {
            *out = sources[i].state;
            ok = true;
            active_src = i;
        }
    }
    if (!ok) active_src = -1;
    portEXIT_CRITICAL(&src_lock);
    return ok;
}

// ---------------------------------------------------------------- 映射

static void report_keys(const kmlink_state_t *in, int32_t wheel)
{
    static uint8_t prev[32];
    for (int c = 4; c <= CODE_MOUSE_FORWARD; c++) {
        bool d = mapper_code_down(in, c), p = prev[c / 8] >> (c % 8) & 1;
        if (d == p) continue;
        prev[c / 8] ^= 1 << (c % 8);
        applink_key_event(c, d);
        web_key_event(c, d);
    }
    if (wheel) {
        applink_key_event(wheel > 0 ? CODE_WHEEL_UP : CODE_WHEEL_DOWN, true);
        web_key_event(wheel > 0 ? CODE_WHEEL_UP : CODE_WHEEL_DOWN, true);
    }
}

#ifndef TOUCH_MS_DEFAULT
#define TOUCH_MS_DEFAULT 0                  // 鍵位沒指定回報率時的最短間隔；2026-12-05 測過 4（250 次/秒），對卡頓沒有幫助
#endif

static volatile uint32_t loop_gap;          // 診斷：映射迴圈兩圈之間的最長間隔
// 診斷（開機後累計，網頁「連線診斷」顯示）：鍵鼠輸入斷線次數、S3-A 重新開機次數、懸浮窗心跳中斷次數、最長斷線時間
static volatile uint32_t diag_drops, diag_a_boots, diag_app_gaps, diag_longest, diag_a_errors;

void app_diag(uint32_t out[6])
{
    out[0] = diag_drops; out[1] = diag_a_boots; out[2] = diag_app_gaps; out[3] = diag_longest;
    out[4] = sources[0].rx.crc_errors; out[5] = diag_a_errors;
}

static void map_task(void *arg)
{
    TickType_t wake = xTaskGetTickCount();
    touch_t panel[MAPPER_SLOTS];
    uint32_t prev = now_ms(), down_ms = 0;
    uint8_t session = 0, a_errs = 0;
    bool have_session = false, enabled = false;
    while (true) {
        xTaskDelayUntil(&wake, 1);
        uint32_t now = now_ms();
        if (now - prev > loop_gap) loop_gap = now - prev;
        prev = now;
        kmlink_state_t in;
        bool up = get_input(&in, now);

        xSemaphoreTake(lock, portMAX_DELAY);
        if (edit_src & EDIT_WEB && (int32_t)(now - web_edit_ms) > 3000) set_edit(edit_src & ~EDIT_WEB);   // 網頁關掉了
        uint32_t heard = now - cursor_request_ms;
        mapper.cursor_enabled = cursor_requested && heard < 3000 && raw_len && !edit_mode;
        if (enabled && !mapper.cursor_enabled && cursor_requested && heard >= 3000) diag_app_gaps++;
        enabled = mapper.cursor_enabled;
        if (!cursor_requested || heard >= 10000) mapper.cursor_on = false;   // 懸浮窗真的關了；短暫失聯只先藏起來
        if (up != link_up) {
            ESP_LOGI(TAG, "鍵鼠輸入%s", up ? "已連線" : "斷線，鬆開所有按鍵");
            link_up = up;
            if (!up) { diag_drops++; down_ms = now; }
            else if (now - down_ms > diag_longest && diag_drops) diag_longest = now - down_ms;
        }
        uint8_t errs = in.flags >> KMLINK_F_ERR_SHIFT;
        if (up && have_session && in.session != session) diag_a_boots++;
        else if (up && have_session) diag_a_errors += (uint8_t)(errs - a_errs) & 0x3F;
        if (up) { session = in.session; have_session = true; a_errs = errs; }
        link_flags = up ? in.flags : 0;
        if (!up) {
            bool on = mapper.cursor_on;                  // 短暫斷線後游標還在，不用重按切換鍵
            mapper_release(&mapper);
            mapper.cursor_on = on;
            mapper.has_base = false;
            mapper.mouse_buttons = 0;
        } else if (edit_mode) {
            uint8_t toggle = profile.toggle_code;
            profile.toggle_code = CODE_NONE;
            mapper.game_mode = false;
            int32_t w = mapper.mouse_wheel;
            mapper_step(&mapper, &profile, &in, now);
            profile.toggle_code = toggle;
            report_keys(&in, mapper.mouse_wheel - w);
        } else {
            mapper_step(&mapper, &profile, &in, now);
        }
        for (int i = 0; i < MAPPER_SLOTS; i++) {
            panel[i].down = mapper.touch[i].down;
            mapper_to_panel(profile.rotation, mapper.touch[i].x, mapper.touch[i].y, &panel[i].x, &panel[i].y);
        }
        // 不再當普通鼠標和鍵盤（多數 Android 遊戲不認），累積的位移直接丟掉
        mapper.mouse_dx = mapper.mouse_dy = mapper.mouse_wheel = 0;
        uint8_t min_ms = profile.touch_ms ? profile.touch_ms : TOUCH_MS_DEFAULT;
        xSemaphoreGive(lock);
        usb_send_touch(panel, now, min_ms);
    }
}

void app_main(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    lock = xSemaphoreCreateMutex();
    assert(lock);
    mapper_init(&mapper);
    mapper.offset_seed = (uint32_t)esp_timer_get_time();
    load_profile();
    usb_init();
    applink_start();
    open_uart(&sources[0], KMLINK_BAUD, 17, 18);
    // COM 口和 A 板線路一樣用 2 Mbps：Windows 程式從這裡送鍵鼠。開機前的 ROM、bootloader 訊息仍是 115200，
    // 之後的日誌（含下面的狀態行）都變成 2 Mbps，看日誌要用 idf.py monitor -b 2000000
    open_uart(&sources[1], KMLINK_BAUD, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    xTaskCreatePinnedToCore(map_task, "map", 4096, NULL, 11, NULL, 1);
    web_start();                            // 映射先跑起來，Wi-Fi 開機要一點時間

    uint32_t last = 0;
    for (int tick = 0;; tick++) {
        vTaskDelay(pdMS_TO_TICKS(500));
        // 給 Windows 程式讀的狀態行（每 0.5 秒）：手機有沒有接上、APP 懸浮窗在不在、用哪個輸入來源、app_on_flags
        xSemaphoreTake(lock, portMAX_DELAY);
        bool app = cursor_requested && now_ms() - cursor_request_ms < 3000;
        xSemaphoreGive(lock);
        printf("#KM phone=%d app=%d src=%d flags=%u\n", usb_mounted(), app, active_src, app_on_flags());
        if (tick & 1) continue;
        uint32_t n = usb_touch_reports(), busy, gap, downs;
        usb_touch_stats(&busy, &gap, &downs);
        portENTER_CRITICAL(&src_lock);
        uint32_t in_gap = sources[0].max_gap;
        sources[0].max_gap = 0;
        portEXIT_CRITICAL(&src_lock);
        uint32_t lg = loop_gap;
        loop_gap = 0;
        // 有觸控時每秒一行，用來分辨卡頓出在哪一段：鍵鼠輸入 -> 映射 -> USB -> 手機
        if (n != last) ESP_LOGI(TAG, "觸控 %lu 次/秒（限 %u ms），最長間隔 %lu ms，USB 忙 %lu，新按下 %lu｜鍵鼠幀最長間隔 %lu ms，CRC 錯 %lu｜映射迴圈最長 %lu ms",
                                (unsigned long)(n - last), profile.touch_ms ? profile.touch_ms : TOUCH_MS_DEFAULT, (unsigned long)gap, (unsigned long)busy, (unsigned long)downs,
                                (unsigned long)in_gap, (unsigned long)sources[0].rx.crc_errors, (unsigned long)lg);
        last = n;
    }
}
