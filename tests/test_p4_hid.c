// 編入 kminput.c 的 HID 開啟、解析、輸入與快照，僅用替身模擬驅動、時間和裝置。
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "hid_iface.h"
#include "iface_order.h"
#include "usb_watch.h"
#include "kmlink.h"

typedef int esp_err_t;
typedef struct device *hid_host_device_handle_t;
typedef struct { uint8_t addr, iface_num, sub_class, proto; } hid_host_dev_params_t;
enum { ESP_ERR_INVALID_ARG = 258, ESP_ERR_NOT_FOUND = 261, ESP_ERR_NOT_FINISHED = 268, ESP_OK = 0,
       HID_PROTOCOL_KEYBOARD = 1, HID_PROTOCOL_MOUSE = 2, HID_SUBCLASS_BOOT_INTERFACE = 1,
       HID_REPORT_PROTOCOL_BOOT = 0, HID_REPORT_PROTOCOL_REPORT = 1, USB_CLASS_HUB = 9 };
typedef enum { HID_HOST_INTERFACE_EVENT_INPUT_REPORT, HID_HOST_INTERFACE_EVENT_TRANSFER_ERROR,
               HID_HOST_INTERFACE_EVENT_DISCONNECTED } hid_host_interface_event_t;
typedef struct {
    void (*callback)(hid_host_device_handle_t, hid_host_interface_event_t, void *);
    void *callback_arg;
} hid_host_device_config_t;
typedef struct { int num_devices; } usb_host_lib_info_t;
typedef uint8_t usb_device_handle_t;
typedef struct { int bDeviceClass; } usb_device_desc_t;
static struct device {
    hid_host_dev_params_t params;
    hid_host_device_config_t cb;
    bool open, started, active, closed, fail_close;
    unsigned miss_open, miss_start, miss_desc, opens, starts, reads, stops, delay_ms;
    uint8_t desc[384], data[16];
    size_t size, len;
} pool[10], *detach;
static bool locked, hide_doubtful;
static int devices, flg_pin = -1;
static unsigned count;
static uint32_t clock_ms;
static uint32_t now_ms(void) { return clock_ms; }
static struct { struct { int prtconnsts; } hprt_reg; } DWC = {{1}};
static void (*changed)(void);
#define portENTER_CRITICAL(l) do { assert(!locked); locked = true; } while (0)
#define portEXIT_CRITICAL(l) do { assert(locked); locked = false; } while (0)
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define xQueueSend(q, e, n) ((void)(e))
#define gpio_get_level(x) (1)
#define client 0
#define p4_pending_ports() 0u
#define p4_failed_ports() 0u
#define p4_hub_setup_failed() false
#define p4_hub_overcurrent() false
#define pdMS_TO_TICKS(x) (x)
static int usb_host_lib_info(usb_host_lib_info_t *i) { i->num_devices = devices; return ESP_OK; }
static int usb_host_device_addr_list_fill(size_t cap, uint8_t *a, int *n)
{
    assert(devices <= (int)cap);
    *n = devices;
    for (int j = 0; j < devices; j++) a[j] = j + 1;
    return ESP_OK;
}
static int usb_host_device_open(int c, uint8_t addr, usb_device_handle_t *d)
{
    (void)c;
    *d = addr;
    return ESP_OK;
}
static int usb_host_get_device_descriptor(usb_device_handle_t d, const usb_device_desc_t **p)
{
    static const usb_device_desc_t hub = {USB_CLASS_HUB}, hid = {0};
    *p = d == 1 && devices > 1 ? &hub : &hid;
    return ESP_OK;
}
static void usb_host_device_close(int c, usb_device_handle_t d) { (void)c; (void)d; }
static int hid_host_device_get_params(struct device *d, hid_host_dev_params_t *p)
{
    if (d->closed) return ESP_ERR_NOT_FOUND;
    *p = d->params;
    return ESP_OK;
}
static int hid_host_device_open(struct device *d, const hid_host_device_config_t *cb)
{
    assert(!locked && !d->open && !d->closed);
    if (++d->opens <= d->miss_open) return -1;
    d->cb = *cb;
    d->open = true;
    return ESP_OK;
}
static int hid_host_device_start(struct device *d)
{
    assert(!locked && d->open && !d->closed && !d->started && !d->active);
    d->active = true;     // 1.2.1 先改狀態才提交首筆 IN
    if (++d->starts <= d->miss_start) return -1;
    d->started = true;
    return ESP_OK;
}
static int hid_host_device_stop(struct device *d)
{
    assert(!locked && d->active && d->open && !d->closed && !d->started);
    d->active = false;
    d->stops++;
    return ESP_OK;
}
static int hid_host_device_close(struct device *d)
{
    assert(!locked);
    if (d->fail_close) return -1;
    if (d->open) {
        d->open = d->started = false;
        d->cb.callback(d, HID_HOST_INTERFACE_EVENT_DISCONNECTED, d->cb.callback_arg);
    } else {
        assert(!d->closed);
        d->closed = true;
    }
    return ESP_OK;
}
static void vTaskDelay(uint32_t ms)
{
    assert(!locked && (ms == 20 || ms == 80));
    clock_ms += ms;
    if (detach) {
        assert(hid_host_device_close(detach) == ESP_OK);
        detach = NULL;
    }
}
static const uint8_t *hid_host_get_report_descriptor(struct device *d, size_t *len)
{
    assert(!locked && d->open && !d->closed);
    if (++d->reads <= d->miss_desc) {
        clock_ms += d->delay_ms;
        *len = 0;
        return NULL;
    }
    *len = d->size;
    return d->desc;
}
static int hid_class_request_set_protocol(struct device *d, int p) { (void)p; assert(d->open); return ESP_OK; }
static int hid_class_request_set_idle(struct device *d, int x, int y) { (void)x; (void)y; assert(d->open); return ESP_OK; }
static int hid_host_device_get_raw_input_report_data(struct device *d, uint8_t *data, size_t n, size_t *len)
{
    assert(d->started && d->len <= n);
    *len = d->len;
    memcpy(data, d->data, *len);
    return ESP_OK;
}
#include "open-ifaces.inc"

