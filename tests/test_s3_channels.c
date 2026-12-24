// 跑 S3-A 真正的 on_connected → open_waiting → 介面排序／描述符解析 → HCD 通道分配。
// 裝置、傳輸、任務切換和時間為模擬，不能驗證 DWC 的低速排程或 Hub 供電。
#include "s3_hcd_mocks.h"
#include "hid_iface.h"
#include "iface_order.h"
#include "kmlink.h"

// 原有壓力測試刻意讓 EP0 佔住通道。另跑正常的控制傳輸，驗證閒置後的回收。
static bool transfer_ep0;
#include "s3_ctrl.h"

static void test_alloc(void)
{
    unsigned cases = 0;
    assert(!s3_channels());
    for (int n = 0; n <= 8; n++) for (int queued = 0; queued <= n; queued++)
    for (int reserve = S3_RESERVE_NONE; reserve <= S3_RESERVE_PAIR; reserve++) for (int control = 0; control <= 1; control++)
    for (int mode = NORMAL; mode <= DEINIT; mode++) for (int failure = -1; failure < 6; failure++) {
        if (failure >= 0 && mode != NORMAL) continue;  // 對六次配置分別注入失敗，不同時切任務
        init_host();
        for (int i = 0; i < n; i++) occupy(i % 2 ? &ep1 : &ep0);
        for (int i = 0; i < queued; i++) {
            pipe_t *p = TAILQ_FIRST(&root.pipes_idle_tailq);
            TAILQ_REMOVE(&root.pipes_idle_tailq, p, tailq_entry);
            root.num_pipes_idle--;
            TAILQ_INSERT_TAIL(&root.pipes_active_tailq, p, tailq_entry);
            root.num_pipes_queued++;
        }
        assert(s3_channels() == (unsigned)n);
        s3_reserve_channels(reserve);
        fail_after = failure;
        inject = mode;
        unsigned used = n + (n < 8 && (mode == ALLOC_EP0 || mode == ALLOC_EP1));
        int expected = ESP_OK;
        if (failure >= 0) expected = ESP_ERR_NO_MEM;
        else if (mode == DISCONNECT || mode == DEINIT) expected = ESP_ERR_INVALID_STATE;
        else if (used == 8 || (!control && used + reserve >= 8)) expected = ESP_ERR_NOT_SUPPORTED;
        hcd_pipe_handle_t pipe = NULL;
        assert(alloc_pipe(control ? &ep0 : &ep1, &pipe) == expected);
        assert(s3_channels() == used + (expected == ESP_OK) && !inject);
        fail_after = -1;
        s3_reserve_channels(S3_RESERVE_NONE);
        if (expected == ESP_ERR_NOT_SUPPORTED && used < 8) occupy(&ep1);  // 同一任務仍可開主介面
        free_host();
        cases++;
    }
    printf("S3-A HCD 分配與回收通過 %u 組（忙碌通道、跨任務、斷線、配置失敗）\n", cases);
}

enum { HID_SUBCLASS_BOOT_INTERFACE = 1, HID_PROTOCOL_KEYBOARD = 1, HID_PROTOCOL_MOUSE = 2, HID_REPORT_PROTOCOL_BOOT = 0, HID_REPORT_PROTOCOL_REPORT = 1 };
typedef enum { HID_HOST_INTERFACE_EVENT_INPUT_REPORT, HID_HOST_INTERFACE_EVENT_TRANSFER_ERROR, HID_HOST_INTERFACE_EVENT_DISCONNECTED } hid_host_interface_event_t;
typedef struct { uint8_t addr, iface_num, sub_class, proto; } hid_host_dev_params_t;
typedef struct device *hid_host_device_handle_t;
typedef struct {
    void (*callback)(hid_host_device_handle_t, hid_host_interface_event_t, void *);
    void *callback_arg;
} hid_host_device_config_t;
struct device {
    char type;
    hid_host_dev_params_t params;
    hid_host_device_config_t cfg;
    hcd_pipe_handle_t pipe, ctrl;
    bool started, closed, dummy, active;
    unsigned bad_reads, bad_starts, opens, reads, starts, stops, delay_ms;
    bool fail_close;
};
typedef struct { int num_devices; } usb_host_lib_info_t;
static uint32_t clock_ms;
static int ready, lock;
static unsigned pending, failed;
unsigned s3_pending_ports(void) { return pending; }
unsigned s3_failed_ports(void) { return failed; }
static uint32_t now_ms(void) { return clock_ms; }
static int usb_host_lib_info(usb_host_lib_info_t *info) { info->num_devices = ready; return ESP_OK; }
static int usb_host_device_addr_list_fill(int n, uint8_t *a, int *out)
{
    assert(n >= ready && a);
    *out = ready;
    return ESP_OK;
}

