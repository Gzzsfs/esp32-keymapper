// S3-B：從 S3-A 接收鍵鼠狀態，按鍵位設定轉成觸控，經 USB 送給手機。
// 接線：B GPIO18(RX) <- A GPIO17(TX)，B GPIO17(TX) -> A GPIO18(RX)，GND 相連
// 測試用：COM 口（115200）也接受同樣的 kmlink 幀，可用電腦模擬 S3-A。S3-A 在線時優先。
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs_flash.h"
#include "applink.h"
#include "kmlink.h"
#include "mapper.h"
#include "usb.h"

static const char *TAG = "touch";

typedef struct {
    uart_port_t port;
    kmlink_rx_t rx;
    kmlink_state_t state;
    uint32_t last_ms;
    bool seen;
} source_t;

static source_t sources[2] = {{.port = UART_NUM_1}, {.port = UART_NUM_0}};
static portMUX_TYPE src_lock = portMUX_INITIALIZER_UNLOCKED;

static SemaphoreHandle_t lock;              // 保護以下設定和映射狀態
static profile_t profile;
static uint8_t raw[PROFILE_MAX_LEN];        // 原始 profile，供 APP 讀回
static uint16_t raw_len;
static mapper_t mapper;
static bool edit_mode;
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

uint8_t app_on_set_profile(const uint8_t *d, uint16_t len)
{
    if (!apply(d, len)) return 0;
    nvs_handle_t h;
    esp_err_t err = nvs_open("keymap", NVS_READWRITE, &h);
    if (err == ESP_OK) {
        err = nvs_set_blob(h, "profile", d, len);
        if (err == ESP_OK) err = nvs_commit(h);
        nvs_close(h);
    }
    ESP_LOGI(TAG, "收到鍵位：%u 個按鍵，存檔 %s", profile.node_count, esp_err_to_name(err));
    return err == ESP_OK ? 1 : 2;
}

static void load_profile(void)
{
    static uint8_t buf[PROFILE_MAX_LEN];
    size_t len = sizeof buf;
    nvs_handle_t h;
    bool ok = false;
    if (nvs_open("keymap", NVS_READONLY, &h) == ESP_OK) {
        ok = nvs_get_blob(h, "profile", buf, &len) == ESP_OK && apply(buf, len);
        nvs_close(h);
    }
    if (!ok) mapper.game_mode = false;      // 還沒設定鍵位時當普通鼠標用
    ESP_LOGI(TAG, "%s", ok ? "已載入鍵位" : "沒有鍵位，以普通鼠標運作");
}

uint16_t app_on_get_profile(uint8_t *out, uint16_t max)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    uint16_t n = raw_len <= max ? raw_len : 0;
    memcpy(out, raw, n);
    xSemaphoreGive(lock);
    return n;
}

void app_on_edit(bool on)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    if (on != edit_mode) {
        edit_mode = on;
        mapper_release(&mapper);
        mapper.game_mode = !on && raw_len;
        ESP_LOGI(TAG, "編輯模式 %s", on ? "開" : "關");
    }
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

// 只有新版懸浮窗在線時才接管左 Alt。USB 傳輸在鎖外執行。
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
            s->state = st;
            s->last_ms = now_ms();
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
        }
    }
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
    }
    if (wheel) applink_key_event(wheel > 0 ? CODE_WHEEL_UP : CODE_WHEEL_DOWN, true);
}

static void map_task(void *arg)
{
    TickType_t wake = xTaskGetTickCount();
    touch_t panel[MAPPER_SLOTS];
    while (true) {
        xTaskDelayUntil(&wake, 1);
        uint32_t now = now_ms();
        kmlink_state_t in;
        bool up = get_input(&in, now);

        xSemaphoreTake(lock, portMAX_DELAY);
        mapper.cursor_enabled = cursor_requested && now_ms() - cursor_request_ms < 3000 && raw_len && !edit_mode;
        if (up != link_up) {
            ESP_LOGI(TAG, "鍵鼠輸入%s", up ? "已連線" : "斷線，鬆開所有按鍵");
            link_up = up;
        }
        link_flags = up ? in.flags : 0;
        if (!up) {
            mapper_release(&mapper);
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
        uint8_t kb[8] = {0};                          // 斷線和編輯模式時等於鬆開全部按鍵
        if (up && !edit_mode) mapper_keyboard(&mapper, &profile, &in, kb);
        usb_send_keyboard(kb);                        // 先送鍵盤；鼠標位移會累積到下一次，不會丟
        if (usb_send_mouse(mapper.mouse_buttons, mapper.mouse_dx, mapper.mouse_dy, mapper.mouse_wheel))
            mapper.mouse_dx = mapper.mouse_dy = mapper.mouse_wheel = 0;
        xSemaphoreGive(lock);
        usb_send_touch(panel, now);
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
    open_uart(&sources[1], 115200, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    xTaskCreatePinnedToCore(map_task, "map", 4096, NULL, 11, NULL, 1);

    uint32_t last = 0;
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        uint32_t n = usb_touch_reports();
        if (n != last) ESP_LOGI(TAG, "觸控 %lu Hz，UART CRC 錯誤 %lu", (unsigned long)(n - last),
                                (unsigned long)sources[0].rx.crc_errors);
        last = n;
    }
}