// 鍵盤、帶 Report ID 與 16 位位移的鼠標、含鍵盤與鼠標的複合介面、廠商介面。
static const char *key =
    "05010906a101050719e029e71500250195087501810295017508810395067508150026ff00050719002aff00810025019505"
    "75010508190129059102950175039103c0";
static const char *mouse =
    "05010902a10185010901a1000509190129051500250195057501810295017503810105010930093116018026ff7f75109502"
    "810609381581257f750895018106c0c0";
static const char *combo =
    "050c0901a101850319002a3c031500263c03950175108100c005010980a10185020501198129831500250195037501810295"
    "0175058101c005010906a101850105071500250119002977957875018102c005010902a10185060901a10005091901290315"
    "00250195057501810295017503810105010930093109381581257f750895038106c0c006ffff0901a10185050901150026ff"
    "00750895038102c0";
static const char *vendor =
    "0600ff0901a10185010902150026ff00750895088102c0";

static usb_watch_t watch;
static unsigned retries;
static void begin(int n)
{
    assert(!locked && !detach);
    memset(pool, 0, sizeof pool);
    memset(waits, 0, sizeof waits);
    memset(ifaces, 0, sizeof ifaces);
    acc_x = acc_y = acc_wheel = mouse_reports = last_connect = 0;
    hide_doubtful = room = false;
    watch = (usb_watch_t){0};
    retries = count = 0;
    devices = n;
    clock_ms = UINT32_MAX - 1200;        // 延遲重試跨過毫秒計數回繞
}
static size_t decode(uint8_t *buf, size_t cap, const char *hex)
{
    size_t n = strlen(hex) / 2;
    assert(n <= cap);
    for (size_t i = 0; i < n; i++) assert(sscanf(hex + 2 * i, "%2hhx", &buf[i]) == 1);
    return n;
}
static struct device *add(uint8_t addr, int iface, int proto, const char *desc)
{
    assert(count < sizeof pool / sizeof *pool);
    struct device *d = &pool[count++];
    d->params = (hid_host_dev_params_t){addr, iface, proto != 0, proto};
    d->size = decode(d->desc, sizeof d->desc, desc);
    on_connected(d);
    return d;
}
static void report(struct device *d, const char *hex)
{
    assert(d && d->started);
    d->len = decode(d->data, sizeof d->data, hex);
    d->cb.callback(d, HID_HOST_INTERFACE_EVENT_INPUT_REPORT, d->cb.callback_arg);
}
static void step(unsigned ms)
{
    for (unsigned t = 0; t < ms; t += 50) {
        clock_ms += 50;
        open_waiting(clock_ms);
        if (t % 250 == 200) {
            usb_seen_t s;
            look(&s);
            hide_doubtful = s.devices > s.ready || s.fails;
            retries += usb_watch(&watch, &s, clock_ms, &usb_diag);
        }
    }
}
static void test_pair(void)
{
    unsigned cases = 0;
    // 接收器主介面是鍵盤，附帶的鼠標才送資料。後插鍵盤打不開不能擠掉它。
    for (int boot = 0; boot < 2; boot++) for (int hot = 0; hot < 2; hot++)
    for (int reverse = 0; reverse < 2; reverse++) for (unsigned n = 0; n <= 4; n++)
    for (unsigned reads = 0; reads <= 2; reads++) for (unsigned starts = 0; starts <= 2; starts++) {
        begin(1);
        struct device *k = NULL, *m = NULL;
        for (int j = 0; j < 2; j++) {
            uint8_t address = ++devices;
            if (j == reverse) {
                add(address, 0, 1, key);
                m = add(address, 1, boot ? 2 : 0, mouse);
                m->miss_desc = reads;
                m->miss_start = starts;
            } else {
                k = add(address, 0, 1, key);
                k->miss_open = n;
            }
            if (!j && hot) step(5000);
        }
        step(5000);
        assert(m->started && m->opens == 1 && m->reads == reads + 1 && m->starts == starts + 1 && m->stops == starts);
        assert(k->started && k->opens == n + 1);
        report(k, "00001a0000000000");
        report(m, "01000500000000");
        kmlink_state_t s = {0};
        kminput_snapshot(&s);
        assert((s.flags & 3) == 3 && s.keys[0] == 26 && s.x == 5);
        assert(!close_iface(m->cb.callback_arg));    // 讓位前已送過資料
        report(k, "0000000000000000");
        step(30000);
        kminput_snapshot(&s);
        assert(!s.keys[0] && !retries);
        cases++;
    }
    printf("P4 HID 鍵鼠同接、先後插及開啟、讀描述符、首筆輸入重試通過 %u 組\n", cases);
}