static const uint8_t *hid_host_get_report_descriptor(struct device *d, size_t *len)
{
    static const uint8_t mouse[] = {
        5,1,9,2,0xa1,1,9,1,0xa1,0,5,9,0x19,1,0x29,3,0x15,0,0x25,1,0x95,3,0x75,1,0x81,2,
        0x95,1,0x75,5,0x81,1,5,1,9,0x30,9,0x31,0x15,0x81,0x25,0x7f,0x75,8,0x95,2,0x81,6,0xc0,0xc0,
    };
    static const uint8_t keyboard[] = {
        5,1,9,6,0xa1,1,5,7,0x19,0xe0,0x29,0xe7,0x15,0,0x25,1,0x95,8,0x75,1,0x81,2,0x95,1,0x75,8,0x81,3,
        0x95,6,0x75,8,0x15,0,0x26,0xff,0,5,7,0x19,0,0x2a,0xff,0,0x81,0,0x25,1,0x95,5,0x75,1,5,8,0x19,1,
        0x29,5,0x91,2,0x95,1,0x75,3,0x91,3,0xc0,
    };
    static const uint8_t vendor[] = {6,0,0xff,9,1,0xa1,1,0xc0};
    // Boot 鼠標。同一介面用 ID 1 傳修飾鍵與六鍵陣列、ID 6 傳鼠標。
    static const uint8_t combo[] = {
        5,1,9,6,0xa1,1,0x85,1,5,7,0x19,0xe0,0x29,0xe7,0x15,0,0x25,1,0x95,8,0x75,1,0x81,2,
        0x95,1,0x75,8,0x81,3,0x95,6,0x75,8,0x15,0,0x26,0xff,0,0x19,0,0x2a,0xff,0,0x81,0,0xc0,
        5,1,9,2,0xa1,1,0x85,6,9,1,0xa1,0,5,9,0x19,1,0x29,3,0x15,0,0x25,1,0x95,3,0x75,1,0x81,2,
        0x95,1,0x75,5,0x81,1,5,1,9,0x30,9,0x31,0x15,0x81,0x25,0x7f,0x75,8,0x95,2,0x81,6,0xc0,0xc0,
    };
    assert(!d->closed && d->pipe);
    if (++d->reads <= d->bad_reads) { clock_ms += d->delay_ms; *len = 0; return NULL; }
    if (transfer_ep0) ctrl_transfer(d->ctrl, true);
    if (d->type == 'C') { *len = sizeof combo; return combo; }
    if (d->type == 'M' || d->type == 'm') { *len = sizeof mouse; return mouse; }
    if (d->type == 'K' || d->type == 'k') { *len = sizeof keyboard; return keyboard; }
    *len = sizeof vendor;
    return vendor;
}
static int hid_class_request_set_idle(struct device *d, int a, int b)
{
    (void)a; (void)b;
    assert(d->pipe);
    if (transfer_ep0) ctrl_transfer(d->ctrl, false);
    return ESP_OK;
}
static int hid_class_request_set_protocol(struct device *d, int p)
{
    (void)p;
    assert(d->pipe);
    if (transfer_ep0) ctrl_transfer(d->ctrl, false);
    return ESP_OK;
}
static int hid_host_device_get_params(struct device *d, hid_host_dev_params_t *p)
{
    if (d->closed) return ESP_ERR_INVALID_STATE;
    *p = d->params;
    return ESP_OK;
}
static struct device *reject;
static unsigned rejected, reject_for = UINT32_MAX;
static int hid_host_device_open(struct device *d, const hid_host_device_config_t *cfg)
{
    assert(!d->closed && !d->started);
    d->opens++;
    if (d == reject && rejected < reject_for) { rejected++; return ESP_ERR_NOT_SUPPORTED; }
    hcd_pipe_config_t input = ep1;
    input.dev_addr = d->params.addr;
    int err = alloc_pipe(&input, &d->pipe);
    if (!err) d->cfg = *cfg;
    return err;
}
static int hid_host_device_start(struct device *d)
{
    assert(!d->closed && d->pipe && !d->active);
    d->active = true;  // 1.2.1：送出失敗仍是 ACTIVE，必須先停
    if (++d->starts <= d->bad_starts) return ESP_ERR_INVALID_STATE;
    d->started = true;
    return ESP_OK;
}
enum { ESP_ERR_NOT_FOUND = 100, ESP_ERR_NOT_FINISHED };
static int hid_host_device_stop(struct device *d)
{
    assert(!d->closed && d->pipe && d->active && !d->started);
    d->active = false;
    d->stops++;
    return ESP_OK;
}
static int hid_host_device_close(struct device *d)
{
    if (d->closed) { assert(!d->pipe); return ESP_OK; }   // DISCONNECTED 回呼中的第二次 close
    if (d->fail_close) return ESP_ERR_INVALID_STATE;
    assert(d->pipe && hcd_pipe_free(d->pipe) == ESP_OK);
    d->closed = true;
    d->started = false;
    d->pipe = NULL;
    d->cfg.callback(d, HID_HOST_INTERFACE_EVENT_DISCONNECTED, d->cfg.callback_arg);
    return ESP_OK;
}
static int hid_host_device_get_raw_input_report_data(struct device *d, uint8_t *data, size_t n, size_t *len)
{
    assert(d->pipe && d->started && !d->dummy && n >= 8);
    if (d->type == 'K' || d->type == 'k') {
        memcpy(data, (uint8_t[]){0,0,26,0,0,0,0,0}, 8);
        *len = 8;
    } else {
        assert(d->type == 'M' || d->type == 'm');
        memcpy(data, (uint8_t[]){0,1,2}, 3);
        *len = 3;
    }
    return ESP_OK;
}
static struct device *detach_during_delay;
#define pdMS_TO_TICKS(ms) (ms)
static void vTaskDelay(unsigned ms)
{
    assert(!lock && !hcd_lock && (ms == 20 || ms == 80));
    clock_ms += ms;
    if (detach_during_delay) {
        assert(hid_host_device_close(detach_during_delay) == ESP_OK);
        detach_during_delay = NULL;
    }
}
#define xTaskNotifyGive(t) ((void)0)
#define portENTER_CRITICAL esp_os_enter_critical
#define portEXIT_CRITICAL esp_os_exit_critical
#include "open-ifaces.inc"

