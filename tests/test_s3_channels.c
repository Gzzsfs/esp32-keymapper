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
    for (int aux = 0; aux <= 1; aux++) for (int control = 0; control <= 1; control++)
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
        s3_reserve_channels(aux);
        fail_after = failure;
        inject = mode;
        unsigned used = n + (n < 8 && (mode == ALLOC_EP0 || mode == ALLOC_EP1));
        int expected = ESP_OK;
        if (failure >= 0) expected = ESP_ERR_NO_MEM;
        else if (mode == DISCONNECT || mode == DEINIT) expected = ESP_ERR_INVALID_STATE;
        else if (used == 8 || (!control && aux && used >= 6)) expected = ESP_ERR_NOT_SUPPORTED;
        hcd_pipe_handle_t pipe = NULL;
        assert(alloc_pipe(control ? &ep0 : &ep1, &pipe) == expected);
        assert(s3_channels() == used + (expected == ESP_OK) && !inject);
        fail_after = -1;
        s3_reserve_channels(false);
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
static unsigned pending;
unsigned s3_pending_ports(void) { return pending; }
unsigned s3_failed_ports(void) { return 0; }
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
static int hid_host_device_open(struct device *d, const hid_host_device_config_t *cfg)
{
    assert(!d->closed && !d->started);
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

int main(void)
{
    test_alloc();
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
