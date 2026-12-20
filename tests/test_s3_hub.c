// 真正的 IDF 下游口佇列與狀態機。Hub 的控制傳輸完成事件由測試回送，每個請求只能回一次。
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/queue.h>

#define CONFIG_USB_HOST_HUB_MULTI_LEVEL 1
#define CONFIG_USB_HOST_EXT_PORT_CUSTOM_POWER_ON_DELAY_ENABLE 1
#define CONFIG_USB_HOST_EXT_PORT_CUSTOM_POWER_ON_DELAY_MS 100
#define CONFIG_USB_HOST_EXT_PORT_RESET_RECOVERY_DELAY_MS 100
#define ESP_STATIC_ASSERT _Static_assert
#define ESP_LOGD(...) ((void)0)
#define ESP_LOGI(tag, ...) do { if (0) printf(__VA_ARGS__); } while (0)
#define ESP_LOGW ESP_LOGI
#define ESP_LOGE ESP_LOGI
#define ESP_ERROR_CHECK(x) assert((x) == ESP_OK)
#define heap_caps_calloc(n, size, caps) calloc(n, size)
#define heap_caps_free free
#define pdMS_TO_TICKS(ms) (ms)
typedef int esp_err_t;
enum { ESP_OK, ESP_ERR_INVALID_ARG, ESP_ERR_INVALID_STATE, ESP_ERR_NO_MEM, ESP_ERR_NOT_ALLOWED,
       ESP_ERR_NOT_FINISHED, ESP_ERR_NOT_SUPPORTED, ESP_ERR_INVALID_SIZE };
#include "ext_port.h"
struct usb_device_handle_s { uint8_t addr; };
static esp_err_t usbh_dev_get_addr(usb_device_handle_t h, uint8_t *addr) { *addr = h->addr; return ESP_OK; }
static unsigned elapsed;
static void vTaskDelay(unsigned ms) { elapsed += ms; }
unsigned s3_channels(void) { return 4; }
#include "ext_port.c"

typedef struct {
    struct { uint8_t dev_addr; void *ports[31]; } constant;
    struct { unsigned maxchild; } single_thread;
} ext_hub_dev_t;
static uint32_t changed, arms;
static esp_err_t changed_port(void *p) { changed |= 1U << (uintptr_t)p; return ESP_OK; }
static const ext_port_driver_api_t mock = {.get_status = changed_port};
static struct { struct { const ext_port_driver_api_t *port_driver; } constant; } driver = {{&mock}}, *p_ext_hub_driver = &driver;
static void device_enable_int_ep(ext_hub_dev_t *h) { (void)h; arms++; }
#define EXT_HUB_TAG "hub"
#include "bitmap.inc"
static void bitmap(void)
{
    ext_hub_dev_t h = {0};
    for (int i = 0; i < 31; i++) h.constant.ports[i] = (void *)(uintptr_t)(i + 1);
    h.single_thread.maxchild = 4;
    device_status_change_handle(&h, (uint8_t[]){0xFF}, 1);        // Hub 和 4 個埠同時變化，忽略保留位
    assert(changed == 0x1e && !arms);
    changed = 0;
    device_status_change_handle(&h, (uint8_t[]){0x80}, 1);
    device_status_change_handle(&h, (uint8_t[]){1}, 1);
    assert(!changed && arms == 2);
    h.single_thread.maxchild = 31;
    device_status_change_handle(&h, (uint8_t[]){0, 1, 0x10, 0x80}, 4);
    assert(changed == 0x80100100U && arms == 2);
}

typedef struct {
    ext_port_hdl_t h;
    usb_port_status_t status;
    int resets, fail, ready, transient;
    bool missing_change, skip, enum_error, second_fail, stuck, no_ep0, slow_free;
    bool echo_connection, unplug_on_disable;
} port_test_t;
static struct usb_device_handle_s hub[2] = {{1}, {2}};
static port_test_t ports[2][4];
static ext_port_hdl_t request_port, event_port, late_recycle;
static unsigned power_sets;
static ext_port_parent_request_data_t request;
static ext_port_event_t event;

static port_test_t *port(ext_port_hdl_t h)
{
    return &ports[h->constant.parent_dev_addr - 1][h->constant.port_num - 1];
}

static void process_cb(void *arg) { (void)arg; }
static void event_cb(ext_port_hdl_t h, ext_port_event_data_t *e, void *arg)
{
    (void)arg;
    assert(!event_port);
    if (e->event == EXT_PORT_CONNECTED && port(h)->no_ep0) {
        assert(port_disable(h) == ESP_OK);  // 對齊 hub.c 的 new_ds_dev_err，同步 disable 且不會有回收回呼
        return;
    }
    event_port = h;
    event = e->event;
}
static esp_err_t request_cb(ext_port_hdl_t h, ext_port_parent_request_data_t *data, void *arg)
{
    (void)arg;
    if (data->type == EXT_PORT_PARENT_REQ_PROC_COMPLETED) return ESP_OK;
    assert(!request_port);
    request_port = h;
    request = *data;
    return ESP_OK;
}