enum { KEYBOARD, MOUSE, DEVICES, PORTS = 4 };
static struct device hid[PORTS][6];
static hcd_pipe_handle_t control[PORTS];
static size_t lengths[PORTS];
static void plug(int dev, const char *ids)
{
    static unsigned generation;
    uint8_t addr = 3 + generation++ % 125; // 模擬驅動重用 handle 位址，USB 位址則輪換
    assert(alloc_pipe(&ep0, &control[dev]) == ESP_OK);
    if (transfer_ep0) configure_ctrl(control[dev], addr);
    ready++;
    size_t n = 0;
    for (const char *id = ids; *id; id++) {
        assert(n < sizeof hid[dev] / sizeof *hid[dev]);
        struct device *d = &hid[dev][n];
        bool kbd = *id == 'K' || *id == 'z';
        bool mouse = *id == 'M' || *id == 'C' || *id == 'u';  // C 鍵鼠共用，u 只有廠商欄位
        *d = (struct device){.ctrl = control[dev], .type = *id, .params = {addr, n, kbd || mouse, kbd ? 1 : mouse ? 2 : 0}, .dummy = id[1] == 'f'};
        if (d->dummy) id++;
        on_connected(d);
        n++;
    }
    lengths[dev] = n;
}
static void unplug(int dev)
{
    for (size_t i = 0; i < lengths[dev]; i++) {
        struct device *d = &hid[dev][i];
        if (d->pipe) assert(hid_host_device_close(d) == ESP_OK);
        d->closed = true;
    }
    assert(hcd_pipe_free(control[dev]) == ESP_OK);
    control[dev] = NULL;
    ready--;
}
static void send_report(int dev, bool mouse)
{
    for (size_t i = 0; i < lengths[dev]; i++) {
        struct device *d = &hid[dev][i];
        if (d->dummy || !d->started) continue;
        iface_t *f = d->cfg.callback_arg;
        if (mouse ? !f->mouse : !f->kbd) continue;
        uint16_t x = acc_x, y = acc_y;
        d->cfg.callback(d, HID_HOST_INTERFACE_EVENT_INPUT_REPORT, f);
        if (!mouse) assert(f->seen_kbd && f->keys[0] == 26);
        else assert(f->seen_mouse && acc_x == (uint16_t)(x + 1) && acc_y == (uint16_t)(y + 2));
        return;
    }
    assert(!"找不到能收報告的真鍵鼠介面");
}
static void send_input(int dev) { send_report(dev, dev == MOUSE); }
static void step(unsigned ms)
{
    for (; ms >= 50; ms -= 50) {
        clock_ms += 50;
        open_waiting(clock_ms);
        assert(!lock && !hcd_lock && hal.channels.num_allocated == s3_channels() && !s3_aux_task);
    }
}
static void begin(int hubs)
{
    init_host();
    room = false;
    clock_ms = UINT32_MAX - 2100;
    ready = hubs;
    memset(waits, 0, sizeof waits);
    memset(ifaces, 0, sizeof ifaces);
    memset(hid, 0, sizeof hid);
    for (int i = 0; i < hubs; i++) {
        hcd_pipe_handle_t h = NULL;
        hcd_pipe_config_t hub = ep0;
        hub.dev_speed = USB_SPEED_FULL;
        assert(hcd_pipe_alloc((hcd_port_handle_t)&root, &hub, &h) == ESP_OK);
        if (transfer_ep0) configure_ctrl(h, i + 1);
        hub.ep_desc = &desc;
        hub.dev_addr = i + 1;
        occupy(&hub);
    }
}
static void finish(int hubs)
{
    unplug(KEYBOARD);
    unplug(MOUSE);
    assert(ready == hubs && s3_channels() == (unsigned)hubs * (transfer_ep0 ? 1 : 2));
    free_host();
}

// 兩個設備的第一個介面同類，接收器的第二個才會送輸入。先用接收器，不能靠另一件的按鍵救回。
static void test_receiver(void)
{
    const char *receivers[][2] = {
        {"MfK", "KfM"}, {"Mfk", "Kfm"}, {"MfxK", "KfxM"}, {"Mfxk", "Kfxm"},
        {"xMfK", "xKfM"}, {"xMfk", "xKfm"}, {"zMfK", "zKfM"}, {"zMfk", "zKfm"},
    };
    const char *separate[][2] = {{"K","M"}, {"k","m"}, {"xK","xM"}, {"zK","zM"}, {"xk","xm"}, {"Kx","Mx"}};
    unsigned cases = 0;
    for (int rx = KEYBOARD; rx < DEVICES; rx++) for (int first = KEYBOARD; first < DEVICES; first++)
    for (size_t i = 0; i < sizeof receivers / sizeof *receivers; i++)
    for (size_t j = 0; j < sizeof separate / sizeof *separate; j++)
    for (int later = 0; later < 3; later++) {
        const char *ids[DEVICES];
        ids[rx] = receivers[i][rx];
        ids[!rx] = separate[j][!rx];
        begin(1);
        plug(first, ids[first]);
        if (later) {
            step(5000);
            if (later == 1) send_input(first);
            assert(s3_channels() <= 6);
        }
        plug(!first, ids[!first]);
        step(5000);
        assert(s3_channels() <= 7);
        send_input(rx);
        send_input(!rx);
        // 兩件都用過，第三件仍拿得到 EP0，不得為它關掉已送過資料的接收器。
        hcd_pipe_handle_t next = NULL;
        pending = 1;
        assert(alloc_pipe(&ep0, &next) == ESP_OK);
        step(150);
        send_input(rx);
        send_input(!rx);
        assert(hcd_pipe_free(next) == ESP_OK);
        pending = 0;
        unplug(rx);
        step(100);
        send_input(!rx);
        plug(rx, ids[rx]);
        step(5000);
        send_input(rx);
        send_input(!rx);
        finish(1);
        cases++;
    }
    printf("S3-A 同類主介面與無線接收器通過 %u 組（接收器先用、第三件 EP0、拔插）\n", cases);
}