static void test_composite(void)
{
    for (int boot = 0; boot < 2; boot++) for (int first = 0; first < 2; first++)
    for (int fallback = 0; fallback < 2; fallback++) {
        begin(3);
        struct device *a = add(2, 0, fallback ? 2 : 1, fallback ? vendor : combo);
        struct device *b = add(2, 1, boot ? 2 : 0, mouse);
        struct device *other = add(3, 0, 2, mouse);
        step(5000);
        report(a, fallback ? "010000" : "0601000001");  // 按鍵或滾輪不應搶走位移
        if (first) report(b, "01000500000001");
        report(a, fallback ? "000500" : "0600050000");
        if (!first) report(b, "01000500000001");
        assert(acc_x == 5 && acc_wheel == 1);
        report(other, "01000500000000");
        assert(acc_x == 10);
        if (!fallback) {
            report(a, "01000000040000000000000000000000");
            kmlink_state_t s = {0};
            kminput_snapshot(&s);
            assert(s.keys[0] == 26 && !s.buttons);
        }
    }
    // 另一個 USB 地址宣告了鼠標，不可擋住實際用的非 Boot 鼠標。
    begin(3);
    add(2, 0, 1, combo);
    add(3, 0, 1, key);
    struct device *m = add(3, 1, 0, mouse);
    step(5000);
    report(m, "01000500000000");
    assert(acc_x == 5);
}

