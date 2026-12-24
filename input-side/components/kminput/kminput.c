// USB Host 讀取鍵鼠（可經 Hub），整理成 kmlink_state_t；S3-A 和 P4 單板共用。
// 骨架來自 ESP-IDF 官方範例 examples/peripherals/usb/host/hid（Unlicense / CC0-1.0）。
#include "kminput.h"
#include <inttypes.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_system.h"
#include "soc/usb_dwc_struct.h"
#include "usb/hid_host.h"
#include "usb/hid_usage_keyboard.h"
#include "usb/usb_host.h"
#include "hid_iface.h"
#include "iface_order.h"
#include "usb_watch.h"
#ifdef KM_P4_HUB
#include "p4_hub.h"
#endif

static const char *TAG = "input";

#if CONFIG_IDF_TARGET_ESP32P4
#define DWC USB_DWC_HS           // P4 用高速口（HUSB）讀鍵鼠
#else
#define DWC USB_DWC
#endif
#define MAX_IFACES  6            // 最多同時開幾個介面；真正的上限是 USB 通道

typedef struct {
    hid_host_device_handle_t handle;   // NULL = 空位
    uint8_t addr;                      // USB 地址：分辨是不是同一個設備的介面
    bool boot;                         // 標準的 Boot 鍵盤或鼠標；false = 靠報告描述符認出來的
    bool sure;                         // 設備的主介面；false = 附帶的，可能是從不送資料的假鍵盤、假鼠標
    bool started;
    bool hub;                          // 已確認是外接 Hub 下游，直連設備不加重試
    bool motion, scroll;               // 同接收器只累計一份位移、一份滾輪
    bool fallback_mouse;               // 有描述符但找不到位移欄位，只能試 Boot
    bool kbd, mouse;                   // 能用的是哪一種（一個介面可能兩種都有）
    bool seen_kbd, seen_mouse;         // 真的送過按鍵、移動
    hid_iface_t io;                    // 報告怎麼讀，見 hid_iface.h
    uint8_t mods, keys[6], buttons;
} iface_t;

typedef struct {
    enum { EV_CONNECTED, EV_RECOVER } type;
    hid_host_device_handle_t handle;
} event_t;

static uint32_t now_ms(void) { return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS); }

static QueueHandle_t events;
static void (*changed)(void);
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;   // 保護以下狀態
static iface_t ifaces[MAX_IFACES];
static uint16_t acc_x, acc_y, acc_wheel;
static uint32_t mouse_reports;
static uint8_t usb_diag = KMLINK_D_TRYING;   // 現在認到什麼程度，經 diag 送出去
static uint8_t transfer_errors;              // 診斷：USB 傳輸錯誤次數，經 flags 高 6 位送給 S3-B

// ---------------------------------------------------------------- HID 報告

// 診斷（2026-12-09 iOS 測試：按住兩鍵時手指一起放開又按下）：鍵盤原始報告有變化、或 USB 傳輸出錯時，
// 從 COM 口印一行。內容只有按鍵碼。查完把 KBD_TRACE 改成 0。
#define KBD_TRACE 0
#if KBD_TRACE
static uint8_t trace_last[MAX_IFACES][8];
static uint32_t trace_same[MAX_IFACES];
#endif

static void on_input(iface_t *f, const uint8_t *d, size_t len)
{
#if KBD_TRACE
    const int fi = f - ifaces;
    if (f->kbd && len >= 8 && memcmp(trace_last[fi], d, 8)) {
        ESP_LOGI(TAG, "RAW 介面%d len=%u 重複%" PRIu32 " | %02X %02X | %02X %02X %02X %02X %02X %02X", fi, (unsigned)len,
                 trace_same[fi], d[0], d[1], d[2], d[3], d[4], d[5], d[6], d[7]);
        memcpy(trace_last[fi], d, 8);
        trace_same[fi] = 0;
    } else if (f->kbd && len >= 8) trace_same[fi]++;
#endif
    portENTER_CRITICAL(&lock);
    hid_state_t s = {.mods = f->mods, .buttons = f->buttons};
    memcpy(s.keys, f->keys, 6);
    if (hid_iface_input(&f->io, d, len, &s)) {
        // 有的接收器會跨介面重送位移，有的把按鍵、位移和滾輪分開送。
        // 位移、滾輪分別由第一個有對應輸入的介面負責，按鍵仍由快照合併。
        if (f->hub && (((s.dx || s.dy) && !f->motion) || (s.wheel && !f->scroll))) {
            for (int i = 0; i < MAX_IFACES; i++) {
                const iface_t *o = &ifaces[i];
                if (o == f || !o->handle || o->addr != f->addr) continue;
                if (o->motion) s.dx = s.dy = 0;
                if (o->scroll) s.wheel = 0;
            }
            if (s.dx || s.dy) f->motion = true;
            if (s.wheel) f->scroll = true;
        }
        f->buttons = s.buttons;
        acc_x += s.dx;
        acc_y += s.dy;
        acc_wheel += s.wheel;
        mouse_reports++;
        if (s.dx || s.dy || s.wheel || s.buttons) f->seen_mouse = true;
    }
#ifdef KM_P4_HUB
    const bool had_keys = f->seen_kbd;
#endif
    if (s.mods) f->seen_kbd = true;
    for (int k = 0; k < 6; k++) if (s.keys[k]) f->seen_kbd = true;
    f->mods = s.mods;
    memcpy(f->keys, s.keys, 6);
#ifdef KM_P4_HUB
    // 同址獨立鍵盤確實送過按鍵後，停用鼠標附帶的鍵盤狀態。避免同一按鍵
    // 佔兩格，或只有獨立鍵盤送鬆開時卡鍵。不同 USB 地址互不影響。
    if (f->hub && !had_keys && f->seen_kbd) {
        for (int i = 0; i < MAX_IFACES; i++) {
            iface_t *o = &ifaces[i];
            if (!o->handle || o->addr != f->addr || !o->seen_kbd || o->kbd == f->kbd) continue;
            iface_t *aux = f->kbd ? o : f;
            aux->seen_kbd = false;
            aux->mods = 0;
            memset(aux->keys, 0, sizeof aux->keys);
        }
    }
#endif
    portEXIT_CRITICAL(&lock);
}