static void test_reserve(void)
{
    // 選好介面後，配置前有另一口開始或失敗。最後分配點也必須擋住借用，不擋 EP0。
    for (int error = 0; error < 2; error++) {
        begin(1);
        for (int i = 0; i < 4; i++) occupy(&ep1);
        s3_reserve_channels(S3_RESERVE_EP0);
        failed = error;
        pending = !error;
        hcd_pipe_handle_t h = NULL;
        assert(alloc_pipe(&ep1, &h) == ESP_ERR_NOT_SUPPORTED);
        assert(alloc_pipe(&ep0, &h) == ESP_OK && s3_channels() == 7);
        s3_reserve_channels(S3_RESERVE_NONE);
        pending = failed = 0;
        free_host();

        // 同樣情況走完整等待流程，連 WAIT_MAX 過期也不能搶；故障解除後不須重插。
        begin(1);
        plug(KEYBOARD, "K");
        plug(MOUSE, "KfM");
        failed = error;
        pending = !error;
        step(5000);
        assert(s3_channels() == 6 && !hid[MOUSE][1].started);
        pending = failed = 0;
        step(100);
        send_input(MOUSE);
        send_input(KEYBOARD);
        finish(1);
    }

    // 另一口暫時有事件（還在辨識、識別失敗，或短暫佔用 EP0），沒有新主介面需要通道。
    // 即使使用者尚未移動鼠標，唯一的鼠標介面也不該被永久關掉。
    for (int mode = 0; mode < 4; mode++) {
        begin(1);
        plug(KEYBOARD, "K");
        plug(MOUSE, "KfM");
        step(5000);
        assert(s3_channels() == 7 && hid[MOUSE][1].started);
        hcd_pipe_handle_t next = NULL;
        if (mode & 1) assert(alloc_pipe(&ep0, &next) == ESP_OK);
        failed = (mode & 2) != 0;
        pending = !failed;
        step(500);
        pending = failed = 0;
        if (next) assert(hcd_pipe_free(next) == ESP_OK);
        step(100);
        send_input(MOUSE);
        send_input(KEYBOARD);
        finish(1);
    }

    // 第三件真鼠標已通過枚舉，開主介面確實沒有空位。可以歸還尚未用過的
    // 附帶介面，已收過位移的則必須保留。拿不到主介面也不應干擾現有的鍵鼠。
    for (int seen = 0; seen < 2; seen++) {
        begin(1);
        plug(KEYBOARD, "K");
        plug(MOUSE, "KfM");
        step(5000);
        if (seen) send_input(MOUSE);
        hcd_pipe_handle_t next = NULL;
        struct device third = {.type = 'M', .params = {2, 0, HID_SUBCLASS_BOOT_INTERFACE, HID_PROTOCOL_MOUSE}};
        assert(alloc_pipe(&ep0, &next) == ESP_OK);
        ready++;
        on_connected(&third);
        step(5000);
        assert(s3_channels() == 8 && third.started == !seen);
        assert(hid[MOUSE][1].started == !!seen);
        send_input(KEYBOARD);
        if (seen) send_input(MOUSE);
        else {
            third.cfg.callback(&third, HID_HOST_INTERFACE_EVENT_INPUT_REPORT, third.cfg.callback_arg);
            assert(((iface_t *)third.cfg.callback_arg)->seen_mouse);
            assert(hid_host_device_close(&third) == ESP_OK);
        }
        third.closed = true;
        assert(hcd_pipe_free(next) == ESP_OK);
        ready--;
        finish(1);
    }

    // 只有一件設備時，即使它有兩個 Boot，也要留兩條給下一件。
    begin(2);
    plug(MOUSE, "KfM");
    step(5000);
    assert(s3_channels() == 6 && !hid[MOUSE][1].started);
    plug(KEYBOARD, "K");
    step(5000);
    send_input(KEYBOARD);
    step(100);
    send_input(MOUSE);
    finish(2);

    // 驅動一直拒絕附帶介面時，要有重試上限。拔掉再插回可重試。
    begin(1);
    plug(KEYBOARD, "K");
    step(5000);
    send_input(KEYBOARD);
    plug(MOUSE, "KfM");
    reject = &hid[MOUSE][1];
    step(700);
    assert(rejected == OPEN_TRIES && hid[MOUSE][0].started && s3_channels() == 6);
    step(50);
    assert(rejected == OPEN_TRIES + 1);
    step(950);
    assert(rejected == OPEN_TRIES + 1);
    step(30000);
    assert(rejected == HUB_OPEN_TRIES && hid[MOUSE][0].started && s3_channels() == 6);
    send_input(KEYBOARD);
    unplug(MOUSE);
    reject = NULL;
    plug(MOUSE, "KfM");
    step(5000);
    send_input(MOUSE);
    send_input(KEYBOARD);
    finish(1);

    // 第二把鍵盤的廠商介面須先看描述符，不能為了試用它而撤掉同一把鍵盤的主介面。
    begin(1);
    plug(KEYBOARD, "K");
    step(5000);
    send_input(KEYBOARD);
    plug(MOUSE, "Kx");
    step(5000);
    assert(hid[MOUSE][0].started && hid[MOUSE][1].closed && s3_channels() == 6);
    finish(1);
}