static void plug(port_test_t *p, bool connected)
{
    p->status.wPortStatus.PORT_CONNECTION = connected;
    p->status.wPortStatus.PORT_ENABLE = 0;
    p->status.wPortChange.C_PORT_CONNECTION = 1;
    assert(port_get_status(p->h) == ESP_OK);
}

static void reply(void)
{
    ext_port_hdl_t h = request_port;
    request_port = NULL;
    port_test_t *p = port(h);
    usb_port_status_t *s = &p->status;
    int feature = request.control.feature;
    if (request.control.req == USB_B_REQUEST_HUB_GET_PORT_STATUS) {
        assert(port_set_status(h, s) == ESP_OK);
        return;
    }
    if (request.control.req == USB_B_REQUEST_HUB_SET_PORT_FEATURE) {
        if (feature == USB_FEATURE_PORT_POWER) {
            power_sets++;
            for (int i = 0; i < 4; i++) ports[h->constant.parent_dev_addr - 1][i].status.wPortStatus.PORT_POWER = 1;
        } else {
            assert(feature == USB_FEATURE_PORT_RESET);
            p->resets++;
            bool ok = p->resets > p->fail && !(p->second_fail && p->resets > 1) && !p->stuck;
            s->wPortStatus.PORT_RESET = p->stuck;
            s->wPortStatus.PORT_ENABLE = ok;
            s->wPortChange.C_PORT_RESET = ok && !p->missing_change;
        }
    } else {
        assert(request.control.req == USB_B_REQUEST_HUB_CLEAR_FEATURE);
        if (feature == USB_FEATURE_PORT_ENABLE) {
            s->wPortStatus.PORT_ENABLE = 0;
            if (p->unplug_on_disable) s->wPortStatus.PORT_CONNECTION = 0;
            if (p->echo_connection || p->unplug_on_disable) s->wPortChange.C_PORT_CONNECTION = 1;
        } else s->wPortChange.val &= ~(1U << (feature - USB_FEATURE_C_PORT_CONNECTION));
    }
    assert(port_req_process(h) == ESP_OK);
}

static void drain(void)
{
    for (int steps = 0; s3_pending_ports() || event_port || request_port || late_recycle; steps++) {
        assert(steps < 1200);
        assert(ext_port_process() == ESP_OK);
        if (event_port) {
            ext_port_hdl_t h = event_port;
            port_test_t *p = port(h);
            event_port = NULL;
            if (event == EXT_PORT_DISCONNECTED) {
                assert(!p->no_ep0);
                p->ready = 0;
                if (p->slow_free) late_recycle = h;
                else assert(port_recycle(h) == ESP_OK);
            } else if (event == EXT_PORT_CONNECTED) {
                assert(port_reset(h) == ESP_OK);
            } else {
                assert(event == EXT_PORT_RESET_COMPLETED);
                if (p->skip || p->enum_error || p->transient) {
                    if (p->transient) p->transient--;
                    if (p->skip) assert(s3_skip_port(h->constant.parent_dev_hdl, h->constant.port_num));
                    assert(port_disable(h) == ESP_OK);
                } else {
                    assert(port_active(h) == ESP_OK);
                    p->ready++;
                }
            }
        }
        if (request_port) reply();
        if (late_recycle && !late_recycle->action_flags && !late_recycle->flags.status_outdated && !late_recycle->flags.status_lock) {
            assert(late_recycle == get_port_from_pending_list() && late_recycle->flags.waiting_recycle);
            assert(port_recycle(late_recycle) == ESP_OK);
            late_recycle = NULL;
        }
    }
    assert(!get_port_from_pending_list());
}

static void create_hub(int n)
{
    for (int i = 0; i < 4; i++) {
        ext_port_config_t cfg = {.context = &hub[n], .parent_dev_hdl = &hub[n], .parent_port_num = i + 1,
                                 .port_power_delay_ms = i == 3 ? 230 : 0};
        void *h = NULL;
        assert(port_new(&cfg, &h) == ESP_OK);
        ports[n][i] = (port_test_t){.h = h};
    }
}

static void remove_hub(int n)
{
    for (int i = 0; i < 4; i++) {
        ext_port_hdl_t h = ports[n][i].h;
        esp_err_t r = port_gone(h);
        if (r == ESP_ERR_NOT_FINISHED) {
            assert(event_port == h && event == EXT_PORT_DISCONNECTED);
            event_port = NULL;
        } else assert(r == ESP_OK);
        assert(port_delete(h) == ESP_OK);
    }
}