static volatile bool room;                                // 有介面拔掉了，沒通道可開的可以再試

static void free_iface(iface_t *f)
{
    portENTER_CRITICAL(&lock);
    *f = (iface_t){0};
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
    if (f->handle != h) return;
    switch (event) {
    case HID_HOST_INTERFACE_EVENT_INPUT_REPORT: {
        if (!f->started) return;
        uint8_t data[128];
        size_t len = 0;
        if (hid_host_device_get_raw_input_report_data(h, data, sizeof data, &len) != ESP_OK) return;
        on_input(f, data, len);
        break;
    }
    case HID_HOST_INTERFACE_EVENT_TRANSFER_ERROR: {
        if (!f->started) return;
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
        if (f->kbd || f->mouse) ESP_LOGI(TAG, "%s已拔出", f->kbd ? "鍵盤" : "鼠標");
        hid_host_device_close(h);
        free_iface(f);
        room = true;
        break;
    default:
        return;
    }
    if (changed) changed();
}

// ---------------------------------------------------------------- 設備連接

static void set_protocol(hid_host_device_handle_t h, bool boot)
{
    if (hid_class_request_set_protocol(h, boot ? HID_REPORT_PROTOCOL_BOOT : HID_REPORT_PROTOCOL_REPORT) != ESP_OK && boot)
        ESP_LOGW(TAG, "不接受 Boot 協議，改照描述符讀");
}

// 開介面和處理拔出在不同任務。只讓設定任務稍等，既有鍵鼠的輸入回呼不必等。
// 同一個槽位只能由本任務重用，睡醒後仍須確認拔出回呼沒有清掉它。
static bool retry_hid(iface_t *f, hid_host_device_handle_t h, unsigned attempt)
{
    if (attempt >= 2) return false;
    portENTER_CRITICAL(&lock);
    bool retry = f->hub && f->handle == h;
    portEXIT_CRITICAL(&lock);
    if (!retry) return false;
    vTaskDelay(pdMS_TO_TICKS(attempt ? 80 : 20));
    portENTER_CRITICAL(&lock);
    retry = f->handle == h;
    portEXIT_CRITICAL(&lock);
    return retry;
}

static const uint8_t *read_descriptor(iface_t *f, hid_host_device_handle_t h, size_t *len)
{
    for (unsigned attempt = 0; ; attempt++) {
        uint32_t before = now_ms();
        *len = 0;
        const uint8_t *d = hid_host_get_report_descriptor(h, len);
        // 只重試快速失敗。驅動等到控制傳輸逾時（5 秒）後不能再重用未完成的請求。
        if (d || now_ms() - before >= 250 || !retry_hid(f, h, attempt)) return d;
        ESP_LOGW(TAG, "設備 %u 重讀 HID 報告描述符（%u/2）", f->addr, attempt + 1);
    }
}

static bool setup_keyboard(hid_host_device_handle_t h, iface_t *f)
{
    size_t len = 0;
    const uint8_t *desc = read_descriptor(f, h, &len);
    if (f->handle != h) return false;
    hid_iface_t io;
    const bool boot = hid_iface_boot_keyboard(&io, desc, len);
    if (!io.kbd && !io.mouse) return false;
    f->io = io;
    set_protocol(h, boot);
    if (!io.kbd) ESP_LOGI(TAG, "標稱鍵盤介面實際只有鼠標，改照鼠標描述符讀");
    else if (!boot) ESP_LOGI(TAG, "鍵盤照描述符讀（帶 Report ID%s）", io.mouse ? "，同一個介面也有鼠標" : "");
    // 每 100 ms（25 × 4 ms）重送一次目前狀態，不只在按鍵改變時才送：傳輸出錯被清掉的按鍵會自己恢復，
    // 不用放開重按。不支援的鍵盤會回錯誤，那就維持只在改變時送。
    if (io.kbd && hid_class_request_set_idle(h, 25, 0) != ESP_OK) hid_class_request_set_idle(h, 0, 0);
    return true;
}

static void setup_mouse(hid_host_device_handle_t h, iface_t *f)
{
    size_t len = 0;
    const uint8_t *desc = read_descriptor(f, h, &len);
    if (f->handle != h) return;
    hid_iface_t io;
    const bool boot = hid_iface_boot_mouse(&io, desc, len);
#ifdef KM_P4_HUB
    if (f->hub && !boot) hid_iface_hub_mouse_keys(&io, desc, len);
#endif
    f->fallback_mouse = boot && desc && len;
    f->io = io;
    set_protocol(h, boot);
    if (boot) ESP_LOGW(TAG, "看不懂鼠標描述符，改用 Boot 格式（側鍵不可用）");
    else ESP_LOGI(TAG, "鼠標：%u 鍵，X/Y %u 位，滾輪%s", io.layout.buttons.size, io.layout.x.size, io.layout.wheel.size ? "有" : "無");
    if (io.extras) ESP_LOGI(TAG, "同一個介面另有 %u 種鼠標報告，一起讀", io.extras);
}

// 開介面前後的共用資訊，給 iface_order.c 排次序
static void list_open(iface_info_t o[MAX_IFACES])
{
    portENTER_CRITICAL(&lock);
    for (int i = 0; i < MAX_IFACES; i++) {
        const iface_t *f = &ifaces[i];
        o[i] = (iface_info_t){.addr = f->addr, .used = f->handle, .boot = f->boot, .kbd = f->kbd, .mouse = f->mouse, .seen = f->seen_kbd || f->seen_mouse,
                              .real_kbd = f->kbd && (f->sure || f->seen_kbd), .real_mouse = f->mouse && (f->sure || f->seen_mouse), .typed = f->seen_kbd};
    }
    portEXIT_CRITICAL(&lock);
}

static iface_t *open_iface(hid_host_device_handle_t h, const hid_host_dev_params_t *p, bool boot, bool hub, bool sure)
{
    iface_t *f = NULL;
    portENTER_CRITICAL(&lock);
    for (int i = 0; i < MAX_IFACES && !f; i++) if (!ifaces[i].handle) f = &ifaces[i];
    if (f) *f = (iface_t){.handle = h, .addr = p->addr, .boot = boot, .hub = hub, .sure = sure};
    portEXIT_CRITICAL(&lock);
    if (!f) return NULL;

    const hid_host_device_config_t cfg = {.callback = interface_cb, .callback_arg = f};
    esp_err_t err = hid_host_device_open(h, &cfg);
    if (err == ESP_OK) return f;
    ESP_LOGW(TAG, "設備 %u 介面 %u 打不開：%s（可能 USB 通道不足）", p->addr, p->iface_num, esp_err_to_name(err));
    free_iface(f);
    return NULL;
}

static bool close_iface(iface_t *f)
{
    // 通道估算可能耗時，讓位前再核對這個介面是否已經收到報告。
    portENTER_CRITICAL(&lock);
    hid_host_device_handle_t h = f->handle;
    bool safe = h && !f->seen_kbd && !f->seen_mouse;
    bool was_started = f->started;
    portEXIT_CRITICAL(&lock);
    if (!safe) return false;
    if (hid_host_device_close(h) != ESP_OK) {
        if (was_started && f->handle == h) hid_host_device_start(h);
        return false;
    }
    ESP_LOGW(TAG, "USB 通道不夠，關掉一個沒用過的附帶介面，讓給真正的鍵鼠");
    return true;
}

// 還沒開的介面。報到後先不開，等 USB 安靜下來（同時插著的都認完）再照 iface_order.h 的次序開：
// 一來真正的鍵鼠先拿到通道，二來低速鍵盤一開始讀，同一個 Hub 上的低速鼠標就容易識別失敗（晶片一個時段只能發一次低速封包）
typedef struct { hid_host_device_handle_t handle; uint8_t addr, iface, proto, tries; bool boot, first, stuck; uint32_t at, failed_at; } wait_t;   // stuck：沒有通道可開，等有空位
#define WAITS     12
static wait_t waits[WAITS];
static uint32_t last_connect;                              // 最後一次有介面報到
#define QUIET_MS  400       // 這麼久沒有新介面、也沒有設備還在識別，就開始開
#define WAIT_MAX  3000      // 有設備卡在識別時最多等這麼久
#define SETTLE_MS 2000      // 有標準介面的設備的其他介面，等 USB 安靜這麼久才看
#define OPEN_TRIES 3
#define HUB_OPEN_TRIES (OPEN_TRIES + 2)

static bool still_there(const wait_t *w)
{
    hid_host_dev_params_t p;
    return hid_host_device_get_params(w->handle, &p) == ESP_OK && p.addr == w->addr && p.iface_num == w->iface;
}

static void on_connected(hid_host_device_handle_t h)
{
    hid_host_dev_params_t p;
    if (hid_host_device_get_params(h, &p) != ESP_OK) return;
    last_connect = now_ms();
    room = true;
    const bool boot = p.sub_class == HID_SUBCLASS_BOOT_INTERFACE && (p.proto == HID_PROTOCOL_KEYBOARD || p.proto == HID_PROTOCOL_MOUSE);
    bool first = boot;
    wait_t *slot = NULL;
    for (int i = 0; i < WAITS; i++) {
        wait_t *w = &waits[i];
        if (w->handle && !still_there(w)) w->handle = NULL;   // 已拔出
        if (w->handle) first &= !w->boot || w->addr != p.addr;
        else if (!slot) slot = w;
    }
    for (int i = 0; i < MAX_IFACES; i++) first &= !ifaces[i].handle || !ifaces[i].boot || ifaces[i].addr != p.addr;
    if (!slot) { ESP_LOGW(TAG, "介面太多，略過"); return; }
    *slot = (wait_t){.handle = h, .addr = p.addr, .iface = p.iface_num, .proto = p.proto, .boot = boot, .first = first, .at = last_connect};
}

// 報告帶鼠標欄位的鍵盤，或看不懂描述符的 Boot 鼠標，可能完全不送位移。
// 還沒有位移時允許同一接收器多試一個專用鼠標，仍排在主介面後面，不搶別的設備。
static bool try_second_mouse(uint8_t addr)
{
    bool allow = false;
    portENTER_CRITICAL(&lock);
    for (int i = 0; i < MAX_IFACES; i++) {
        const iface_t *f = &ifaces[i];
        if (!f->handle || f->addr != addr || !f->mouse) continue;
        if (allow || !f->sure || f->motion || !(f->kbd || f->fallback_mouse)) { allow = false; break; }
        allow = true;
    }
    portEXIT_CRITICAL(&lock);
    return allow;
}

// close 成功時，驅動會同步回呼 DISCONNECTED 清掉槽位。失敗時仍可能收到
// 回呼，不能把槽位交給下一個裝置，也不能把這個沒有啟動的介面計作鍵鼠。
static void discard_iface(iface_t *f, hid_host_device_handle_t h)
{
    if (f->handle != h || hid_host_device_close(h) == ESP_OK) return;
    portENTER_CRITICAL(&lock);
    if (f->handle == h) *f = (iface_t){.handle = h, .addr = f->addr};
    portEXIT_CRITICAL(&lock);
    ESP_LOGW(TAG, "關閉無效介面失敗，等待拔出");
}

// 打開並設定好，先不開始讀。回傳 false = 打不開，下次再試
static bool open_one(const wait_t *w, int rank, bool hub)
{
    const hid_host_dev_params_t p = {.addr = w->addr, .iface_num = w->iface};
    iface_info_t o[MAX_IFACES], me = {.addr = w->addr};
    bool kbd, mouse;
    list_open(o);                                          // 還沒打開自己，看到的都是其他介面
    iface_have(&me, o, MAX_IFACES, &kbd, &mouse);
    // 同一把鍵盤的第二個 Boot 鍵盤介面：只照描述符讀，不盲讀（曾把 Report ID 當成左 Ctrl 常按），也不切協議，免得影響主介面
    const bool second = w->boot && w->proto == HID_PROTOCOL_KEYBOARD && kbd;
    if (iface_second_kbd(o, MAX_IFACES, w->addr)) kbd = false;
    iface_t *f = open_iface(w->handle, &p, w->boot, hub, rank < 2);
    if (!f) return false;
    if (w->boot && !second) {
        if (w->proto == HID_PROTOCOL_KEYBOARD) {
            if (!setup_keyboard(w->handle, f)) {
                if (f->handle != w->handle) return true;
                ESP_LOGI(TAG, "設備 %u 介面 %u 標稱 Boot 鍵盤但無鍵鼠欄位，略過並釋放通道", w->addr, w->iface);
                discard_iface(f, w->handle);
                return true;
            }
        } else setup_mouse(w->handle, f);
    } else {
        size_t len = 0;
        const uint8_t *desc = read_descriptor(f, w->handle, &len);   // 驅動規定要先打開才能讀
        if (f->handle != w->handle) return true;
        hid_iface_t io;
        if (hub && mouse && try_second_mouse(w->addr)) mouse = false;
        if (!hid_iface_other(&io, desc, len, kbd, mouse)) {                      // 不是鍵鼠，把通道還回去
            discard_iface(f, w->handle);
            return true;
        }
        f->io = io;
    }
    portENTER_CRITICAL(&lock);
    if (f->handle) { f->kbd = f->io.kbd; f->mouse = f->io.mouse; }               // 設定到一半被拔掉就不算
    portEXIT_CRITICAL(&lock);
    return true;
}

static void look(usb_seen_t *s);


static void open_waiting(uint32_t now)
{
    usb_host_lib_info_t info;
    uint8_t addr[16];
    int n = 0;
    bool any = false, late = false;
    for (int i = 0; i < WAITS; i++) if (waits[i].handle) {
        any = true;
        if (room) { waits[i].stuck = false; waits[i].tries = 0; }
        late |= !waits[i].stuck && now - waits[i].at >= WAIT_MAX;
    }
    room = false;
    if (!any || usb_host_lib_info(&info) != ESP_OK || usb_host_device_addr_list_fill(sizeof addr, addr, &n) != ESP_OK) return;
    if (!late && (now - last_connect < QUIET_MS || info.num_devices > n)) return;
#ifdef KM_P4_HUB
    // 有些埠正在上電或重新枚舉，還沒有 USBH 物件。等其他口先報到，沿用原本 3 秒上限。
    if (!late && p4_pending_ports()) return;
#endif

#ifdef KM_P4_HUB
    // 此主機只啟用一個根埠。地址清單包含 Hub，所以第二個已枚舉的設備必在其下。
    const bool hub = n > 1;
#else
    const bool hub = false;
#endif
    bool skip[WAITS] = {0};
    while (true) {
        iface_info_t w[WAITS], o[MAX_IFACES];
        int best = -1, rank = 9;
        for (int i = 0; i < WAITS; i++) w[i] = (iface_info_t){.addr = waits[i].addr, .used = waits[i].handle, .boot = waits[i].boot, .first = waits[i].first,
                                                              .kbd = waits[i].boot && waits[i].proto == HID_PROTOCOL_KEYBOARD,
                                                              .mouse = waits[i].boot && waits[i].proto == HID_PROTOCOL_MOUSE};
        list_open(o);
        for (int i = 0; i < WAITS; i++) {
            if (!w[i].used || skip[i]) continue;
            // 初次連續失敗後錯開兩次重試。走完仍失敗就等拔插或釋放資源。
            if (hub && waits[i].tries >= OPEN_TRIES) {
                if (waits[i].tries >= HUB_OPEN_TRIES ||
                    now - waits[i].failed_at < (waits[i].tries == OPEN_TRIES ? 250u : 1000u)) continue;
            }
            int r = iface_rank(w, WAITS, i, o, MAX_IFACES);
            if (r < 0 && hub && (w[i].mouse || !w[i].boot) && try_second_mouse(w[i].addr))
                r = w[i].boot ? 2 : 3;
            if (r < 0) { waits[i].handle = NULL; continue; }
            if (waits[i].stuck && iface_victim(&w[i], r, o, MAX_IFACES) < 0) continue;
            if (r < rank && (r < 3 || now - last_connect >= SETTLE_MS)) { best = i; rank = r; }
        }
        if (best < 0) break;
        wait_t *l = &waits[best];
        skip[best] = true;
        if (!still_there(l)) { l->handle = NULL; continue; }
        if (open_one(l, rank, hub)) { l->handle = NULL; continue; }
        int v = iface_victim(&w[best], rank, o, MAX_IFACES);
        if (hub && v >= 0) {
            // close 會從 HID 驅動移除介面。不能因為另一件第一次打不開就永久丟掉它。
            usb_seen_t s;
            look(&s);
            for (int i = 0; i < MAX_IFACES; i++) {
                if (!o[i].used && s.channels < USB_CHANNELS) { v = -1; break; }
            }
        }
        if (v >= 0 && close_iface(&ifaces[v])) skip[best] = false;
        else {
            l->failed_at = now_ms();
            if (++l->tries >= (hub ? HUB_OPEN_TRIES : OPEN_TRIES)) l->stuck = true;
        }
    }

    for (int i = 0; i < MAX_IFACES; i++) {                 // 全部設定好才一起開始讀
        iface_t *f = &ifaces[i];
        hid_host_device_handle_t h = f->handle;
        if (!h || f->started || (!f->kbd && !f->mouse)) continue;
        f->started = true;
        esp_err_t err = hid_host_device_start(h);
        // HID 1.2.1 送出第一筆 IN 之前就設成 ACTIVE。失敗時必須先 stop 回 READY。
        for (unsigned attempt = 0; err != ESP_OK && err != ESP_ERR_INVALID_ARG && err != ESP_ERR_NOT_FOUND &&
                                   err != ESP_ERR_NOT_FINISHED && retry_hid(f, h, attempt); attempt++) {
            ESP_LOGW(TAG, "設備 %u 重試第一筆 HID 輸入（%u/2）", f->addr, attempt + 1);
            if (hid_host_device_stop(h) != ESP_OK || f->handle != h) break;
            err = hid_host_device_start(h);
        }
        if (f->handle != h) continue;
        ESP_LOGI(TAG, "設備 %u：%s %s%s%s", f->addr, f->kbd && f->mouse ? "鍵盤＋鼠標" : f->kbd ? "鍵盤" : "鼠標",
                 err == ESP_OK ? "就緒" : esp_err_to_name(err), f->boot ? "" : "（非 Boot）", f->sure ? "" : "（附帶介面）");
        if (err != ESP_OK) discard_iface(f, h);
    }
}

static void device_cb(hid_host_device_handle_t h, const hid_host_driver_event_t event, void *arg)
{
    const event_t ev = {EV_CONNECTED, h};
    if (event == HID_HOST_DRIVER_EVENT_CONNECTED) xQueueSend(events, &ev, 0);
}

static unsigned periph_map;

static void usb_lib_task(void *arg)
{
    const usb_host_config_t cfg = {.intr_flags = ESP_INTR_FLAG_LEVEL1, .peripheral_map = periph_map};
    ESP_ERROR_CHECK(usb_host_install(&cfg));
    xTaskNotifyGive(arg);
    while (true) {
        uint32_t flags;
        usb_host_lib_handle_events(portMAX_DELAY, &flags);
    }
}

// ---------------------------------------------------------------- 認不到鍵鼠時自動重試

static usb_host_client_handle_t client;                    // 只用來看接了哪些設備，鍵鼠還是 HID 驅動在管
static RTC_NOINIT_ATTR uint32_t restarts;                   // 為了救 USB 連續重新開機幾次；斷電後是亂數，所以高位放標記
#define RESTART_MARK 0x55534200u
static int restart_max = 3, flg_pin = -1;
static void (*restart_fn)(void);

void kminput_on_restart(void (*restart)(void), int max_restarts) { restart_fn = restart; restart_max = max_restarts; }
void kminput_overcurrent_pin(int gpio) { flg_pin = gpio; }

static void client_cb(const usb_host_client_event_msg_t *msg, void *arg) {}

// 以下用連結器的 --wrap 接在 ESP-IDF 的 USB 主機裡（見 CMakeLists.txt），都在 usb_lib 任務執行；同 S3-A 的 main.c。
// 簽名要和 ESP-IDF 的 usbh.h、ext_hub.h 一致（5.5.1 和 5.5.6 核對過相同），換版本時要再核對。
#ifndef KM_P4_HUB
static volatile uint8_t hub_fails;                         // Hub 上識別失敗的次數，重新連接時歸零
static bool skipping;                                      // 這次關口是我們自己略過的，不是失敗
#endif

esp_err_t usbh_dev_get_info(usb_device_handle_t dev, usb_device_info_t *info);
esp_err_t __real_usbh_dev_set_config_desc(usb_device_handle_t dev, const usb_config_desc_t *cfg);
esp_err_t __wrap_usbh_dev_set_config_desc(usb_device_handle_t dev, const usb_config_desc_t *cfg)
{
    // 擴展塢自帶的讀卡器、網卡等既耗電又佔 USB 通道。
    // 在這裡回錯誤，驅動就照識別失敗處理：關掉那個口、還回通道。直接插在 USB 口上的不略過，才說得出「不是鍵盤或鼠標」
    usb_device_info_t info;
#ifdef KM_P4_HUB
    if (usbh_dev_get_info(dev, &info) == ESP_OK && info.parent.dev_hdl) {
        usb_device_info_t parent = {0};
        usbh_dev_get_info(info.parent.dev_hdl, &parent);
        ESP_LOGI(TAG, "Hub %u 第 %u 口 → 設備 %u，%s", parent.dev_addr, info.parent.port_num,
                 info.dev_addr, info.speed == USB_SPEED_LOW ? "LS" : "FS");
        if (!usb_config_useful((const uint8_t *)cfg, cfg->wTotalLength) &&
            p4_skip_port(info.parent.dev_hdl, info.parent.port_num)) return ESP_ERR_NOT_SUPPORTED;
    }
#else
    if (!usb_config_useful((const uint8_t *)cfg, cfg->wTotalLength) && usbh_dev_get_info(dev, &info) == ESP_OK && info.parent.dev_hdl) {
        ESP_LOGI(TAG, "Hub 上有不是鍵鼠的設備，略過，把電源與通道留給鍵鼠");
        skipping = true;
        return ESP_ERR_NOT_SUPPORTED;
    }
#endif
    usb_config_trim((uint8_t *)cfg, cfg->wTotalLength);      // 拿掉無用的輸出端點，並把間隔 0 改成 10 ms
    return __real_usbh_dev_set_config_desc(dev, cfg);
}

#ifndef KM_P4_HUB
esp_err_t __real_ext_hub_port_disable(void *hub, uint8_t port);
esp_err_t __wrap_ext_hub_port_disable(void *hub, uint8_t port)
{
    if (!skipping) {
        ESP_LOGW(TAG, "Hub 第 %u 口的設備識別失敗", port);
        if (hub_fails < 255) hub_fails++;
    }
    skipping = false;
    return __real_ext_hub_port_disable(hub, port);
}
#endif

static void look(usb_seen_t *s)
{
    static uint32_t last_reports, active;
    *s = (usb_seen_t){.conn = DWC.hprt_reg.prtconnsts, .over = flg_pin >= 0 && !gpio_get_level(flg_pin)};
#ifdef KM_P4_HUB
    s->over |= p4_hub_overcurrent();
    s->pending = p4_pending_ports();
    s->fails = p4_failed_ports();
    s->hub_error = p4_hub_setup_failed();
#endif
    bool busy = false;
    portENTER_CRITICAL(&lock);
    for (int i = 0; i < MAX_IFACES; i++) {
        const iface_t *f = &ifaces[i];
        if (!f->handle) continue;
        s->channels++;
#ifdef KM_P4_HUB
        s->kbd |= f->seen_kbd || (f->kbd && f->sure);
#else
        s->kbd |= f->kbd && (f->sure || f->seen_kbd);
#endif
        s->mouse |= f->mouse && (f->sure || f->seen_mouse);
        busy |= f->mods || f->buttons;
        for (int k = 0; k < 6; k++) busy |= f->keys[k];
    }
    busy |= mouse_reports != last_reports;
    last_reports = mouse_reports;
    portEXIT_CRITICAL(&lock);
    if (busy) active = now_ms();
    s->idle = now_ms() - active > 2000;

    usb_host_lib_info_t info;
    uint8_t addr[16];
    int n = 0;
    if (usb_host_lib_info(&info) != ESP_OK || usb_host_device_addr_list_fill(sizeof addr, addr, &n) != ESP_OK) return;
#ifndef KM_P4_HUB
    if (!s->conn) hub_fails = 0;
    s->fails = hub_fails;
#endif
    s->devices = info.num_devices;
    s->ready = n;
    s->channels += info.num_devices;
    if (s->kbd && s->mouse) return;                         // 都正常就不用再細看
    for (int i = 0; i < n; i++) {
        usb_device_handle_t d;
        const usb_device_desc_t *desc;
        if (usb_host_device_open(client, addr[i], &d) != ESP_OK) continue;
        if (usb_host_get_device_descriptor(d, &desc) == ESP_OK && desc->bDeviceClass == USB_CLASS_HUB) { s->hubs++; s->channels++; }
        usb_host_device_close(client, d);
    }
}

static int device_count(void)
{
    usb_host_lib_info_t info;
    return usb_host_lib_info(&info) == ESP_OK ? info.num_devices : 0;
}

// 等於幫用戶拔插一次。5V 是板子直接接的，關不掉；這裡是讓 USB 口斷開再連，Hub 和鍵鼠會重新報到
static void reconnect(void)
{
    memset(waits, 0, sizeof waits);
#ifndef KM_P4_HUB
    hub_fails = 0;
#endif
    if (device_count()) {
        ESP_LOGW(TAG, "沒認到鍵鼠，重新連接 USB 口");
        usb_host_lib_set_root_port_power(false);
        for (int i = 0; i < 40 && device_count(); i++) vTaskDelay(pdMS_TO_TICKS(50));
        vTaskDelay(pdMS_TO_TICKS(300));
#ifndef KM_P4_HUB
        hub_fails = 0;                                     // 斷開時正在識別的也會算一次失敗，不要帶到這一輪
#endif
        for (int i = 0; i < 20 && !device_count(); i++) {
            if (usb_host_lib_set_root_port_power(true) == ESP_OK) return;
            vTaskDelay(pdMS_TO_TICKS(50));
        }
        restarts = RESTART_MARK;                           // 口已經關了，一定要重新開機
    } else if ((restarts & 0xFF) >= restart_max) return;
    // 有東西接著，驅動卻一個設備都沒有登記：這時關電源會讓驅動當掉，直接重新開機
    ESP_LOGW(TAG, "USB 驅動沒有反應，重新開機");
    restarts++;
    if (restart_fn) restart_fn();
    esp_restart();
}

// 上次是電壓不足重啟的：開機後這麼久都說「耗電太大」。鍵鼠帶不動時板子會反覆重啟、鍵鼠燈一直閃，用戶看不到原因
#define BROWNOUT_SHOW_MS 20000

static volatile bool hide_doubtful;   // 有設備識別失敗時，沒送過資料的附帶介面不算接上，不然 APP 會說鼠標正常

static void watch_usb(void)
{
    static const char *const WHY[] = {"", "USB 口沒有設備（沒插、沒有電或轉接頭不通）", "正在識別", "設備識別失敗，自動重試中", "只認到 Hub，上面沒有鍵鼠",
                                      "認到設備，但不是鍵盤或鼠標", "設備太多，USB 通道用完", "過流", "正常"};
    static usb_watch_t w;
    static uint32_t last;
    if (now_ms() - last < 250) return;
    last = now_ms();
    usb_host_client_handle_events(client, 0);
    usb_seen_t s;
    look(&s);
    uint8_t d;
    hide_doubtful = s.devices > s.ready || s.fails;
    bool again = usb_watch(&w, &s, last, &d);
    if (d != KMLINK_D_OK && last < BROWNOUT_SHOW_MS && esp_reset_reason() == ESP_RST_BROWNOUT) d = KMLINK_D_OVERCURRENT;
#ifdef KM_P4_HUB
    static uint8_t last_fails, last_pending;
    if (s.fails != last_fails || s.pending != last_pending) {
        ESP_LOGI(TAG, "Hub 下游待處理 %u，失敗 %u", s.pending, s.fails);
        last_fails = s.fails;
        last_pending = s.pending;
    }
#endif
    if (d != usb_diag) {
        ESP_LOGI(TAG, "USB 狀態：%s（設備 %u、完成 %u、失敗 %u、Hub %u、通道 %u/%d）", WHY[d], s.devices, s.ready, s.fails, s.hubs, s.channels, USB_CHANNELS);
        usb_diag = d;
    }
    if (s.kbd || s.mouse) restarts = RESTART_MARK;
    if (again) reconnect();
}

// ---------------------------------------------------------------- 發送

void kminput_snapshot(kmlink_state_t *s)
{
    int n = 0;
    s->mods = s->buttons = s->flags = 0;
    memset(s->keys, 0, sizeof s->keys);
    portENTER_CRITICAL(&lock);
    for (int i = 0; i < MAX_IFACES; i++) {
        const iface_t *f = &ifaces[i];
        if (!f->handle) continue;
#ifdef KM_P4_HUB
        if (f->seen_kbd || (f->kbd && (f->sure || !hide_doubtful))) s->flags |= KMLINK_F_KEYBOARD;
#else
        if (f->kbd && (f->sure || f->seen_kbd || !hide_doubtful)) s->flags |= KMLINK_F_KEYBOARD;
#endif
        if (f->mouse && (f->sure || f->seen_mouse || !hide_doubtful)) s->flags |= KMLINK_F_MOUSE;
        s->mods |= f->mods;
        s->buttons |= f->buttons;
        for (int k = 0; k < 6 && n < 6; k++) if (f->keys[k] && !memchr(s->keys, f->keys[k], n)) s->keys[n++] = f->keys[k];
    }
    s->flags |= transfer_errors << KMLINK_F_ERR_SHIFT;
    s->diag = usb_diag;
    s->x = acc_x;
    s->y = acc_y;
    s->wheel = acc_wheel;
    portEXIT_CRITICAL(&lock);
}

uint32_t kminput_mouse_reports(void) { return mouse_reports; }

static void event_task(void *arg)
{
    event_t ev;
    while (true) {
        if (!xQueueReceive(events, &ev, pdMS_TO_TICKS(50))) { open_waiting(now_ms()); watch_usb(); continue; }
        if (ev.type == EV_CONNECTED) {
            on_connected(ev.handle);
        } else {
            vTaskDelay(pdMS_TO_TICKS(10));
            hid_host_dev_params_t p;
            if (hid_host_device_get_params(ev.handle, &p) != ESP_OK) continue;   // 已拔出
            ESP_LOGW(TAG, "設備 %u 傳輸錯誤，重新啟動", p.addr);
            if (hid_host_device_stop(ev.handle) != ESP_OK || hid_host_device_start(ev.handle) == ESP_OK) continue;
            for (int i = 0; i < MAX_IFACES; i++) if (ifaces[i].handle == ev.handle) {     // 起不來了：當成沒接上，讓 watch_usb 重試
                hid_host_device_close(ev.handle);
                free_iface(&ifaces[i]);
            }
        }
    }
}

void kminput_start(unsigned peripheral_map, int core, void (*on_change)(void))
{
    changed = on_change;
    periph_map = peripheral_map;
    events = xQueueCreate(16, sizeof(event_t));
    assert(events);
    xTaskCreatePinnedToCore(usb_lib_task, "usb_lib", 4096, xTaskGetCurrentTaskHandle(), 9, NULL, core);
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

    const hid_host_driver_config_t hid = {
        .create_background_task = true,
        .task_priority = 10,
        .stack_size = 4096,
        .core_id = core,
        .callback = device_cb,
    };
    ESP_ERROR_CHECK(hid_host_install(&hid));
    const usb_host_client_config_t cc = {.max_num_event_msg = 10, .async = {.client_event_callback = client_cb}};
    ESP_ERROR_CHECK(usb_host_client_register(&cc, &client));
    if (esp_reset_reason() != ESP_RST_SW || (restarts & ~0xFFu) != RESTART_MARK) restarts = RESTART_MARK;
    // 插入後的設定（SET_PROTOCOL、SET_IDLE）是控制請求，不能在 HID 驅動的回呼裡做，交給這個任務
    xTaskCreatePinnedToCore(event_task, "kminput", 5120, NULL, 8, NULL, core);
    ESP_LOGI(TAG, "等待鍵鼠接入");
}