// 兩邊都可能掛一個不送資料的 Boot，接收器也可能在廠商介面後才有真正的滑鼠。
// 完成控制傳輸後先動鼠標，不能依賴使用者先按另一把鍵盤來釋放通道。
static void test_shared(void)
{
    const char *ks[] = {"K","KMf","KMfx","k","KxMf","zK","zKMf","xk","Kx","xxk",
                        "MfK","Mfk","MfxK","Mfxk","xMfK","xMfk","zMfK","zMfk"};
    const char *ms[] = {"M","MKf","MKfx","KfM","Kfm","KfxM","Kfxm","zKfM","zKfm","xKfM","xKfm","m","xM","xm",
                        "MxKf","zMKf","xxm","KfMx","Kfmx","zKfxM","zKfxm","xKfxm"};
    const char *same[][9] = {
        {"K","Kx","KMf","KxMf","zK","k","kx","xk","zKMf"},
        {"M","Mx","MKf","MxKf","zM","m","mx","xm","zMKf"},
    };
    unsigned mixed = 0, duplicate = 0;
    transfer_ep0 = true;
    for (int hubs = 1; hubs <= 2; hubs++) for (int later = 0; later < 3; later++) {
        for (size_t i = 0; i < sizeof ks / sizeof *ks; i++)
        for (size_t j = 0; j < sizeof ms / sizeof *ms; j++)
        for (int first = 0; first < DEVICES; first++) {
            const char *types[] = {ks[i], ms[j]};
            begin(hubs);
            plug(first, types[first]);
            if (later) step(5000);
            if (later == 1) send_input(first);
            pending = 1; step(100);
            plug(!first, types[!first]);
            pending = 0; step(5000);
            send_input(MOUSE);
            send_input(KEYBOARD);
            step(3000);
            send_input(MOUSE);
            assert(s3_channels() <= 6);
            finish(hubs);
            mixed++;
        }
        // 兩把鍵盤或兩隻鼠標。雙層 Hub 上讀取額外的廠商描述符，不可關閉另一件的主介面。
        for (int m = 0; m < 2; m++) for (int i = 0; i < 9; i++) for (int j = 0; j < 9; j++)
        for (int used = 0; used < 2; used++) {
            begin(hubs);
            plug(0, same[m][i]);
            if (later) step(5000);
            if (later == 1) send_report(0, m);
            pending = 1; step(100);
            plug(1, same[m][j]);
            pending = 0; step(5000);
            send_report(used, m);
            step(3000);
            send_report(!used, m);
            send_report(used, m);
            assert(s3_channels() <= 6);
            finish(hubs);
            duplicate++;
        }
    }
    // 六個常駐端點、兩筆臨時控制請求。即使另一口有事件也不能撤掉未送過資料的鼠標。
    begin(2);
    plug(KEYBOARD, "KMf");
    plug(MOUSE, "KfM");
    step(5000);
    assert(s3_channels() == 6);
    uint8_t a[8] = {0}, b[8] = {0};
    urb_t u = {.transfer = {.data_buffer = a, .data_buffer_size = 8, .num_bytes = 8}};
    urb_t v = {.transfer = {.data_buffer = b, .data_buffer_size = 8, .num_bytes = 8}};
    assert(hcd_urb_enqueue(control[0], &u) == ESP_OK && hcd_urb_enqueue(control[1], &v) == ESP_OK);
    pending = 1;
    step(500);
    assert(s3_channels() == 8);
    send_input(MOUSE);
    send_input(KEYBOARD);
    complete_ctrl(control[1], false);
    assert(hcd_urb_dequeue(control[1]) == &v && s3_channels() == 7);
    complete_ctrl(control[0], false);
    assert(hcd_urb_dequeue(control[0]) == &u && s3_channels() == 6);
    pending = 0;
    finish(2);
    transfer_ep0 = false;
    printf("S3-A 閒置 EP0 回收通過鍵鼠 %u 組、同類裝置 %u 組與滿載時的持續輸入\n", mixed, duplicate);
}

// 四個裝置佔超過八條邏輯 pipe。冷啟動、逐件後插和反覆換口都要保留其餘三件。
static void check_connected(unsigned present, unsigned busy)
{
    uint32_t used = 0;
    for (int i = 0; i < PORTS; i++) if (present & (1u << i)) {
        send_report(i, i & 1);
        for (size_t j = 0; j < lengths[i]; j++) if (hid[i][j].started) {
            uint32_t slots = poll_slots(hid[i][j].pipe);
            assert(slots && !(slots & used));
            used |= slots;
        }
    }
    s3_channel_load_t load = s3_channel_load();
    assert(load.busy == busy && !load.waiting && load.used == load.fixed + busy && load.fixed <= 7);
}

