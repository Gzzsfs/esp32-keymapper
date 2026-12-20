// 跑 S3-A 真正的 on_connected → open_waiting → 介面排序／描述符解析 → HCD 通道分配。
// 裝置、傳輸、任務切換和時間為模擬，不能驗證 DWC 的低速排程或 Hub 供電。
#include "s3_hcd_mocks.h"
#include "hid_iface.h"
#include "iface_order.h"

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
    hcd_pipe_handle_t pipe;
    bool started, closed, dummy;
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
    assert(!d->closed && d->pipe);
    if (d->type == 'M' || d->type == 'm') { *len = sizeof mouse; return mouse; }
    if (d->type == 'K' || d->type == 'k') { *len = sizeof keyboard; return keyboard; }
    *len = sizeof vendor;
    return vendor;
}
static int hid_class_request_set_idle(struct device *d, int a, int b) { (void)a; (void)b; assert(d->pipe); return ESP_OK; }
static int hid_class_request_set_protocol(struct device *d, int p) { (void)p; assert(d->pipe); return ESP_OK; }
static int hid_host_device_get_params(struct device *d, hid_host_dev_params_t *p)
{
    if (d->closed) return ESP_ERR_INVALID_STATE;
    *p = d->params;
    return ESP_OK;
}
static struct device *reject;
static unsigned rejected;
static int hid_host_device_open(struct device *d, const hid_host_device_config_t *cfg)
{
    assert(!d->closed && !d->started);
    if (d == reject) { rejected++; return ESP_ERR_NOT_SUPPORTED; }
    int err = alloc_pipe(&ep1, &d->pipe);
    if (!err) d->cfg = *cfg;
    return err;
}
static int hid_host_device_start(struct device *d)
{
    assert(!d->closed && d->pipe);
    d->started = true;
    return ESP_OK;
}
static int hid_host_device_close(struct device *d)
{
    if (d->closed) { assert(!d->pipe); return ESP_OK; }   // DISCONNECTED 回呼中的第二次 close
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
#define xTaskNotifyGive(t) ((void)0)
#define portENTER_CRITICAL esp_os_enter_critical
#define portEXIT_CRITICAL esp_os_exit_critical
#include "open-ifaces.inc"

enum { KEYBOARD, MOUSE, DEVICES };
static struct device hid[DEVICES][6];
static hcd_pipe_handle_t control[DEVICES];
static size_t lengths[DEVICES];
static void plug(int dev, const char *ids)
{
    static unsigned generation;
    uint8_t addr = 3 + generation++ % 125; // 模擬驅動重用 handle 位址，USB 位址則輪換
    assert(alloc_pipe(&ep0, &control[dev]) == ESP_OK);
    ready++;
    size_t n = 0;
    for (const char *id = ids; *id; id++) {
        assert(n < sizeof hid[dev] / sizeof *hid[dev]);
        struct device *d = &hid[dev][n];
        bool kbd = *id == 'K' || *id == 'z';
        *d = (struct device){.type = *id, .params = {addr, n, kbd || *id == 'M', kbd ? 1 : *id == 'M' ? 2 : 0}, .dummy = id[1] == 'f'};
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
static void send_input(int dev)
{
    for (size_t i = 0; i < lengths[dev]; i++) {
        struct device *d = &hid[dev][i];
        if (d->dummy || !d->started) continue;
        iface_t *f = d->cfg.callback_arg;
        if (dev == KEYBOARD ? !f->kbd : !f->mouse) continue;
        uint16_t x = acc_x, y = acc_y;
        d->cfg.callback(d, HID_HOST_INTERFACE_EVENT_INPUT_REPORT, f);
        if (dev == KEYBOARD) assert(f->seen_kbd && f->keys[0] == 26);
        else assert(f->seen_mouse && acc_x == (uint16_t)(x + 1) && acc_y == (uint16_t)(y + 2));
        return;
    }
    assert(!"找不到能收報告的真鍵鼠介面");
}
static void step(unsigned ms)
{
    for (; ms >= 50; ms -= 50) {
        clock_ms += 50;
        open_waiting(clock_ms);
        assert(!lock && !hcd_lock && hal.used == s3_channels() && !s3_aux_task);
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
    for (int i = 0; i < hubs; i++) { occupy(&ep0); occupy(&ep1); }
}
static void finish(int hubs)
{
    unplug(KEYBOARD);
    unplug(MOUSE);
    assert(ready == hubs && s3_channels() == (unsigned)hubs * 2);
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
    step(5000);
    assert(rejected == OPEN_TRIES && hid[MOUSE][0].started && s3_channels() == 6);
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

int main(void)
{
    test_alloc();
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