static void test_mouse_keyboard(void)
{
    kmlink_state_t s = {0};
    usb_seen_t seen;
    // 同一份全鍵無衝描述符標為 Boot 鼠標。只在 Hub 後且收到實際按鍵時才算鍵盤。
    for (int hub = 0; hub <= 1; hub++) for (unsigned miss = 0; miss <= (hub ? 2 : 0); miss++) {
        begin(hub + 1);
        struct device *d = add(hub + 1, 0, 2, combo);
        d->miss_desc = miss;
        step(5000);
        assert(d->started && d->reads == miss + 1);
        report(d, "030100");
        report(d, "05010203");
        report(d, "0601050001");
        look(&seen);
        kminput_snapshot(&s);
        assert(!seen.kbd && seen.mouse && (s.flags & 3) == KMLINK_F_MOUSE);
        report(d, "01000000040000000000000000000000");
        report(d, "0100000000");      // 同一 ID 的短包不能當作鬆開
        report(d, "0600050000");
        look(&seen);
        kminput_snapshot(&s);
        assert(seen.kbd == hub && (s.flags & 3) == (hub ? 3 : 2));
        assert(s.keys[0] == (hub ? 26 : 0) && !s.mods && s.x == 10 && !s.buttons && s.wheel == 1);
        report(d, "01000000000000000000000000000000");
        kminput_snapshot(&s);
        assert(!s.keys[0] && !s.mods);
        report(d, "01000000040000000000000000000000");
        assert(hid_host_device_close(d) == ESP_OK);
        kminput_snapshot(&s);
        assert(!(s.flags & 3) && !s.keys[0] && !s.buttons);
    }
    for (int same = 0; same <= 1; same++) for (int first = 0; first <= 1; first++) {
        begin(same ? 2 : 3);
        struct device *m = add(2, 0, 2, combo);
        step(5000);
        if (first) report(m, "01000000040000000000000000000000");
        struct device *k = add(same ? 2 : 3, same ? 1 : 0, 1, key);
        step(5000);
        assert(k->started && m->started);
        report(k, same ? "00001a0000000000" : "0000040000000000");
        report(m, "01000000040000000000000000000000");
        kminput_snapshot(&s);
        assert(s.keys[0] == 26 && s.keys[1] == (same ? 0 : 4));
        report(k, "0000000000000000");
        kminput_snapshot(&s);
        assert(s.keys[0] == (same ? 0 : 26));
    }
    begin(2);
    struct device *d = add(2, 0, 2, mouse);
    step(5000);
    report(d, "01000500000000");
    report(d, "02000000040000000000000000000000");
    kminput_snapshot(&s);
    assert((s.flags & 3) == KMLINK_F_MOUSE && s.x == 5 && !s.keys[0] && !s.mods);
    // 指明 ID 0 或與鼠標相同時不能猜鍵盤，亦不接受沒有鍵盤欄位的普通鼠標。
    for (int id = 0; id <= 6; id += 6) {
        uint8_t desc[384];
        const size_t n = decode(desc, sizeof desc, combo);
        for (size_t i = 1; i < n; i++) if (desc[i - 1] == 0x85 && desc[i] == 1) desc[i] = id;
        hid_iface_t io;
        assert(!hid_iface_boot_mouse(&io, desc, n));
        hid_iface_hub_mouse_keys(&io, desc, n);
        assert(!io.kbd && !io.parsed);
    }
    // 鍵碼和修飾鍵各有 ID，後收到的那一份不能抹掉另一份。
    uint8_t desc[384];
    const size_t n = decode(desc, sizeof desc,
        "05010906a1018502050719e029e715002501750195088102850395067508150026ff0019002aff008100c0"
        "05010902a10185010901a1000501093009311581257f750895028106c0c0");
    hid_iface_t io;
    assert(!hid_iface_boot_mouse(&io, desc, n));
    hid_iface_hub_mouse_keys(&io, desc, n);
    assert(!io.kbd && io.parsed);
    hid_state_t state = {0};
    const uint8_t mods[] = {2,2}, w[7] = {3,26}, roll[7] = {3,1}, up[7] = {3};
    assert(!hid_iface_input(&io, mods, sizeof mods, &state));
    assert(!hid_iface_input(&io, w, sizeof w, &state));
    assert(!hid_iface_input(&io, roll, sizeof roll, &state));
    assert(state.mods == 2 && state.keys[0] == 26);
    assert(!hid_iface_input(&io, up, sizeof up, &state));
    assert(state.mods == 2 && !state.keys[0]);
    puts("P4 Hub 鼠標附帶全鍵無衝、獨立鍵盤、報告 ID 衝突、短包、直連與拔出通過");
}