static void test_four_devices(void)
{
    static const char *const layouts[][PORTS] = {
        {"K", "M", "k", "m"}, {"KMf", "MKf", "k", "m"}, {"zK", "xM", "Kx", "Mx"},
    };
    unsigned count = 0;
    transfer_ep0 = true;
    for (int hubs = 1; hubs <= 2; hubs++) for (int hot = 0; hot < 2; hot++)
    for (size_t kind = 0; kind < sizeof layouts / sizeof *layouts; kind++)
    for (int a = 0; a < PORTS; a++) for (int b = 0; b < PORTS; b++) for (int c = 0; c < PORTS; c++) {
        if (a == b || a == c || b == c) continue;
        const int order[PORTS] = {a, b, c, 6 - a - b - c};
        unsigned present = 0;
        begin(hubs);
        for (int pos = 0; pos < PORTS; pos++) {
            const int i = order[pos];
            plug(i, layouts[kind][i]);
            present |= 1u << i;
            if (hot) {
                step(5000);
                check_connected(present, 0);
            }
        }
        step(5000);
        check_connected(present, 0);
        for (int pos = 0; pos < PORTS; pos++) {
            const int i = order[pos];
            unplug(i);
            pending = 1;
            step(250);
            const unsigned others = present & ~(1u << i);
            check_connected(others, 0);
            plug(i, layouts[kind][i]);
            uint8_t setup[8] = {0};
            urb_t req = {.transfer = {.data_buffer = setup, .data_buffer_size = 8, .num_bytes = 8}};
            assert(hcd_urb_enqueue(control[i], &req) == ESP_OK);
            check_connected(others, 1);
            complete_ctrl(control[i], false);
            assert(hcd_urb_dequeue(control[i]) == &req);
            pending = 0;
            step(5000);
            check_connected(present, 0);
        }
        unplug(2);
        unplug(3);
        finish(hubs);
        count++;
    }
    transfer_ep0 = false;
    printf("S3-A 四件裝置通過 %u 組、輪流拔插 %u 次\n", count, count * PORTS);
}

// 帶驅動的鍵盤只從第二個鍵盤介面送按鍵（全鍵無衝）。跑真正的開啟流程，鼠標在任何次序都不能受影響。
static void test_second_kbd(void)
{
    static const char *const ks[] = {"KfK", "Kfk", "Kfxk", "KfMfk", "KfMfK", "KfkMf", "Kfzk", "KfzK",
                                     "KKf", "Kkf", "Kkfx", "KMfkf", "KkfMf"};      // 第二個從不送資料的，鍵鼠也不能受影響
    static const char *const ms[] = {"M", "m", "MKf", "Mx", "KfM", "Kfm"};
    unsigned cases = 0;
    transfer_ep0 = true;
    for (int hubs = 1; hubs <= 2; hubs++)
    for (size_t i = 0; i < sizeof ks / sizeof *ks; i++) for (size_t j = 0; j < sizeof ms / sizeof *ms; j++)
    for (int first = 0; first < DEVICES; first++) for (int later = 0; later < 2; later++) {
        // 兩層 Hub、鍵盤帶假鼠標、另一件又帶假鍵盤：通道不夠，和以前一樣不保證兩件都能用
        if (hubs == 2 && strstr(ks[i], "Mf") && strstr(ms[j], "Kf")) continue;
        const char *types[] = {ks[i], ms[j]};
        begin(hubs);
        plug(first, types[first]);
        if (later) step(5000);
        plug(!first, types[!first]);
        step(6000);
        send_input(MOUSE);
        send_input(KEYBOARD);
        assert(s3_channels() <= 7);
        for (size_t k = 0; k < lengths[KEYBOARD]; k++)
            if (hid[KEYBOARD][k].type == 'z') assert(!hid[KEYBOARD][k].started);      // 沒有鍵盤欄位的不盲讀
        step(3000);
        // 第三件真鼠標仍能插進來，已用過的鍵鼠不斷
        plug(2, "M");
        step(6000);
        send_report(2, true);
        send_input(MOUSE);
        send_input(KEYBOARD);
        unplug(2);
        finish(hubs);
        cases++;
    }
    // 兩個介面都送同一個鍵只算一個；一個放開、另一個還按著時仍是按住
    begin(1);
    plug(KEYBOARD, "KK");
    plug(MOUSE, "M");
    step(6000);
    struct device *k = hid[KEYBOARD];
    assert(k[0].started && k[1].started);
    iface_t *a = k[0].cfg.callback_arg, *b = k[1].cfg.callback_arg;
    kmlink_state_t s;
    on_input(a, (uint8_t[]){0,0,26,4,0,0,0,0}, 8);
    on_input(b, (uint8_t[]){0,0,26,7,0,0,0,0}, 8);
    snapshot(&s);
    assert(s.keys[0] == 26 && s.keys[1] == 4 && s.keys[2] == 7 && !s.keys[3]);
    on_input(a, (uint8_t[]){0,0,0,0,0,0,0,0}, 8);
    snapshot(&s);
    assert(s.keys[0] == 26 && s.keys[1] == 7 && !s.keys[2]);
    on_input(b, (uint8_t[]){0,0,0,0,0,0,0,0}, 8);
    snapshot(&s);
    assert(!s.keys[0]);
    finish(1);
    // 主介面先送過按鍵：維持原樣，不多佔通道
    begin(1);
    plug(KEYBOARD, "KK");
    step(1000);
    send_input(KEYBOARD);
    step(5000);
    assert(!hid[KEYBOARD][1].started);
    plug(MOUSE, "M");
    step(5000);
    send_input(MOUSE);
    finish(1);
    transfer_ep0 = false;
    printf("S3-A 第二個鍵盤介面通過 %u 組（先後插、一兩層 Hub、第三件、重複鍵）\n", cases);
}