int main(void)
{
    bitmap();
    ext_port_driver_config_t cfg = {.proc_req_cb = process_cb, .event_cb = event_cb, .hub_request_cb = request_cb};
    assert(ext_port_install(&cfg) == ESP_OK);
    for (int i = 0; i < 4; i++) for (int change = 0; change <= 1; change++) {
        create_hub(0);
        port_test_t *p = &ports[0][i];
        p->status.wPortStatus.PORT_CONNECTION = 1;
        p->status.wPortChange.C_PORT_CONNECTION = change;
        p->status.wPortStatus.PORT_LOW_SPEED = 1;
        p->missing_change = !change;
        elapsed = power_sets = 0;
        drain();
        assert(power_sets == 1);
        assert(p->ready == 1 && p->resets == 2 && !s3_failed_ports());
        assert(elapsed == 3 * 100 + 230 + 2 * (100 + 10));
        plug(p, false);
        drain();
        assert(!p->ready);
        plug(p, true);
        drain();
        assert(p->ready == 1 && p->resets == 4);
        remove_hub(0);
    }
    // 無電源開關、冷啟動帶過期 C_RESET、通道不足、USBH 較晚釋放 EP0，均不能卡住後面幾口。
    create_hub(0);
    power_sets = 0;
    for (int i = 0; i < 4; i++) {
        usb_port_status_t *s = &ports[0][i].status;
        s->wPortStatus.PORT_POWER = s->wPortStatus.PORT_ENABLE = s->wPortStatus.PORT_CONNECTION = 1;
        s->wPortChange.C_PORT_RESET = 1;
    }
    ports[0][0].no_ep0 = true;
    ports[0][1].enum_error = ports[0][1].slow_free = true;
    ports[0][2].skip = ports[0][2].slow_free = true;
    // 關口又報 C_CONNECTION，前三個口都不能重開無限次阻擋第 4 口。
    for (int i = 0; i < 3; i++) ports[0][i].echo_connection = true;
    drain();
    assert(!power_sets && s3_failed_ports() == 2 && ports[0][3].ready == 1);
    assert(ports[0][0].resets == 3 && ports[0][1].resets == 6); // 無 EP0 只走第一次 Reset，ENUM 失敗走兩次
    assert(ports[0][2].resets == 2 && ports[0][3].resets == 2); // 讀卡器不重試
    ports[0][0].no_ep0 = false;
    plug(&ports[0][0], true);             // 關口流程結束後的真正拔插，重新給機會
    drain();
    assert(ports[0][0].ready && ports[0][0].resets == 5 && s3_failed_ports() == 1);
    port_test_t *swap = &ports[0][3];
    swap->slow_free = true;
    swap->status.wPortChange.C_PORT_CONNECTION = 1;   // 快速拔插，取狀態時連接與啟用位已恢復
    assert(port_get_status(swap->h) == ESP_OK);
    drain();
    assert(swap->ready == 1 && swap->resets == 4);
    remove_hub(0);
    assert(!s3_failed_ports());
    // 第 1 口低速鍵盤持續可用，第 2..4 口熱插低速鼠標。兩次控制傳輸失敗後在原口恢復。
    create_hub(0);
    drain();
    ports[0][0].status.wPortStatus.PORT_LOW_SPEED = 1;
    plug(&ports[0][0], true);
    drain();
    for (int i = 1; i < 4; i++) {
        port_test_t *p = &ports[0][i];
        p->echo_connection = i == 2;
        p->transient = 2;
        p->slow_free = i & 1;
        p->status.wPortStatus.PORT_LOW_SPEED = 1;
        plug(p, true);
        drain();
        assert(p->ready && p->resets == 6 && !s3_failed_ports());
        assert(ports[0][0].ready && ports[0][0].resets == 2);
        plug(p, false);
        drain();
    }
    port_test_t *gone = &ports[0][1];
    gone->unplug_on_disable = true;
    gone->transient = 1;
    plug(gone, true);
    drain();
    assert(!gone->ready && gone->resets == 8 && !s3_failed_ports());
    plug(gone, true);
    drain();
    assert(gone->ready && gone->resets == 10 && !s3_failed_ports());
    remove_hub(0);
    create_hub(0);
    create_hub(1);
    drain();
    for (int i = 0; i < 4; i++) plug(&ports[0][i], true);
    plug(&ports[1][1], true);
    ports[0][0].fail = 2;                // 前兩次都失敗，第三次正常
    ports[0][1].enum_error = true;
    ports[0][2].second_fail = true;      // EP0 已配置才失敗，後續口仍需繼續
    ports[1][1].skip = true;             // 另一個 Hub 的同號口是讀卡器
    assert(s3_skip_port(&hub[1], 2) && !s3_skip_port(&hub[1], 4));
    drain();
    assert(ports[0][0].ready == 1 && ports[0][0].resets == 4 && ports[0][3].ready == 1);
    assert(ports[0][2].resets == 4 && s3_failed_ports() == 2);
    plug(&ports[0][1], false);
    drain();
    assert(s3_failed_ports() == 1);
    remove_hub(0);
    assert(!s3_failed_ports());
    ports[1][0].stuck = true;
    plug(&ports[1][0], true);
    plug(&ports[1][3], true);
    drain();
    assert(ports[1][0].resets == 3 && s3_failed_ports() == 1 && ports[1][3].ready == 1);
    remove_hub(1);
    assert(!s3_failed_ports() && !s3_pending_ports());
    assert(ext_port_uninstall() == ESP_OK);
    puts("S3-A IDF 下游口模擬通過（4 口、整組上電、重置、雙 Hub、拔插）");
}