static void test_limits(void)
{
    for (int stage = 0; stage < 2; stage++) {
        begin(3);
        struct device *k = add(2, 0, 1, key);
        struct device *m = add(3, 0, 0, mouse);
        if (stage) m->miss_start = 1;
        else m->miss_desc = 1;
        detach = m;
        step(5000);
        assert(!detach && m->closed && m->reads == 1 && m->starts == (unsigned)stage && !m->stops);
        report(k, "00001a0000000000");
        m = add(3, 0, 0, mouse);
        step(5000);
        report(m, "01000500000000");
        assert(acc_x == 5);
    }
    for (int n = 1; n <= 2; n++) {
        begin(n);
        struct device *m = add(n, 0, 0, mouse);
        m->miss_desc = 1;
        m->delay_ms = n == 2 ? 5000 : 0;
        step(5000);
        assert(m->reads == 1 && m->closed && !m->starts);   // 直連或逾時都不加讀
        begin(n);
        m = add(n, 0, 2, mouse);
        m->miss_open = 1000;
        step(60000);
        assert(m->opens == (n == 2 ? 5u : 3u));
    }
    begin(3);
    add(2, 0, 1, key);
    struct device *m = add(3, 0, 2, mouse);
    m->miss_start = 1000;
    m->fail_close = true;
    step(5000);
    kmlink_state_t s = {0};
    kminput_snapshot(&s);
    assert(m->starts == 3 && m->stops == 2 && (s.flags & 3) == KMLINK_F_KEYBOARD);
    m->fail_close = false;
    assert(hid_host_device_close(m) == ESP_OK && m->closed);
}
// 帶驅動的鍵盤只從第二個鍵盤介面送按鍵（全鍵無衝）
static void test_second_kbd(void)
{
    static const char *nkro = "05010906a1018501050719e029e7150025017501950881021900296f9570810" "2c0";
    kmlink_state_t s = {0};
    unsigned cases = 0;
    for (int hub = 0; hub < 2; hub++) for (int boot = 0; boot < 2; boot++) for (int extra = 0; extra < 3; extra++) for (int order = 0; order < 3; order++) {
        if (!hub && order) continue;
        begin(1 + hub + (hub && order < 2));
        const uint8_t at = 1 + hub;
        struct device *m = NULL;
        if (hub && order == 0) m = add(3, 0, 2, mouse);
        struct device *a = add(at, 0, 1, key);
        if (extra == 1) add(at, 2, 2, mouse);                // 鍵盤自帶的假鼠標
        if (extra == 2) add(at, 2, 0, vendor);
        struct device *b = add(at, 1, boot, nkro);
        if (hub && order == 1) m = add(3, 0, 2, mouse);
        step(6000);
        if (hub && order == 2) { devices++; m = add(3, 0, 2, mouse); step(6000); }
        assert(a->started && b->started);
        report(b, "01000000000400000000000000000000");     // 只從第二個介面按 W
        if (m) report(m, "01000500000000");
        kminput_snapshot(&s);
        assert(s.keys[0] == 26 && !s.keys[1] && !s.mods && s.x == (m ? 5 : 0));
        report(a, "00001a0000000000");                       // 兩個介面都送，只算一個
        kminput_snapshot(&s);
        assert(s.keys[0] == 26 && !s.keys[1]);
        report(b, "01000000000000000000000000000000");
        report(a, "0000000000000000");
        kminput_snapshot(&s);
        assert(!s.keys[0] && !retries);
        cases++;
    }
    // 第二個 Boot 鍵盤介面讀不到描述符，或沒有鍵盤欄位：不盲讀，免得把 Report ID 當成左 Ctrl
    for (int bad = 0; bad < 2; bad++) {
        begin(2);
        struct device *a = add(2, 0, 1, key), *b = add(2, 1, 1, bad ? vendor : nkro);
        if (!bad) b->miss_desc = 100;
        step(6000);
        assert(a->started && !b->started && b->closed);
        report(a, "00001a0000000000");
        kminput_snapshot(&s);
        assert(s.keys[0] == 26);
    }
    // 主介面先送過按鍵：不再多開
    begin(2);
    struct device *a = add(2, 0, 1, key), *b = add(2, 1, 0, nkro);
    step(1000);
    report(a, "00001a0000000000");
    step(5000);
    assert(!b->started);
    printf("P4 第二個鍵盤介面通過 %u 組（標準、非標準、先後插、重複鍵、不盲讀）\n", cases);
}

int main(void)
{
    test_pair();
    test_composite();
    test_mouse_keyboard();
    test_limits();
    test_second_kbd();
    puts("P4 HID 複合接收器、重複位移、重試中拔插、逾時、直連、重試上限及關閉失敗通過");
    return 0;
}