static void test_second_mouse(void)
{
    transfer_ep0 = true;
    for (int boot = 0; boot < 2; boot++) for (int first = 0; first < 2; first++) {
        begin(1);
        plug(KEYBOARD, "K");
        plug(MOUSE, boot ? "uM" : "um");
        step(5000);
        struct device *m = hid[MOUSE];
        assert(m[0].started && m[1].started);
        iface_t *a = m[first].cfg.callback_arg, *b = m[!first].cfg.callback_arg;
        // 先收到另一個介面的按鍵，不能擋住第一筆位移；重送相同位移也不加倍。
        uint16_t x = acc_x, y = acc_y;
        on_input(b, (uint8_t[]){1,0,0}, 3);
        on_input(a, (uint8_t[]){0,5,2}, 3);
        on_input(b, (uint8_t[]){0,5,2}, 3);
        assert(acc_x == (uint16_t)(x+5) && acc_y == (uint16_t)(y+2) && !b->buttons);
        // 另一個獨立 USB 地址的輸入照常累加。
        plug(2, "M");
        step(5000);
        send_report(2, true);
        send_input(KEYBOARD);
        unplug(2);
        finish(1);
    }
    // 首筆 IN 一直失敗、關閉也失敗。槽位須留給原回呼，但不可再宣稱有鍵鼠。
    begin(1);
    plug(KEYBOARD, "K");
    plug(MOUSE, "M");
    struct device *m = &hid[MOUSE][0];
    m->bad_starts = 10;
    m->fail_close = true;
    step(5000);
    iface_t *f = m->cfg.callback_arg;
    assert(m->starts == 3 && m->stops == 2 && f->handle == m && !f->started && !f->kbd && !f->mouse);
    send_input(KEYBOARD);
    m->fail_close = false;
    finish(1);
    // 慢速失敗不重用逾時的控制傳輸。直連時也不套用 Hub 重試。
    for (int hubs = 0; hubs < 2; hubs++) {
        begin(hubs);
        plug(MOUSE, "m");
        m = &hid[MOUSE][0];
        m->bad_reads = 1;
        m->delay_ms = hubs ? 5000 : 0;
        step(5000);
        assert(m->reads == 1 && m->closed && !m->starts);
        unplug(MOUSE);
        free_host();
    }
    transfer_ep0 = false;
    puts("S3-A 同接收器分開送鍵、重複位移、獨立設備、關閉失敗、逾時及直連對照通過");
}

static void test_first_input(void)
{
    unsigned count = 0;
    // 無線滑鼠的主介面是沒在用的鍵盤。後接的鍵盤失敗時不能將它的鼠標關掉。
    for (int hubs = 1; hubs <= 2; hubs++) for (int boot = 0; boot < 2; boot++)
    for (unsigned n = 0; n <= 4; n++) for (unsigned reads = 0; reads <= 2; reads++)
    for (unsigned starts = 0; starts <= 2; starts++) {
        transfer_ep0 = true;
        begin(hubs);
        plug(MOUSE, boot ? "KfM" : "Kfm");
        struct device *m = &hid[MOUSE][1];
        m->bad_reads = reads;
        m->bad_starts = starts;
        step(5000);
        assert(m->started && m->reads == reads + 1 && m->starts == starts + 1 && m->stops == starts);
        plug(KEYBOARD, "K");
        rejected = 0;
        reject = &hid[KEYBOARD][0];
        reject_for = n;
        step(5000);
        assert(reject->opens == n + 1 && m->opens == 1 && m->started && !m->closed);
        send_input(KEYBOARD);
        send_input(MOUSE);
        finish(hubs);
        count++;
    }
    reject = NULL;
    rejected = 0;
    reject_for = UINT32_MAX;
    for (int stage = 0; stage < 2; stage++) {
        begin(1);
        plug(KEYBOARD, "K");
        plug(MOUSE, "m");
        struct device *m = &hid[MOUSE][0];
        if (stage) m->bad_starts = 1;
        else m->bad_reads = 1;
        detach_during_delay = m;
        step(5000);
        assert(m->closed && !detach_during_delay && m->reads == 1 && m->starts == (unsigned)stage && m->stops == 0);
        send_input(KEYBOARD);
        unplug(MOUSE);
        plug(MOUSE, "m");
        step(5000);
        send_input(MOUSE);
        finish(1);
    }
    transfer_ep0 = false;
    printf("S3-A HID 首次開啟、讀描述符及啟動通過 %u 組，另測重試中拔出與重插\n", count);
}

static void test_mouse_keyboard(void)
{
    const uint8_t down[9] = {1,2,0,26}, up[9] = {1}, move[] = {6,1,5,2};
    kmlink_state_t s = {0};
    for (int hubs = 0; hubs <= 2; hubs++) for (unsigned miss = 0; miss <= (hubs ? 2 : 0); miss++) {
        begin(hubs);
        plug(MOUSE, "C");
        hid[MOUSE][0].bad_reads = miss;
        step(5000);
        iface_t *f = hid[MOUSE][0].cfg.callback_arg;
        assert(f && f->started && f->mouse && !f->kbd);
        const uint16_t x = acc_x;
        on_input(f, move, sizeof move);
        snapshot(&s);
        assert((s.flags & 3) == KMLINK_F_MOUSE && s.x == (uint16_t)(x+5) && s.buttons == 1);
        on_input(f, down, sizeof down);
        for (unsigned n = 0; n < sizeof up; n++) on_input(f, up, n);
        on_input(f, move, sizeof move);
        hide_doubtful = true;
        snapshot(&s);
        hide_doubtful = false;
        assert(s.mods == (hubs ? 2 : 0) && s.keys[0] == (hubs ? 26 : 0));
        assert((s.flags & 3) == (hubs ? 3 : 2) && s.x == (uint16_t)(x+10));
        on_input(f, up, sizeof up);
        snapshot(&s);
        assert(!s.mods && !s.keys[0]);
        on_input(f, down, sizeof down);
        unplug(MOUSE);
        snapshot(&s);
        assert(!(s.flags & 3) && !s.mods && !s.keys[0] && !s.buttons);
        free_host();
    }
    // 同址獨立鍵盤不能被附帶欄位擋掉，重複按鍵不能佔兩格。放開只由獨立介面送。
    for (int first = 0; first <= 1; first++) for (int k = 0; k <= 1; k++) {
        begin(1);
        plug(MOUSE, k ? "CK" : "KC");
        step(5000);
        iface_t *key = hid[MOUSE][k].cfg.callback_arg, *m = hid[MOUSE][!k].cfg.callback_arg;
        assert(key && key->started && m && m->started);
        if (first) on_input(m, down, sizeof down);
        // 有的鍵盤在第一個按鍵放開後，W 還留在第六格。
        const uint8_t sparse[8] = {0,0,0,0,0,0,0,26};
        on_input(key, sparse, sizeof sparse);
        on_input(m, down, sizeof down);
        snapshot(&s);
        assert(s.keys[0] == 26 && !s.keys[1] && !s.mods);
        on_input(key, up + 1, 8);
        snapshot(&s);
        assert(!s.keys[0] && !s.mods);
        unplug(MOUSE);
        free_host();
    }
    puts("S3-A Hub 鼠標介面附帶六鍵、修飾鍵、短包、直連、重報及拔出通過");
}

int main(void)
{
    test_mouse_keyboard();
    test_first_input();
    test_second_kbd();
    test_second_mouse();
    test_alloc();
    test_ctrl();
    test_ls();
    test_phase_edges();
    test_free_wakes();
    test_shared();
    test_four_devices();
    test_receiver();
    test_reserve();
    // K、M 為 Boot，k、m 為非 Boot，f 表示前一個介面不送資料。
    // x 是廠商介面，z 則標稱 Boot 鍵盤，實際描述符只有廠商欄位。
    const char *keyboards[] = {"K","KMf","KMfx","KxMf","xK","zK","Kx","k","xk","kxx","xxk","zKMf","zKxMf","zzK","zxKMf"};
    const char *mice[] = {"M","MKf","MKfx","MxKf","xM","Mx","m","xm","mxx","xxm","zMKf","zzM"};
    int pairs = 0, replugs = 0;
    for (int hubs = 1; hubs <= 2; hubs++) for (int first = KEYBOARD; first < DEVICES; first++)
    for (size_t i = 0; i < sizeof keyboards / sizeof *keyboards; i++)
    for (size_t j = 0; j < sizeof mice / sizeof *mice; j++) {
        const char *types[] = {keyboards[i], mice[j]};
        // 同時接上、先用第一件、先插第一件但不動。分別驗證後插鍵盤及後插鼠標。
        for (int later = 0; later <= 2; later++) {
            begin(hubs);
            plug(first, types[first]);
            if (later) {
                step(5000);
                if (later == 1) send_input(first);
                assert(s3_channels() <= 6);
            }
            pending = 1;
            step(100);
            plug(!first, types[!first]);
            pending = 0;
            step(5000);
            send_input(KEYBOARD);
            send_input(MOUSE);
            finish(hubs);
            pairs++;
        }
        for (int dev = KEYBOARD; dev < DEVICES; dev++) {
            begin(hubs);
            plug(first, types[first]);
            step(5000);
            send_input(first);
            plug(!first, types[!first]);
            step(5000);
            send_input(KEYBOARD);
            send_input(MOUSE);
            for (int r = 0; r < 8; r++) {
                unplug(dev);
                send_input(!dev);
                step(50 * (r % 3));
                plug(dev, types[dev]);
                if (r & 1) {  // 安靜期未滿就改插單介面裝置，讓等待中的舊介面失效
                    step(100);
                    unplug(dev);
                    plug(dev, dev == KEYBOARD ? "K" : "M");
                }
                step(5000);
                send_input(KEYBOARD);
                send_input(MOUSE);
                replugs++;
            }
            finish(hubs);
        }
    }
    printf("S3-A HID 介面與通道分配通過 %d 組、拔插 %d 輪\n", pairs, replugs);
    return 0;
}
