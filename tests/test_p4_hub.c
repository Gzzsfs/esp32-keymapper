// 真正的 IDF 下游口佇列與狀態機。Hub 的控制傳輸完成事件由測試回送，每個請求只能回一次。
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/queue.h>

#define CONFIG_USB_HOST_HUB_MULTI_LEVEL 1
#define CONFIG_USB_HOST_EXT_PORT_RESET_RECOVERY_DELAY_MS 100
#define ESP_STATIC_ASSERT _Static_assert
#define ESP_LOGD(...) ((void)0)
#define ESP_LOGI(tag, ...) do { if (0) printf(__VA_ARGS__); } while (0)
#define ESP_LOGW ESP_LOGI
#define ESP_LOGE ESP_LOGI
#define ESP_ERROR_CHECK(x) assert((x) == ESP_OK)
static int allocations_left = -1;
static void *test_calloc(size_t n, size_t size)
{
    if (allocations_left == 0) return NULL;
    if (allocations_left > 0) allocations_left--;
    return calloc(n, size);
}
#define heap_caps_calloc(n, size, caps) test_calloc(n, size)
#define heap_caps_free free
#define pdMS_TO_TICKS(ms) (ms)
typedef int esp_err_t;
enum { ESP_OK, ESP_ERR_INVALID_ARG, ESP_ERR_INVALID_STATE, ESP_ERR_NO_MEM, ESP_ERR_NOT_ALLOWED,
       ESP_ERR_NOT_FINISHED, ESP_ERR_NOT_SUPPORTED, ESP_ERR_INVALID_SIZE, ESP_ERR_NOT_FOUND };
#include "ext_port.h"
struct usb_device_handle_s { uint8_t addr; };
esp_err_t usbh_dev_get_addr(usb_device_handle_t h, uint8_t *addr) { *addr = h->addr; return ESP_OK; }
static unsigned elapsed;
static void (*delay_hook)(void);
static void vTaskDelay(unsigned ms) { elapsed += ms; if (delay_hook) delay_hook(); }
#include "ext_port.c"

#include "p4_hub_mocks.h"
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#define handle_port_status hub_handle_port_status
#include "ext_hub.c"
#undef handle_port_status
#pragma GCC diagnostic pop

static uint32_t changed;
static esp_err_t changed_port(void *p) { changed |= 1U << (uintptr_t)p; return ESP_OK; }
static const ext_port_driver_api_t mock = {.get_status = changed_port};
static ext_hub_dev_t *parents[2];
static bool hub_scheduled;
static bool hub_cb(bool isr, void *arg) { (void)isr; (void)arg; hub_scheduled = true; return false; }
static void process_hub(void)
{
    assert(hub_scheduled && ext_hub_process() == ESP_OK);
    assert(TAILQ_EMPTY(&p_ext_hub_driver->dynamic.ext_hubs_pending_tailq));
    hub_scheduled = false;
}

static void bitmap(void)
{
    ext_hub_dev_t h = {.constant.ports = (ext_port_hdl_t[31]){0}};
    for (int i = 0; i < 31; i++) h.constant.ports[i] = (void *)(uintptr_t)(i + 1);
    h.single_thread.maxchild = 4;
    device_status_change_handle(&h, (uint8_t[]){0xFE}, 1);        // 4 個埠同時變化，忽略保留位
    assert(changed == 0x1e && !arms);
    changed = 0;
    device_status_change_handle(&h, (uint8_t[]){0x80}, 1);
    device_status_change_handle(&h, (uint8_t[]){0}, 1);
    assert(!changed && arms == 2);
    h.single_thread.maxchild = 31;
    device_status_change_handle(&h, (uint8_t[]){0, 1, 0x10, 0x80}, 4);
    assert(changed == 0x80100100U && arms == 2);
}

typedef struct {
    ext_port_hdl_t h;
    usb_port_status_t status;
    int resets, fail, ready, transient, disables;
    int short_failures, alternate;
    int short_reads, bad_reads, bad_resets, bad_clears, bad_disables;
    unsigned inject_at, inject_status, inject_change;
    unsigned slow_polls, polls_left, reset_end, reset_sent;
    bool missing_change, skip, enum_error, second_fail, stuck, no_ep0, slow_free;
    bool echo_connection, unplug_on_disable, fail_after_disable, sticky, lost_disable_ack;
} port_test_t;
static port_test_t ports[2][4];
static void (*disable_hook)(port_test_t *);
static ext_port_hdl_t request_port, event_port, late_recycle;
static unsigned power_sets;
static unsigned power_mode, attached_on_power;
static ext_port_parent_request_data_t request;
static ext_port_event_t event;

static port_test_t *port(ext_port_hdl_t h)
{
    return &ports[h->constant.parent_dev_addr - 1][h->constant.port_num - 1];
}

static bool scheduled, removing;
static unsigned detached, changes[2];
static void process_cb(void *arg) { (void)arg; scheduled = true; }

// hub_process() 只在驅動主動請求時處理埠，同一輪多次請求會合併。
static void process_pending(void)
{
    assert(scheduled);
    scheduled = false;
    assert(ext_port_process() == ESP_OK);
}
static void event_cb(ext_port_hdl_t h, ext_port_event_data_t *e, void *arg)
{
    (void)arg;
    if (removing) {
        assert(e->event == EXT_PORT_DISCONNECTED && !(detached & (1U << h->constant.port_num)));
        detached |= 1U << h->constant.port_num;
        return;
    }
    assert(!event_port);
    if (port(h)->slow_polls && e->event != EXT_PORT_DISCONNECTED) {
        // 兩次重置皆須從「已結束」起算。若 100 ms 只是下令前後的等待，就不能通過。
        assert(!port(h)->polls_left && port(h)->reset_end);
        assert(elapsed - port(h)->reset_end == CONFIG_USB_HOST_EXT_PORT_RESET_RECOVERY_DELAY_MS);
        port(h)->reset_end = 0;
    }
    if (e->event == EXT_PORT_CONNECTED && port(h)->no_ep0) {
        assert(port_disable(h) == ESP_OK);  // 對齊 hub.c 的 new_ds_dev_err，同步 disable 且不會有回收回呼
        return;
    }
    event_port = h;
    event = e->event;
}
static esp_err_t request_cb(ext_port_hdl_t h, ext_port_parent_request_data_t *data, void *arg)
{
    esp_err_t ret = ext_hub_request(h, data, arg);
    if (data->type == EXT_PORT_PARENT_REQ_PROC_COMPLETED || ret != ESP_OK) return ret;
    assert(!request_port);
    request_port = h;
    request = *data;
    if (data->control.req == USB_B_REQUEST_HUB_SET_PORT_FEATURE &&
            data->control.feature == USB_FEATURE_PORT_RESET && !port(h)->resets) {
        port(h)->reset_sent = elapsed;
    }
    return ESP_OK;
}

static void change(port_test_t *p)
{
    changes[p->h->constant.parent_dev_addr - 1] |= 1U << p->h->constant.port_num;
}

static void report_changes(void)
{
    for (int i = 0; i < 2; i++) {
        if (!changes[i]) continue;
        finish_irq(parents[i]->constant.ep_in_hdl, USB_TRANSFER_STATUS_COMPLETED, changes[i]);
        changes[i] = 0;
        process_hub();
    }
}

static void plug(port_test_t *p, bool connected)
{
    p->status.wPortStatus.PORT_CONNECTION = connected;
    p->status.wPortStatus.PORT_ENABLE = 0;
    p->status.wPortChange.C_PORT_CONNECTION = 1;
    change(p);
}

static void finish_control(urb_t *urb, usb_transfer_status_t status, int missing)
{
    assert(urb->usb_host_inflight);
    urb->usb_host_inflight = false;
    urb->transfer.status = status;
    urb->transfer.actual_num_bytes = urb->transfer.num_bytes - missing;
    urb->transfer.callback(&urb->transfer);
}

static bool control_done(ext_port_hdl_t h, usb_transfer_status_t status, int missing)
{
    ext_hub_dev_t *parent = ext_port_get_context(h);
    urb_t *urb = parent->constant.ctrl_urb;
    const usb_setup_packet_t *setup = (void *)urb->transfer.data_buffer;
    assert(setup->wIndex == h->constant.port_num && setup->bRequest == request.control.req);
    assert(setup->wValue == request.control.feature);
    if (request.control.req == USB_B_REQUEST_HUB_GET_PORT_STATUS) {
        usb_port_status_t s = port(h)->status;
        if (missing) s.wPortStatus.PORT_CONNECTION = 1; // 模擬緩衝區殘留舊的連接位
        memcpy(urb->transfer.data_buffer + sizeof(*setup), &s, sizeof s);
    }
    finish_control(urb, status, missing);
    process_hub();
    return parent->single_thread.stage == EXT_HUB_STAGE_IDLE;
}

// 接著的裝置在真正通電時才送出連接變化。整組上電會一次改變其餘埠的狀態。
static void power_up(port_test_t *p, unsigned i)
{
    p->status.wPortStatus.PORT_POWER = 1;
    if (attached_on_power & (1u << i)) {
        p->status.wPortStatus.PORT_CONNECTION = 1;
        p->status.wPortChange.C_PORT_CONNECTION = 1;
    }
}

static void reply(void)
{
    ext_port_hdl_t h = request_port;
    request_port = NULL;
    port_test_t *p = port(h);
    usb_port_status_t *s = &p->status;
    int feature = request.control.feature;
    if (request.control.req == USB_B_REQUEST_HUB_GET_PORT_STATUS) {
        if (p->polls_left && !--p->polls_left) {
            p->reset_end = elapsed;
            s->wPortStatus.PORT_RESET = 0;
            s->wPortStatus.PORT_ENABLE = 1;
            s->wPortChange.C_PORT_RESET = !p->missing_change;
        }
        if (p->inject_at && !--p->inject_at) {
            s->wPortChange.val |= p->inject_change;
            s->wPortStatus.val = (s->wPortStatus.val & ~31u) | p->inject_status;
        }
        if (p->short_reads) {
            p->short_reads--;
            assert(control_done(h, USB_TRANSFER_STATUS_COMPLETED, 1 + p->short_reads));
        } else if (p->bad_reads) {
            p->bad_reads--;
            assert(control_done(h, USB_TRANSFER_STATUS_ERROR, 0));
        } else assert(control_done(h, USB_TRANSFER_STATUS_COMPLETED, 0));
        return;
    }
    if (request.control.req == USB_B_REQUEST_HUB_SET_PORT_FEATURE) {
        if (feature == USB_FEATURE_PORT_POWER) {
            // 部分 Hub 可能拒絕重複上電，不能讓其餘已通電的口重送 SET_FEATURE。
            if (attached_on_power) assert(!s->wPortStatus.PORT_POWER);
            power_sets++;
            for (unsigned i = 0; i < 4; i++) {
                if (power_mode == 0 || i + 1 == h->constant.port_num) power_up(&ports[h->constant.parent_dev_addr - 1][i], i);
            }
        } else {
            assert(feature == USB_FEATURE_PORT_RESET);
            if (p->bad_resets) {
                p->bad_resets--;
                assert(control_done(h, USB_TRANSFER_STATUS_STALL, 0));
                return;
            }
            p->resets++;
            bool ok = p->resets > p->fail && !(p->second_fail && p->resets > 1) && !p->stuck;
            s->wPortStatus.PORT_RESET = p->stuck;
            s->wPortStatus.PORT_ENABLE = ok;
            s->wPortChange.C_PORT_RESET = ok && !p->missing_change;
            if (p->slow_polls) {
                p->polls_left = p->slow_polls + 1;
                s->wPortStatus.PORT_RESET = 1;
                s->wPortStatus.PORT_ENABLE = s->wPortChange.C_PORT_RESET = 0;
            }
        }
    } else {
        assert(request.control.req == USB_B_REQUEST_HUB_CLEAR_FEATURE);
        if (feature == USB_FEATURE_PORT_ENABLE) {
            if (p->bad_disables) {
                p->bad_disables--;
                assert(control_done(h, USB_TRANSFER_STATUS_ERROR, 0));
                return;
            }
            p->disables++;
            if (disable_hook) disable_hook(p);
            if (p->fail_after_disable) p->bad_reads = 3;
            s->wPortStatus.PORT_ENABLE = 0;
            if (p->lost_disable_ack) {
                p->lost_disable_ack = false;
                assert(control_done(h, USB_TRANSFER_STATUS_TIMED_OUT, 0));
                return;
            }
            if (p->unplug_on_disable) s->wPortStatus.PORT_CONNECTION = 0;
            if (p->echo_connection || p->unplug_on_disable) s->wPortChange.C_PORT_CONNECTION = 1;
        } else if (p->bad_clears) {
            p->bad_clears--;
            assert(control_done(h, USB_TRANSFER_STATUS_TIMED_OUT, 0));
            return;
        } else if (!p->sticky) s->wPortChange.val &= ~(1U << (feature - USB_FEATURE_C_PORT_CONNECTION));
    }
    assert(control_done(h, USB_TRANSFER_STATUS_COMPLETED, 0));
}

static void drain(void)
{
    report_changes();
    for (int steps = 0; p4_pending_ports() || event_port || request_port || late_recycle; steps++) {
        assert(steps < 1200);
        if (scheduled) process_pending();
        else assert(request_port || event_port || late_recycle);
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
                const void *parent = h->constant.parent_dev_hdl;
                const uint8_t num = h->constant.port_num;
                bool alt = p4_ls_address_first(parent, num);
                assert(!p4_ls_address_first(parent, num)); // 已消耗，不可再用
                p->alternate += alt;
                if (p->short_failures) {
                    p->short_failures--;
                    if (!alt) {
                        p4_ls_short_failed(parent, num);
                        p4_ls_short_failed(parent, num); // 同一輪只能累加一次
                    }
                    assert(port_disable(h) == ESP_OK);
                } else if (alt) {
                    assert(port_active(h) == ESP_OK);
                    p->ready++;
                } else assert(port_reset(h) == ESP_OK);
            } else {
                assert(event == EXT_PORT_RESET_COMPLETED);
                if (p->skip || p->enum_error || p->transient) {
                    if (p->transient) p->transient--;
                    if (p->skip) assert(p4_skip_port(h->constant.parent_dev_hdl, h->constant.port_num));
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

static void create_hub_timed(int n, uint8_t power_delay)
{
    assert(!parents[n] && ext_hub_new_dev(hub[n].addr) == ESP_OK);
    process_hub();
    assert(ext_hub_get_handle(&hub[n], &parents[n]) == ESP_OK);
    ext_hub_dev_t *parent = parents[n];
    assert(parent->single_thread.stage == EXT_HUB_STAGE_CHECK_HUB_DESCRIPTOR);
    usb_hub_descriptor_t desc = {.bDescLength = 9, .bDescriptorType = USB_CLASS_DESCRIPTOR_TYPE_HUB,
                                 .bNbrPorts = 4, .bPwrOn2PwrGood = power_delay};
    desc.wHubCharacteristics.power_switching = power_mode;
    urb_t *urb = parent->constant.ctrl_urb;
    memcpy(urb->transfer.data_buffer + sizeof(usb_setup_packet_t), &desc, sizeof desc);
    finish_control(urb, USB_TRANSFER_STATUS_COMPLETED, 0);
    process_hub();
    assert(parent->single_thread.stage == EXT_HUB_STAGE_IDLE && parent->single_thread.maxchild == 4);
    for (int i = 0; i < 4; i++) ports[n][i] = (port_test_t){.h = parent->constant.ports[i]};
}

static void create_hub(int n) { create_hub_timed(n, 0); }

static void unplug_hub(int n)
{
    ext_hub_dev_t *parent = parents[n];
    if (parent->constant.ep_in_hdl->pending) finish_irq(parent->constant.ep_in_hdl, USB_TRANSFER_STATUS_NO_DEVICE, 0);
    if (parent->constant.ctrl_urb->usb_host_inflight) finish_control(parent->constant.ctrl_urb, USB_TRANSFER_STATUS_NO_DEVICE, 0);
    assert(ext_hub_dev_gone(hub[n].addr) == ESP_OK);
}

static void remove_hub(int n)
{
    unsigned old = frees;
    detached = 0;
    removing = true;
    unplug_hub(n);
    process_hub();
    removing = false;
    for (int i = 1; i <= 4; i++) {
        if (detached & (1U << i)) assert(ext_hub_port_recycle(parents[n], i) == ESP_OK);
    }
    if (detached) process_hub();
    assert(frees == old + 1);
    parents[n] = NULL;
}

static void cold_power_modes(void)
{
    const unsigned expected_sets[] = {1, 4, 0};  // 整組、逐口、常供電
    const uint8_t delays[] = {0, 50, 115};
    unsigned cases = 0;
    for (power_mode = 0; power_mode <= 2; power_mode++)
    for (int speed = 0; speed < 2; speed++)
    for (int delay = 0; delay < 3; delay++)
    for (unsigned mask = 1; mask <= 15; mask++) {
        create_hub_timed(0, delays[delay]);
        power_sets = 0;
        attached_on_power = mask;
        for (unsigned i = 0; i < 4; i++) {
            ports[0][i].status.wPortStatus.PORT_LOW_SPEED = speed;
            if (power_mode == 2) power_up(&ports[0][i], i);
        }
        drain();
        assert(power_sets == expected_sets[power_mode] && !p4_failed_ports());
        for (unsigned i = 0; i < 4; i++) {
            int present = (mask >> i) & 1;
            assert(ports[0][i].ready == present && ports[0][i].resets == 2 * present);
        }
        remove_hub(0);
        cases++;
    }
    attached_on_power = power_mode = 0;
    assert(cases == 270);
    printf("P4 三種供電與四口冷啟動通過 %u 組\n", cases);
}

// 兩台裝置的埠與速率彼此獨立。第一台有時排在故障口後面，也必須完成。
// 只驗證 USBH 交接到 active，鍵鼠實際報告由真板測試確認。
static void pair_ports(void)
{
    unsigned count = 0;
    for (int fixed = 0; fixed < 4; fixed++) for (int other = 0; other < 4; other++) {
        if (fixed == other) continue;
        for (unsigned speeds = 0; speeds < 4; speeds++) for (int hot = 0; hot < 2; hot++)
        for (int fails = 0; fails <= 3; fails++) for (int late = 0; late < 2; late++) {
            create_hub(0);
            port_test_t *a = &ports[0][fixed], *b = &ports[0][other];
            a->status.wPortStatus.PORT_LOW_SPEED = speeds & 1;
            b->status.wPortStatus.PORT_LOW_SPEED = speeds >> 1;
            a->status.wPortStatus.PORT_CONNECTION = 1;
            b->transient = fails;
            b->slow_free = late;
            if (hot) {
                drain();
                assert(a->ready == 1 && a->resets == 2);
                plug(b, true);
            } else b->status.wPortStatus.PORT_CONNECTION = 1;
            drain();
            assert(a->ready == 1 && a->resets == 2 && !a->disables);
            assert(b->ready == (fails < 3) && b->resets == (fails < 3 ? 2 * (fails + 1) : 6));
            assert(p4_failed_ports() == (fails == 3) && !p4_pending_ports());
            plug(b, false);
            drain();
            assert(!b->ready && !p4_failed_ports() && !p4_pending_ports());
            plug(b, true);
            drain();
            assert(a->ready == 1 && a->resets == 2 && !a->disables && b->ready == 1);
            remove_hub(0);
            assert(!p4_failed_ports() && !p4_pending_ports() && !late_recycle);
            count++;
        }
    }
    assert(count == 768);
    printf("P4 雙裝置四口互換、混合速率與故障口拔插通過 %u 組\n", count);
}

// 從送出 Reset 算起，不能把發令後才等的 10 ms 算入連接穩定時間。
enum attach_event { CLEAN, AGAIN, TWICE, SPEED, UNPLUG, OVER, CHATTER, READ_FAIL, SHORT_ONCE };
static enum attach_event attach_event;
static void ls_descriptor_retry(void)
{
    unsigned count = 0;
    for (int i = 0; i < 4; i++) for (int low = 0; low < 2; low++)
    for (int fail = 0; fail <= 3; fail++) for (int late = 0; late < 2; late++)
    for (int echo = 0; echo < 2; echo++) {
        create_hub(0);
        create_hub(1);
        port_test_t *a = &ports[0][i], *peer = &ports[0][(i+1)%4], *other = &ports[1][i];
        peer->status.wPortStatus.PORT_CONNECTION = other->status.wPortStatus.PORT_CONNECTION = 1;
        peer->status.wPortStatus.PORT_LOW_SPEED = other->status.wPortStatus.PORT_LOW_SPEED = 1;
        drain();
        a->short_failures = fail;
        a->slow_free = late;
        a->echo_connection = echo;
        a->status.wPortStatus.PORT_LOW_SPEED = low;
        plug(a, true);
        drain();
        bool alt = low && fail >= 2 && !echo;
        assert(a->alternate == alt && a->ready == (fail < 3) && a->disables == fail);
        assert(a->resets == fail + (fail < 3 ? (alt ? 1 : 2) : 0));
        assert(p4_failed_ports() == (fail == 3) && !p4_pending_ports());
        assert(peer->ready && other->ready && !peer->alternate && !other->alternate);
        assert(other->resets == 2 && peer->resets == 2 && !other->disables && !peer->disables);
        plug(a, false);
        drain();
        assert(!a->ready && !a->h->ls_desc_errors && !p4_failed_ports());
        int prior = a->resets;
        plug(a, true);
        drain();
        assert(a->ready && a->alternate == alt && a->resets == prior + 2);
        remove_hub(1);
        remove_hub(0);
        count++;
    }
    printf("同埠低速首包錯誤、換插及相鄰埠隔離通過 %u 組\n", count);
}

static port_test_t *moving;
static unsigned last_edge, waits;
static void on_attach_delay(void)
{
    assert(!request_port && elapsed - last_edge == 101);
    last_edge = elapsed;
    waits++;
    delay_hook = NULL;
    usb_port_status_t *s = &moving->status;
    switch (attach_event) {
    case CLEAN: break;
    case AGAIN:
    case TWICE:
    case CHATTER:
        s->wPortChange.C_PORT_CONNECTION = 1;  // 拔掉又插上，連接位仍為 1
        if ((attach_event == TWICE && waits < 2) || (attach_event == CHATTER && waits < 3)) delay_hook = on_attach_delay;
        break;
    case SPEED:
        s->wPortStatus.PORT_LOW_SPEED ^= 1; // 換設備，遺失 C_CONNECTION
        break;
    case UNPLUG:
        s->wPortStatus.PORT_CONNECTION = 0; // 拔掉但沒有變化位
        break;
    case OVER:
        s->wPortStatus.PORT_OVER_CURRENT = 1;
        s->wPortChange.C_PORT_OVER_CURRENT = 1;
        break;
    case READ_FAIL: moving->bad_reads = 3; break;
    case SHORT_ONCE: moving->short_reads = 1; break;
    }
}

static void attach_before_first_reset(void)
{
    unsigned cases = 0;
    for (power_mode = 0; power_mode <= 2; power_mode++)
    for (int i = 0; i < 4; i++) for (int speed = 0; speed < 2; speed++)
    for (int change_bit = 0; change_bit < 2; change_bit++)
    for (attach_event = CLEAN; attach_event <= SHORT_ONCE; attach_event++) {
        create_hub(0);
        moving = &ports[0][i];
        port_test_t *peer = &ports[0][(i + 1) % 4];
        port_test_t *next = &ports[0][(i + 2) % 4];
        if (power_mode == 2) for (int n = 0; n < 4; n++) power_up(&ports[0][n], n);
        peer->status.wPortStatus.PORT_CONNECTION = 1;
        drain();
        assert(peer->ready == 1 && peer->resets == 2);
        moving->status.wPortStatus.PORT_LOW_SPEED = speed;
        plug(moving, true);
        moving->status.wPortChange.C_PORT_CONNECTION = change_bit;
        last_edge = elapsed;
        unsigned start = elapsed;
        waits = 0;
        delay_hook = on_attach_delay;
        drain();
        assert(!delay_hook && waits && !p4_pending_ports());
        const bool fail = attach_event == CHATTER || attach_event == OVER || attach_event == READ_FAIL;
        const bool ok = !fail && attach_event != UNPLUG;
        assert(moving->ready == ok && moving->resets == 2 * ok && p4_failed_ports() == (unsigned)fail);
        assert(p4_hub_overcurrent() == (attach_event == OVER));
        if (ok) {
            unsigned pause = attach_event == TWICE ? 303 : attach_event == AGAIN || attach_event == SPEED ? 202 : 101;
            if (attach_event == SHORT_ONCE) pause += 10;
            assert(moving->reset_sent - start == pause);
            assert(elapsed - start == pause + 2 * 110);  // 第二次重置不重複等待
        } else {
            assert(!moving->reset_sent && elapsed - start <= 333);
        }
        plug(next, true);
        drain();
        assert(next->ready == 1 && next->resets == 2);
        if (!ok) {
            moving->status.wPortStatus.PORT_OVER_CURRENT = 0;
            if (attach_event == OVER) moving->status.wPortChange.C_PORT_OVER_CURRENT = 1;
            plug(moving, false);
            drain();
            plug(moving, true);
            drain();
            assert(moving->ready == 1 && moving->resets == 2 && !p4_hub_overcurrent() && !p4_failed_ports());
        }
        assert(peer->ready == 1 && peer->resets == 2 && !peer->disables && next->resets == 2);
        remove_hub(0);
        cases++;
    }
    moving = NULL;
    power_mode = 0;
    assert(cases == 432);
    printf("P4 下游插入穩定、換插與異常隔離通過 %u 組\n", cases);
}

// 首次 Reset 回覆成功但未啟用，或控制傳輸失敗。只要裝置還在，都先複查再重送。
static void early_reset_response(void)
{
    enum { LATE, LATE_FLAG, STALE, STALE_FLAG, LOST, LOST_ERR, OVER_ACK, OVER_ERR,
           ALL_OFF, ALL_ERR, MIXED, MIXED_ERR, THIRD, THIRD_ERR, COUNT };
    unsigned cases = 0;
    for (int i = 0; i < 4; i++) for (int speed = 0; speed < 2; speed++)
    for (int k = 0; k < COUNT; k++) {
        create_hub(0);
        port_test_t *p = &ports[0][i], *peer = &ports[0][(i + 1) % 4];
        peer->status.wPortStatus.PORT_CONNECTION = 1;
        drain();
        p->status.wPortStatus.PORT_LOW_SPEED = speed;
        plug(p, true);
        report_changes();
        elapsed = 0;
        for (int n = 0; n < 4; n++) {
            process_pending();
            assert(request_port == p->h);
            reply();  // 初讀、清變化、讀回、等穩後再讀
        }
        bool err = k == STALE || k == STALE_FLAG || (k >= LOST && (k & 1));
        p->bad_resets = err;
        p->fail = !err;
        process_pending();
        assert(request_port == p->h && request.control.feature == USB_FEATURE_PORT_RESET && p->reset_sent == 101);
        reply();
        for (int read = 0; read < 2; read++) {
            process_pending();
            assert(request_port == p->h && request.control.req == USB_B_REQUEST_HUB_GET_PORT_STATUS);
            assert(elapsed == 111u + 91u * read);
            if (read == 1) {
                if (k <= STALE_FLAG) {
                    p->status.wPortStatus.PORT_ENABLE = 1;
                    p->status.wPortChange.C_PORT_RESET = k & 1;
                } else if (k <= LOST_ERR) {
                    p->status.wPortStatus.PORT_CONNECTION = 0;
                } else if (k <= OVER_ERR) {
                    p->status.wPortStatus.PORT_OVER_CURRENT = p->status.wPortChange.C_PORT_OVER_CURRENT = 1;
                } else if (k == ALL_ERR) p->bad_resets = 3;
                else if (k == ALL_OFF) p->fail = 4;
                else if (k == MIXED) p->bad_resets = 1;
                else if (k == MIXED_ERR) p->fail = 1;
                else if (k == THIRD) p->fail = 2;
                else if (k == THIRD_ERR) p->bad_resets = 1;
            }
            reply();
        }
        drain();
        if (k <= LATE_FLAG) {
            assert(p->ready && p->resets == 2 && elapsed == 202 + 100 + 110);
        } else if (k <= STALE_FLAG) {
            // 沒收到成功回覆時，即使看到 ENABLE 和 C_RESET，也不可跳過新的重置。
            assert(p->ready && p->resets == 2 && elapsed == 202 + 2 * 110);
        } else if (k <= OVER_ERR) {
            assert(!p->ready && p->resets == !err && p4_hub_overcurrent() == (k >= OVER_ACK));
        } else if (k <= ALL_ERR) {
            assert(!p->ready && (err ? p->bad_resets == 1 : p->resets == 3));
            assert(elapsed == 313u + 10u * err);
        } else {
            assert(p->ready && !p->bad_resets && elapsed == 303 + 2 * 110);
        }
        assert(p4_failed_ports() == (unsigned)(k >= OVER_ACK && k <= ALL_ERR));
        assert(!p4_pending_ports() && peer->ready == 1 && peer->resets == 2 && !peer->disables);
        remove_hub(0);
        cases++;
    }
    assert(cases == 112);
    printf("P4 下游首次重置延遲回覆與三次上限通過 %u 組\n", cases);
}

static void slow_reset_recovery(void)
{
    const unsigned polls[] = {1, 6, 11, 32, 40};
    unsigned cases = 0;
    for (int i = 0; i < 4; i++) for (int ls = 0; ls < 2; ls++) for (int missing = 0; missing < 2; missing++)
    for (size_t k = 0; k < sizeof polls / sizeof *polls; k++) {
        create_hub(0);
        port_test_t *p = &ports[0][i];
        p->status.wPortStatus.PORT_CONNECTION = 1;
        p->status.wPortStatus.PORT_LOW_SPEED = ls;
        p->missing_change = missing;
        p->slow_polls = polls[k];
        elapsed = 0;
        drain();
        assert(p->ready == 1 && p->resets == 2 && !p->reset_end);
        // 初讀已連接，與上電等待共用 100 ms，只多一個 tick 補償起始相位。
        assert(elapsed == 400 + 1 + 2 * (10 + polls[k] * 10 + CONFIG_USB_HOST_EXT_PORT_RESET_RECOVERY_DELAY_MS));
        assert(!p4_failed_ports() && !p4_pending_ports());
        remove_hub(0);
        cases++;
    }
    assert(cases == 80);
    printf("P4 慢重置完成後的恢復時間通過 %u 組\n", cases);
}

static void detach_while_recycling(void)
{
    // 第 1 口已通知斷線，在 EP0 回收前拔掉整座 Hub，第 2 口仍有一個使用中的鍵鼠。
    for (int order = 0; order < 3; order++) {
        create_hub(0);
        ext_hub_dev_t *parent = parents[0];
        for (int i = 0; i < 4; i++) {
            ports[0][i].status.wPortStatus.PORT_CONNECTION = i < 2;
        }
        drain();
        assert(ports[0][0].ready && ports[0][1].ready);
        plug(&ports[0][0], false);
        report_changes();
        for (int i = 0; i < 10 && !event_port; i++) {
            process_pending();
            if (request_port) reply();
        }
        assert(event_port == ports[0][0].h && event == EXT_PORT_DISCONNECTED);
        event_port = NULL;
        frees = 0;
        if (order == 1) assert(ext_hub_port_recycle(parent, 1) == ESP_OK); // RECYCLE 已排入
        unplug_hub(0);
        if (order == 2) assert(ext_hub_port_recycle(parent, 1) == ESP_OK); // RELEASE 已排入
        process_hub();
        assert(event_port == ports[0][1].h && event == EXT_PORT_DISCONNECTED);
        event_port = NULL;
        assert(!frees && parent->single_thread.maxchild == (order ? 1u : 2u));
        if (order == 0) assert(ext_hub_port_recycle(parent, 1) == ESP_OK); // RELEASE 先執行
        assert(ext_hub_port_recycle(parent, 2) == ESP_OK);
        process_hub();
        parents[0] = NULL;
        assert(frees == 1 && !p4_pending_ports() && !p4_failed_ports());
    }
    // 兩座 Hub 在同一輪排隊，首埠正等控制傳輸時整座消失，另一座沒有新中斷仍須能繼續。
    create_hub(0);
    create_hub(1);
    ports[1][3].status.wPortStatus.PORT_CONNECTION = 1;
    process_pending();
    assert(request_port == ports[0][0].h && !scheduled);
    request_port = NULL;
    remove_hub(0);
    assert(scheduled && p4_pending_ports() == 4);
    drain();
    assert(ports[1][3].ready == 1);
    remove_hub(1);
}

static void detach_with_completions(void)
{
    // 回覆已在佇列中，同一輪又收到實體拔出。不得再提交要求或要求第二次釋放。
    create_hub(0);
    process_pending();
    assert(request_port == ports[0][0].h);
    request_port = NULL;
    finish_control(parents[0]->constant.ctrl_urb, USB_TRANSFER_STATUS_COMPLETED, 0);
    remove_hub(0);
    assert(!p4_pending_ports());
    for (int i = 0; i < 3; i++) {
        create_hub(0);
        drain();
        finish_irq(parents[0]->constant.ep_in_hdl, USB_TRANSFER_STATUS_COMPLETED, i);
        remove_hub(0);
        assert(!p4_pending_ports());
    }
    // Hub 描述符尚未送出、傳輸中或回覆待處理，三種順序都沒有已配置的埠。
    for (int i = 0; i < 3; i++) {
        assert(ext_hub_new_dev(1) == ESP_OK);
        assert(ext_hub_get_handle(&hub[0], &parents[0]) == ESP_OK);
        if (i) process_hub();
        if (i == 2) finish_control(parents[0]->constant.ctrl_urb, USB_TRANSFER_STATUS_COMPLETED, 0);
        remove_hub(0);
        assert(!p4_pending_ports());
    }
}

static ext_hub_dev_t *start_desc(int n)
{
    assert(!parents[n] && ext_hub_new_dev(hub[n].addr) == ESP_OK);
    process_hub();
    assert(ext_hub_get_handle(&hub[n], &parents[n]) == ESP_OK);
    return parents[n];
}

static void gone_on_delay(void)
{
    delay_hook = NULL;
    assert(ext_hub_dev_gone(1) == ESP_OK);
}

static void descriptor_retries(void)
{
    const uint8_t lengths[] = {7, 7, 9, 15};
    const usb_transfer_status_t errors[] = {USB_TRANSFER_STATUS_STALL, USB_TRANSFER_STATUS_TIMED_OUT,
        USB_TRANSFER_STATUS_ERROR, USB_TRANSFER_STATUS_OVERFLOW, USB_TRANSFER_STATUS_COMPLETED};
    unsigned cases = 0;
    // 先把第一座的第 1 口跑起來。第二座初始化失敗不能動到它或阻塞主機任務。
    for (int n = 0; n < 2; n++) {
        if (n) {
            create_hub(0);
            drain();
            plug(&ports[0][0], true);
            drain();
        }
        for (unsigned e = 0; e < sizeof errors / sizeof *errors; e++) for (int bad = 0; bad <= 4; bad++) {
            ext_hub_dev_t *h = start_desc(n);
            unsigned before = elapsed;
            urb_t *urb = h->constant.ctrl_urb;
            for (int attempt = 0; attempt < 4; attempt++) {
                assert(h->single_thread.stage == EXT_HUB_STAGE_CHECK_HUB_DESCRIPTOR && urb->usb_host_inflight);
                const usb_setup_packet_t *setup = (void *)urb->transfer.data_buffer;
                int len = setup->wLength;
                assert(setup->bmRequestType == 0xa0 && setup->bRequest == 6 && setup->wValue == 0x2900 && !setup->wIndex);
                assert(len == lengths[attempt] && urb->transfer.num_bytes == (int)sizeof(*setup) + len);
                assert(!p4_pending_ports() && !p4_hub_setup_failed());
                usb_hub_descriptor_t desc = {.bDescLength = 9, .bDescriptorType = USB_CLASS_DESCRIPTOR_TYPE_HUB, .bNbrPorts = 4};
                unsigned char *data = urb->transfer.data_buffer + sizeof(*setup);
                memcpy(data, &desc, sizeof desc);
                data[7] = 0;
                data[8] = 255;
                // 失敗時只交回 6 bytes，即使緩衝區殘留有效的表頭，也不能據此建埠。
                int actual = attempt < bad ? 6 : len > 9 ? 9 : len;
                finish_control(urb, attempt < bad ? errors[e] : USB_TRANSFER_STATUS_COMPLETED, len - actual);
                process_hub();
                if (attempt == bad) break;
            }
            unsigned retries = bad < 4 ? bad : 3;
            assert(elapsed - before == (n ? 0 : 5 * retries * (retries + 1)));
            assert(!urb->usb_host_inflight && p4_hub_setup_failed() == (bad == 4));
            if (bad == 4) {
                assert(h->single_thread.stage == EXT_HUB_STAGE_ERROR && !h->constant.ports && !p4_pending_ports());
            } else {
                assert(h->single_thread.stage == EXT_HUB_STAGE_IDLE && h->single_thread.maxchild == 4);
                for (int i = 0; i < 4; i++) ports[n][i] = (port_test_t){.h = h->constant.ports[i]};
                drain();
                plug(&ports[n][3], true);
                drain();
                assert(ports[n][3].ready == 1);
            }
            remove_hub(n);
            assert(!p4_hub_setup_failed() && !p4_failed_ports() && !p4_pending_ports());
            if (n) assert(ports[0][0].ready == 1 && ports[0][0].resets == 2 && !ports[0][0].disables);
            cases++;
        }
        if (n) remove_hub(0);
    }
    // 中止或拔出不重送，也不當成尚在場的故障 Hub。
    for (int i = 0; i < 2; i++) {
        ext_hub_dev_t *h = start_desc(0);
        finish_control(h->constant.ctrl_urb, i ? USB_TRANSFER_STATUS_NO_DEVICE : USB_TRANSFER_STATUS_CANCELED, 0);
        process_hub();
        assert(h->single_thread.stage == EXT_HUB_STAGE_ERROR && !h->single_thread.desc_attempt);
        assert(!p4_hub_setup_failed());
        remove_hub(0);
    }
    unsigned old = frees;
    ext_hub_dev_t *h = start_desc(0);
    finish_control(h->constant.ctrl_urb, USB_TRANSFER_STATUS_STALL, 0);
    delay_hook = gone_on_delay;  // 在第一次失敗和重送之間拔掉
    process_hub();
    assert(!delay_hook && frees == old + 1 && !p4_hub_setup_failed());
    parents[0] = NULL;

    // 提交失敗沒有待收的完成事件。每座獨立計數，拔掉其中一座不能清空另一座。
    fail_ctrl = true;
    for (int i = 0; i < 2; i++) {
        h = start_desc(i);
        assert(h->single_thread.stage == EXT_HUB_STAGE_ERROR && !h->single_thread.desc_attempt);
        assert(!h->constant.ctrl_urb->usb_host_inflight && p4_hub_setup_failed());
    }
    fail_ctrl = false;
    remove_hub(0);
    assert(p4_hub_setup_failed());
    remove_hub(1);
    assert(!p4_hub_setup_failed() && !open_hubs);
    printf("P4 Hub 描述符長度與重試通過 %u 組，取消、拔出與雙 Hub 錯誤回收通過\n", cases);
}

static void setup_failure(void)
{
    // 類型錯誤、宣告長度太短，或者在配置埠列表／各個埠時耗盡記憶體，都不能重新提交。
    for (int i = -2; i < 5; i++) {
        assert(ext_hub_new_dev(1) == ESP_OK);
        process_hub();
        assert(ext_hub_get_handle(&hub[0], &parents[0]) == ESP_OK);
        ext_hub_dev_t *h = parents[0];
        usb_hub_descriptor_t desc = {.bDescLength = i == -1 ? 2 : 9,
                                     .bDescriptorType = USB_CLASS_DESCRIPTOR_TYPE_HUB, .bNbrPorts = 4};
        urb_t *urb = h->constant.ctrl_urb;
        memcpy(urb->transfer.data_buffer + sizeof(usb_setup_packet_t), &desc, sizeof desc);
        if (i == -2) urb->transfer.data_buffer[sizeof(usb_setup_packet_t) + 1] = 0;
        finish_control(urb, USB_TRANSFER_STATUS_COMPLETED, 0);
        allocations_left = i;
        process_hub();
        allocations_left = -1;
        assert(h->single_thread.stage == EXT_HUB_STAGE_ERROR && !h->constant.ports);
        assert(!h->single_thread.desc_attempt && p4_hub_setup_failed());
        assert(!h->single_thread.maxchild && !p4_pending_ports());
        remove_hub(0);
    }
}

static void control_errors(void)
{
    create_hub(0);
    port_test_t *a = ports[0], *b = a + 1, *c = a + 2, *d = a + 3;
    // 短包不能拿殘留的連接位枚舉。後續同一埠的不同請求各有自己的一輪重試。
    a->short_reads = 2;
    b->status.wPortStatus.PORT_CONNECTION = 1;
    b->bad_resets = b->bad_clears = 2;
    c->bad_reads = 3;
    c->status.wPortStatus.PORT_ENABLE = 1;  // 前兩次關口失敗，複查仍啟用
    c->bad_disables = 2;
    d->status.wPortStatus.PORT_CONNECTION = 1;
    elapsed = 0;
    drain();
    assert(!a->short_reads && !a->ready && !a->resets && !a->disables);
    assert(!b->bad_resets && !b->bad_clears && b->resets == 2 && b->ready == 1);
    assert(!c->bad_reads && !c->bad_disables && c->disables == 1 && !c->ready);
    // 新讀值已確認第 3 口有供電且沒有裝置，不應再為它重連整座 Hub。
    assert(d->ready == 1 && d->resets == 2 && !p4_failed_ports());
    // 第三口也須等供電穩定。兩次重置失敗各等 10 + 91 ms 複查，其餘退避 9 次。
    assert(elapsed == 4 * 100 + 2 + 4 * 110 + 2 * 101 + 9 * 10);
    plug(c, true);
    drain();
    assert(c->ready && !p4_failed_ports());
    // 已有設備，等它較晚釋放 EP0。兩個正常埠的重置次數不能增加。
    c->slow_free = true;
    c->short_reads = 3;
    change(c);
    drain();
    assert(!c->ready && c->disables == 2 && p4_failed_ports() == 1);
    assert(b->ready && b->resets == 2 && d->ready && d->resets == 2);
    plug(c, false);
    drain();
    assert(!p4_failed_ports());
    // 枚舉失敗的關口已成功，後續查詢連敗，不能重複關口或一直等 USBH。
    c->enum_error = c->fail_after_disable = true;
    plug(c, true);
    drain();
    assert(c->disables == 3 && !c->ready && p4_failed_ports() == 1);
    remove_hub(0);
    // 取消、拔掉或父裝置正在釋放，直接交回 Hub 驅動，不排入重試。
    const usb_transfer_status_t aborts[] = {USB_TRANSFER_STATUS_CANCELED, USB_TRANSFER_STATUS_NO_DEVICE};
    for (int i = 0; i < 2; i++) {
        create_hub(0);
        process_pending();
        assert(request_port == a->h && !scheduled);
        request_port = NULL;
        assert(!control_done(a->h, aborts[i], 0));
        assert(!scheduled && !p4_failed_ports());
        remove_hub(0);
    }
}

// 只走驅動送出的實際控制請求。讀取失敗後要先關同一口，再用全新的回覆判斷能否放行。
static void expect_control(port_test_t *p, usb_hub_class_request_t req, uint8_t feature)
{
    process_pending();
    assert(request_port == p->h && request.control.req == req && request.control.feature == feature);
    request_port = NULL;
}

// 一座在等待或複查時整顆拔出，第二座已排隊的口不可跟著失效。
static void detach_at_attach_check(void)
{
    for (int i = 0; i < 4; i++) for (int before_submit = 0; before_submit < 2; before_submit++) {
        create_hub(0);
        create_hub(1);
        drain();
        port_test_t *p = &ports[0][i], *other = &ports[1][3 - i];
        plug(p, true);
        plug(other, true);
        report_changes();
        for (int step = 0; step < 3; step++) {
            process_pending();
            assert(request_port == p->h);
            reply();  // GET_STATUS、清變化位、GET_STATUS
        }
        unsigned start = elapsed, old = frees;
        if (before_submit) {
            fail_ctrl = true;
            delay_hook = gone_on_delay;
            process_pending();
            fail_ctrl = false;
            assert(!delay_hook && !request_port);
            process_hub();
            parents[0] = NULL;
        } else {
            expect_control(p, USB_B_REQUEST_HUB_GET_PORT_STATUS, 0);
            remove_hub(0);
        }
        assert(elapsed - start == 101 && !p->reset_sent && !p->resets && frees == old + 1);
        assert(scheduled && p4_pending_ports() == 1);
        drain();
        assert(other->ready == 1 && other->resets == 2 && !p4_failed_ports());
        remove_hub(1);
    }
}

static void lose_disable(port_test_t *p)
{
    expect_control(p, USB_B_REQUEST_HUB_CLEAR_FEATURE, USB_FEATURE_PORT_ENABLE);
    assert(control_done(p->h, USB_TRANSFER_STATUS_TIMED_OUT, 0));
}

static void start_isolation(port_test_t *p)
{
    for (int i = 0; i < 3; i++) {
        expect_control(p, USB_B_REQUEST_HUB_GET_PORT_STATUS, 0);
        assert(control_done(p->h, USB_TRANSFER_STATUS_STALL, 0));
    }
    lose_disable(p);
}

// 用取消、拔出、異常長度和裝置仍在使用位址 0 的回覆，驗證不可放行下一個埠。
static void disable_readback(void)
{
    port_test_t *p = ports[0] + 1, *q = p + 1;
    enum { ENABLED, RESETTING, SUSPENDED, SHORT, OVERSIZE, ERROR, CANCELED, GONE,
           BUSY_THEN_OK, SHORT_THEN_OK, ERROR_THEN_OK, READBACK_CASES };
    for (int k = 0; k < READBACK_CASES; k++) {
        create_hub(0);
        ports[0][0].status.wPortStatus.PORT_CONNECTION = 1;
        drain();
        change(p);
        plug(q, true);
        report_changes();
        start_isolation(p);
        const bool safe = k >= BUSY_THEN_OK;
        for (int i = 0; i < 3; i++) {
            expect_control(p, USB_B_REQUEST_HUB_GET_PORT_STATUS, 0);
            assert(!q->resets && !q->ready);
            const bool final = i == 2 || k == CANCELED || k == GONE;
            const bool busy = k <= SUSPENDED || (k == BUSY_THEN_OK && !final);
            p->status.wPortStatus.PORT_ENABLE = k == ENABLED || (k == BUSY_THEN_OK && !final);
            p->status.wPortStatus.PORT_RESET = k == RESETTING;
            p->status.wPortStatus.PORT_SUSPEND = k == SUSPENDED;
            usb_transfer_status_t status = USB_TRANSFER_STATUS_COMPLETED;
            if (k == ERROR || (k == ERROR_THEN_OK && !final)) status = USB_TRANSFER_STATUS_ERROR;
            if (k == CANCELED) status = USB_TRANSFER_STATUS_CANCELED;
            if (k == GONE) status = USB_TRANSFER_STATUS_NO_DEVICE;
            int missing = k == OVERSIZE ? -1 : k == SHORT || (k == SHORT_THEN_OK && !final);
            assert(control_done(p->h, status, missing) == (!final || safe));
            if (final) break;
            if (busy) lose_disable(p);
        }
        if (safe) {
            drain();
            assert(q->ready == 1 && q->resets == 2 && !p4_pending_ports() && !p4_failed_ports());
            plug(p, true);
            drain();
            assert(p->ready == 1 && q->resets == 2 && !p4_failed_ports());
        } else {
            assert(!q->resets && !scheduled && p4_pending_ports() == 2 && p4_failed_ports() == (k < CANCELED));
        }
        assert(ports[0][0].ready == 1 && ports[0][0].resets == 2);
        remove_hub(0);
        assert(!p4_pending_ports() && !p4_failed_ports());
    }
    // 另一座 Hub 正在排隊，複查前、傳輸中或回覆後拔出父裝置。
    for (int k = 0; k < 3; k++) {
        create_hub(0);
        create_hub(1);
        ports[1][3].status.wPortStatus.PORT_CONNECTION = 1;
        start_isolation(ports[0]);
        if (k) expect_control(ports[0], USB_B_REQUEST_HUB_GET_PORT_STATUS, 0);
        if (k == 2) assert(control_done(ports[0][0].h, USB_TRANSFER_STATUS_COMPLETED, 0));
        remove_hub(0);
        drain();
        assert(ports[1][3].ready == 1 && !p4_pending_ports() && !p4_failed_ports());
        remove_hub(1);
    }
}

static void control_readback(void)
{
    port_test_t *p = ports[0], *q = p + 3;
    // 已生效的上電只送一次。一直沒上電或複查發現過流時隔離此口，不能枚舉。
    enum { APPLIED, NO_POWER, OVERCURRENT, MIXED_FAILURE };
    for (int k = APPLIED; k <= MIXED_FAILURE; k++) {
        power_mode = 1;
        create_hub(0);
        q->status.wPortStatus.PORT_CONNECTION = 1;
        expect_control(p, USB_B_REQUEST_HUB_GET_PORT_STATUS, 0);
        assert(control_done(p->h, USB_TRANSFER_STATUS_COMPLETED, 0));
        for (int i = 0; i < (k == NO_POWER ? 3 : 1); i++) {
            expect_control(p, USB_B_REQUEST_HUB_SET_PORT_FEATURE, USB_FEATURE_PORT_POWER);
            assert(control_done(p->h, USB_TRANSFER_STATUS_TIMED_OUT, 0));
            expect_control(p, USB_B_REQUEST_HUB_GET_PORT_STATUS, 0);
            p->status.wPortStatus.PORT_POWER = k == APPLIED;
            p->status.wPortStatus.PORT_CONNECTION = 1;
            p->status.wPortStatus.PORT_OVER_CURRENT = k == OVERCURRENT;
            assert(control_done(p->h, USB_TRANSFER_STATUS_COMPLETED, 0));
        }
        if (k == MIXED_FAILURE) {
            // 未生效、GET 短包、GET 錯誤交替，不能重開一輪無限重試。
            expect_control(p, USB_B_REQUEST_HUB_SET_PORT_FEATURE, USB_FEATURE_PORT_POWER);
            assert(control_done(p->h, USB_TRANSFER_STATUS_STALL, 0));
            expect_control(p, USB_B_REQUEST_HUB_GET_PORT_STATUS, 0);
            assert(control_done(p->h, USB_TRANSFER_STATUS_COMPLETED, 1));
            expect_control(p, USB_B_REQUEST_HUB_GET_PORT_STATUS, 0);
            assert(control_done(p->h, USB_TRANSFER_STATUS_ERROR, 0));
        }
        power_sets = 0;
        drain();
        assert(power_sets == 3 && p->ready == (k == APPLIED) && p->disables == (k != APPLIED));
        assert(q->ready && p4_hub_overcurrent() == (k == OVERCURRENT) && p4_failed_ports() == (k != APPLIED));
        remove_hub(0);
        assert(!p4_hub_overcurrent() && !p4_failed_ports());
    }
    power_mode = 0;
    // 五種變化逐一檢查，其他位不能冒充目標位。半途增加另一個變化也不能被吞掉。
    for (int feature = USB_FEATURE_C_PORT_CONNECTION; feature <= USB_FEATURE_C_PORT_RESET; feature++) {
        create_hub(0);
        drain();
        p->status.wPortStatus.PORT_CONNECTION = 1;
        p->status.wPortChange.val = 1u << (feature - USB_FEATURE_C_PORT_CONNECTION);
        change(p);
        plug(q, true);
        report_changes();
        expect_control(p, USB_B_REQUEST_HUB_GET_PORT_STATUS, 0);
        assert(control_done(p->h, USB_TRANSFER_STATUS_COMPLETED, 0));
        for (int i = 0; i < 2; i++) {
            expect_control(p, USB_B_REQUEST_HUB_CLEAR_FEATURE, feature);
            assert(control_done(p->h, USB_TRANSFER_STATUS_STALL, 0));
            expect_control(p, USB_B_REQUEST_HUB_GET_PORT_STATUS, 0);
            if (i) p->status.wPortChange.val = feature == USB_FEATURE_C_PORT_SUSPEND ? 2 : 4;
            assert(control_done(p->h, USB_TRANSFER_STATUS_COMPLETED, 0));
        }
        drain();
        assert(!p->status.wPortChange.val && p->ready == 1 && q->ready == 1 && !p4_failed_ports());
        remove_hub(0);
    }
    // 回收與複查交錯，覆蓋非鍵鼠、單口重試及原本在用的鍵盤斷開。
    enum { SKIP, TRANSIENT, DISCONNECT };
    for (int k = SKIP; k <= DISCONNECT; k++) for (int late = 0; late <= 1; late++) {
        create_hub(0);
        p->slow_free = late;
        p->skip = k == SKIP;
        p->transient = k == TRANSIENT;
        p->status.wPortStatus.PORT_CONNECTION = 1;
        if (k == DISCONNECT) {
            drain();
            assert(p->ready);
            p->bad_reads = 3;
            change(p);
            plug(q, true);
        } else q->status.wPortStatus.PORT_CONNECTION = 1;
        p->lost_disable_ack = true;
        drain();
        assert(!p->lost_disable_ack && p->disables == 1 && q->ready && q->resets == 2);
        assert(p->ready == (k == TRANSIENT) && p4_failed_ports() == (k == DISCONNECT));
        assert(!p4_pending_ports() && !late_recycle);
        remove_hub(0);
        assert(!p4_failed_ports());
    }
}

// 已經收到關口成功和關口回覆遺失兩條路都要能恢復。補查失敗時，只有確定關口後才能繼續。
static void probe_readback(void)
{
    enum { FOUND, COLD_AGAIN, UNREADABLE, NO_POWER, EMPTY_PORT, OVERLOAD, FIRST_POWER, BUSY_ACK };
    for (int k = FOUND; k <= BUSY_ACK; k++) for (int lost = 0; lost <= 1; lost++) {
        power_mode = 1;
        create_hub(0);
        port_test_t *p = ports[0], *q = p + 3;
        q->status.wPortStatus.PORT_CONNECTION = 1;
        for (int i = 0; i < 3; i++) {
            expect_control(p, USB_B_REQUEST_HUB_GET_PORT_STATUS, 0);
            assert(control_done(p->h, USB_TRANSFER_STATUS_ERROR, 0));
        }
        expect_control(p, USB_B_REQUEST_HUB_CLEAR_FEATURE, USB_FEATURE_PORT_ENABLE);
        assert(control_done(p->h, lost ? USB_TRANSFER_STATUS_STALL : USB_TRANSFER_STATUS_COMPLETED, 0));
        p->status.wPortStatus.PORT_OVER_CURRENT = k == OVERLOAD;
        p->status.wPortStatus.PORT_CONNECTION = k != EMPTY_PORT && k != FIRST_POWER;
        p->status.wPortStatus.PORT_POWER = k != NO_POWER && k != FIRST_POWER;
        attached_on_power = k == FIRST_POWER;
        if (k == EMPTY_PORT) p->status.wPortChange.val = 0xffe0; // 保留位不代表有待處理的變化
        if (k == UNREADABLE || k == BUSY_ACK) {
            const bool unsafe = lost || k == BUSY_ACK;
            for (int i = 0; i < 3; i++) {
                expect_control(p, USB_B_REQUEST_HUB_GET_PORT_STATUS, 0);
                p->status.wPortStatus.PORT_ENABLE = k == BUSY_ACK;
                usb_transfer_status_t result = k == BUSY_ACK ? USB_TRANSFER_STATUS_COMPLETED : USB_TRANSFER_STATUS_ERROR;
                assert(control_done(p->h, result, 0) == (!unsafe || i != 2));
                if (k == BUSY_ACK && i != 2) {
                    expect_control(p, USB_B_REQUEST_HUB_CLEAR_FEATURE, USB_FEATURE_PORT_ENABLE);
                    assert(control_done(p->h, USB_TRANSFER_STATUS_COMPLETED, 0));
                }
            }
            if (unsafe) {
                assert(!q->resets && !scheduled && p4_failed_ports() == 1);
                remove_hub(0);
                assert(!p4_pending_ports() && !p4_failed_ports());
                continue;
            }
        } else if (k == COLD_AGAIN) {
            expect_control(p, USB_B_REQUEST_HUB_GET_PORT_STATUS, 0);
            assert(control_done(p->h, USB_TRANSFER_STATUS_COMPLETED, 0));
            p->bad_reads = 3;  // 再一次斷訊，補查不能無限循環
        }
        drain();
        assert(q->ready && q->resets == 2);
        const bool ready = k == FOUND || k == FIRST_POWER;
        assert(p->ready == ready && p->disables == (k == COLD_AGAIN));
        assert(p4_failed_ports() == (!ready && k != EMPTY_PORT) && p4_hub_overcurrent() == (k == OVERLOAD));
        remove_hub(0);
        assert(!p4_pending_ports() && !p4_failed_ports() && !p4_hub_overcurrent());
    }
    power_mode = attached_on_power = 0;
}

// 整組已上電，首次複查仍像空口。穩定時間過後才有連接位，且沒有新的中斷或 C_CONNECTION。
static void late_attach_after_recheck(void)
{
    unsigned cases = 0;
    for (int lost = 0; lost <= 1; lost++) for (int slow = 0; slow <= 1; slow++)
    for (int no = 1; no < 4; no++) for (int delay = 0; delay <= 1; delay++) {
        create_hub_timed(0, delay ? 115 : 0);
        port_test_t *p = ports[0] + no;
        ports[0][0].status.wPortStatus.PORT_CONNECTION = 1;
        p->status.wPortStatus.PORT_LOW_SPEED = slow;
        p->bad_reads = 3;
        p->lost_disable_ack = lost;
        p->inject_at = 5; // 三次失敗、一次空口、等穩定後再讀
        p->inject_status = 1;
        elapsed = power_sets = 0;
        drain();
        assert(ports[0][0].ready == 1 && ports[0][0].resets == 2);
        assert(!p->inject_at && p->ready == 1 && p->resets == 2 && p->disables == 1);
        assert(!p4_pending_ports() && !p4_failed_ports() && power_sets == 1);
        // 第一口已連接，待查口在上電後才出現，後者要完整等待並複查。
        assert(elapsed == 4 * (delay ? 230 : 100) + !delay + 101 + 4 * 110 + 3 * 10);
        remove_hub(0);
        cases++;
    }
    printf("P4 關口複查後延遲接入通過 %u 組\n", cases);
}

static void interrupt_endpoint(void)
{
    const uint16_t sizes[] = {0, 1, 4, 8, 16, 32, 64, 65, 0xffff};
    for (size_t i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
        irq_packet_size = sizes[i];
        if (!irq_packet_size || irq_packet_size > 64) {
            assert(ext_hub_new_dev(1) == ESP_ERR_NOT_SUPPORTED && !hub_scheduled);
            continue;
        }
        create_hub(0);
        drain();
        usbh_ep_handle_t ep = parents[0]->constant.ep_in_hdl;
        assert(ep->pending && ep->pending->transfer.data_buffer_size == irq_packet_size);
        port_test_t *p = &ports[0][3];
        for (int connect = 1; connect >= 0; connect--) {
            finish_irq(ep, USB_TRANSFER_STATUS_ERROR, 0);
            process_hub();
            finish_irq(ep, USB_TRANSFER_STATUS_STALL, 0);
            process_hub();
            assert(!ep->halted && ep->pending && !p4_pending_ports());
            p->status.wPortStatus.PORT_CONNECTION = connect;
            p->status.wPortStatus.PORT_ENABLE = 0;
            p->status.wPortChange.C_PORT_CONNECTION = 1;
            finish_irq(ep, USB_TRANSFER_STATUS_COMPLETED, 1 << 4);
            memset(ep->done->transfer.data_buffer + 1, 0xff, irq_packet_size - 1);
            ep->done->transfer.actual_num_bytes = irq_packet_size;
            process_hub();
            assert(p4_pending_ports() == 1);
            drain();
            assert(p->ready == connect && ep->pending);
        }
        remove_hub(0);
    }
    irq_packet_size = 1;
    // 三次錯誤才交回 Hub 的釋放流程。重啟中斷本身若失敗也不能讓整板斷言。
    for (int failure = 0; failure < 2; failure++) {
        create_hub(0);
        drain();
        unsigned old = frees;
        if (failure) {
            fail_arm = true;
            change(&ports[0][0]);
            drain();
            process_hub();
            fail_arm = false;
        } else {
            for (int i = 0; i < 3; i++) {
                assert(frees == old);
                finish_irq(parents[0]->constant.ep_in_hdl, USB_TRANSFER_STATUS_ERROR, 0);
                process_hub();
            }
        }
        assert(frees == old + 1 && !p4_pending_ports());
        parents[0] = NULL;
    }
}

static void hub_notice(uint8_t bitmap)
{
    finish_irq(parents[0]->constant.ep_in_hdl, USB_TRANSFER_STATUS_COMPLETED, bitmap | 1);
    process_hub();
    assert(!p4_pending_ports() && !parents[0]->constant.ep_in_hdl->pending);
}

static void hub_reply(int clear, usb_transfer_status_t result, int missing, int status, int change_bits)
{
    ext_hub_dev_t *h = parents[0];
    assert(h->single_thread.stage == EXT_HUB_STAGE_CHECK_HUB_STATUS);
    urb_t *urb = h->constant.ctrl_urb;
    const usb_setup_packet_t *setup = (void *)urb->transfer.data_buffer;
    assert(!setup->wIndex && !h->constant.ep_in_hdl->pending && !p4_pending_ports());
    if (clear < 0) {
        assert(setup->bmRequestType == 0xa0 && !setup->bRequest && !setup->wValue && setup->wLength == 4);
        usb_hub_status_t response = {.wHubStatus.val = status, .wHubChange.val = change_bits};
        memcpy(urb->transfer.data_buffer + sizeof(*setup), &response, sizeof response);
    } else {
        assert(setup->bmRequestType == 0x20 && setup->bRequest == 1 && setup->wValue == clear && !setup->wLength);
    }
    finish_control(urb, result, missing);
    process_hub();
}

static void hub_changes(void)
{
    create_hub(0);
    create_hub(1);
    port_test_t *p = ports[0];
    ports[1][0].status.wPortStatus.PORT_CONNECTION = 1;
    drain();
    unsigned before = arms;
    // 同一筆中斷包含整座 Hub 和第 4 口。先處理兩個 Hub 變化，再查第 4 口。
    p[3].status.wPortStatus.PORT_CONNECTION = 1;
    p[3].status.wPortChange.C_PORT_CONNECTION = 1;
    hub_notice(1 << 4);
    hub_reply(-1, USB_TRANSFER_STATUS_COMPLETED, 1, 2, 3);  // 短包的過流位不能採信
    assert(!p4_hub_overcurrent());
    hub_reply(-1, USB_TRANSFER_STATUS_COMPLETED, 0, 1, 0xffff);
    hub_reply(0, USB_TRANSFER_STATUS_STALL, 0, 0, 0);
    hub_reply(0, USB_TRANSFER_STATUS_COMPLETED, 0, 0, 0);
    hub_reply(1, USB_TRANSFER_STATUS_COMPLETED, 0, 0, 0);
    assert(p4_pending_ports() == 1 && arms == before);
    drain();
    assert(p[3].ready && p[3].resets == 2 && arms == before + 1);
    // 整座過流，另一座的鍵盤必須維持可用。解除時第 2 口仍單獨過流。
    hub_notice(0);
    hub_reply(-1, USB_TRANSFER_STATUS_COMPLETED, 0, 2, 2);
    hub_reply(1, USB_TRANSFER_STATUS_COMPLETED, 0, 0, 0);
    assert(p4_hub_overcurrent() && p4_pending_ports() == 4);
    drain();
    assert(!p[3].ready && p4_failed_ports() == 4 && ports[1][0].ready && ports[1][0].resets == 2);
    p[1].status.wPortStatus.PORT_OVER_CURRENT = 1;
    hub_notice(0);
    hub_reply(-1, USB_TRANSFER_STATUS_COMPLETED, 0, 0, 2);
    hub_reply(1, USB_TRANSFER_STATUS_COMPLETED, 0, 0, 0);
    drain();
    assert(p4_hub_overcurrent() && p4_failed_ports() == 1 && p[3].ready && p[3].resets == 4);
    p[1].status.wPortStatus.PORT_OVER_CURRENT = 0;
    p[1].status.wPortChange.C_PORT_OVER_CURRENT = 1;
    change(&p[1]);
    drain();
    assert(!p4_hub_overcurrent() && !p4_failed_ports());
    // 拒絕 Hub GET_STATUS 時不能丟掉同一筆中斷的埠變化。只有 Hub 變化則只重啟一次。
    p[3].status.wPortStatus.PORT_ENABLE = p[3].status.wPortStatus.PORT_CONNECTION = 0;
    p[3].status.wPortChange.C_PORT_CONNECTION = 1;
    hub_notice(1 << 4);
    for (int i = 0; i < 3; i++) hub_reply(-1, USB_TRANSFER_STATUS_STALL, 0, 0, 0);
    drain();
    assert(!p[3].ready && !p4_pending_ports());
    before = arms;
    hub_notice(0);
    hub_reply(-1, USB_TRANSFER_STATUS_COMPLETED, 0, 0, 0);
    assert(arms == before + 1);
    hub_notice(0);
    hub_reply(-1, USB_TRANSFER_STATUS_COMPLETED, 0, 2, 2);
    remove_hub(0); // 還在清變化時整座拔掉
    assert(!p4_hub_overcurrent() && !p4_pending_ports() && !p4_failed_ports());
    remove_hub(1);
}

static void port_changes(void)
{
    port_test_t *a = ports[0], *b = a + 1, *c = a + 2, *d = a + 3;
    create_hub(0);
    a->sticky = true;
    a->status.wPortChange.C_PORT_CONNECTION = 1;
    b->status.wPortChange.val = 0xffff; // 同一包含所有標準變化和保留位
    b->status.wPortStatus.PORT_CONNECTION = 1;
    c->status.wPortStatus.PORT_CONNECTION = c->status.wPortStatus.PORT_OVER_CURRENT = 1;
    c->status.wPortChange.C_PORT_OVER_CURRENT = 1;
    d->status.wPortStatus.PORT_CONNECTION = 1;
    drain();
    assert(a->disables == 1 && !a->ready && b->ready && b->status.wPortChange.val == 0xffe0);
    assert(c->disables == 1 && !c->resets && !c->ready && d->ready);
    assert(p4_hub_overcurrent() && p4_failed_ports() == 2);
    // 解除過流時，沒有新的 C_CONNECTION 也應重新辨識。
    c->status.wPortStatus.PORT_OVER_CURRENT = 0;
    c->status.wPortChange.C_PORT_OVER_CURRENT = 1;
    change(c);
    drain();
    assert(!p4_hub_overcurrent() && p4_failed_ports() == 1 && c->ready && c->resets == 2);
    a->sticky = false;
    plug(a, true);
    drain();
    assert(a->ready && !p4_failed_ports());
    // 拔出和恢復同時發生，EP0 較晚歸還。保留位不應觸發回收斷言。
    b->slow_free = true;
    plug(b, false);
    b->status.wPortChange.C_PORT_SUSPEND = 1;
    drain();
    assert(!b->ready && b->status.wPortChange.val == 0xffe0);
    create_hub(1);
    for (int i = 0; i < 2; i++) {
        port_test_t *p = &ports[i][0];
        p->slow_free = true;
        p->status.wPortStatus.PORT_OVER_CURRENT = 1;
        p->status.wPortChange.C_PORT_OVER_CURRENT = 1;
        if (i == 0) change(p);
    }
    drain();
    assert(!a->ready && d->ready && d->resets == 2 && p4_failed_ports() == 2 && p4_hub_overcurrent());
    remove_hub(0);
    assert(p4_hub_overcurrent() && p4_failed_ports() == 1);
    remove_hub(1);
    assert(!p4_hub_overcurrent() && !p4_failed_ports());
}

// 停用舊設備時碰上換插，只設定 Hub 真正能回傳的連接、速度與變化位。
static void on_disable_change(port_test_t *p)
{
    if (p->skip) {
        p->status.wPortStatus.PORT_LOW_SPEED ^= 1;
        p->skip = false;
    } else if (p->disables % 3) {
        return;
    }
    p->status.wPortChange.C_PORT_CONNECTION = 1;
    p->no_ep0 = false;
}

// 冷啟動的內建讀卡器仍只開一次。熱插略過時若有變化且供電正常，
// 即使同速換入也只補查一次，另一口不能重新啟動。
enum swap_case { SKIP_ONLY, COLD_READER, HOT_READER, HOT_REPLACE, LOST_ACK, SKIP_OVER, SKIP_POWER_OFF };
static enum swap_case change_on_skip;
static void skipped_device_changed(port_test_t *p)
{
    if (p->disables != 1 || change_on_skip == SKIP_ONLY) return;
    p->status.wPortChange.C_PORT_CONNECTION = 1;
    if (change_on_skip == HOT_REPLACE || change_on_skip == LOST_ACK) p->skip = false;
    if (change_on_skip == LOST_ACK) p->lost_disable_ack = true;
    if (change_on_skip == SKIP_OVER) p->status.wPortStatus.PORT_OVER_CURRENT = 1;
    if (change_on_skip == SKIP_POWER_OFF) p->status.wPortStatus.PORT_POWER = 0;
}

static void replace_skipped_device(void)
{
    unsigned cases = 0;
    for (change_on_skip = SKIP_ONLY; change_on_skip <= SKIP_POWER_OFF; change_on_skip++)
    for (int i = 0; i < 4; i++) for (int slow = 0; slow < 2; slow++) for (int ls = 0; ls < 2; ls++) {
        create_hub(0);
        port_test_t *p = &ports[0][i], *peer = &ports[0][3-i];
        peer->status.wPortStatus.PORT_CONNECTION = 1;
        if (change_on_skip != COLD_READER) {
            drain();
            assert(peer->ready == 1 && peer->resets == 2);
            plug(p, true);
        } else p->status.wPortStatus.PORT_CONNECTION = 1;
        p->status.wPortStatus.PORT_LOW_SPEED = ls;
        p->skip = true;
        p->slow_free = slow;
        p->echo_connection = change_on_skip == COLD_READER || change_on_skip == HOT_READER;
        disable_hook = skipped_device_changed;
        drain();
        disable_hook = NULL;
        bool swapped = change_on_skip == HOT_REPLACE || change_on_skip == LOST_ACK;
        assert(p->ready == swapped && !p->lost_disable_ack);
        assert(p->resets == (swapped || change_on_skip == HOT_READER ? 4 : 2));
        assert(p->disables == (change_on_skip == HOT_READER ? 2 : 1));
        assert(peer->ready == 1 && peer->resets == 2 && !peer->disables);
        assert(!p4_pending_ports() && !late_recycle);
        assert(p4_failed_ports() == (change_on_skip == SKIP_OVER));
        assert(p4_hub_overcurrent() == (change_on_skip == SKIP_OVER));
        remove_hub(0);
        assert(!p4_hub_overcurrent() && !p4_failed_ports());
        cases++;
    }
    assert(cases == 112);
    printf("P4 同速換插與內建讀卡器重報通過 %u 組\n", cases);
}


static void replace_during_disable(void)
{
    enum { SKIP, THIRD, NO_EP0, REPEAT, ECHO, EMPTY, RESET_EMPTY, RESET_NEW, N };
    unsigned cases = 0;
    for (int i = 0; i < 4; i++) for (int slow = 0; slow < 2; slow++)
    for (int ls = 0; ls < 2; ls++) for (int k = 0; k < N; k++) {
        create_hub(0);
        port_test_t *p = &ports[0][i], *peer = &ports[0][3-i];
        peer->status.wPortStatus.PORT_CONNECTION = 1;
        drain();
        p->slow_free = slow;
        p->status.wPortStatus.PORT_LOW_SPEED = ls;
        plug(p, true);
        if (k < EMPTY) {
            p->skip = k == SKIP;
            p->transient = k == THIRD ? 3 : 0;
            p->no_ep0 = k == NO_EP0;
            p->enum_error = k == REPEAT || k == ECHO;
            p->echo_connection = k == ECHO;
            disable_hook = on_disable_change;
            drain();
            disable_hook = NULL;
            if (k == REPEAT || k == ECHO) {
                // 每次都回報，維持三次上限。僅最後一次回報，最多再給一輪。
                assert(!p->ready && p->disables == (k == ECHO ? 3 : 6) && p4_failed_ports() == 1);
            } else {
                assert(p->ready == 1 && p->disables == (k == SKIP ? 1 : 3) && !p4_failed_ports());
            }
        } else {
            if (k == EMPTY) {
                p->skip = true;
                drain();
                assert(!p->ready && p->disables == 1);
                p->skip = false;
                plug(p, false);
                report_changes();
            } else {
                // 第二次重置已送出，舊設備還持有 EP0。
                report_changes();
                for (int steps = 0; !event_port; steps++) {
                    assert(steps < 30);
                    process_pending();
                    if (request_port) reply();
                }
                assert(event_port == p->h && event == EXT_PORT_CONNECTED);
                event_port = NULL;
                assert(port_reset(p->h) == ESP_OK);
                process_pending();
                assert(request_port == p->h && request.control.feature == USB_FEATURE_PORT_RESET);
                reply();
                p->status.wPortStatus.PORT_ENABLE = 0;
                p->status.wPortStatus.PORT_CONNECTION = k == RESET_NEW;
                p->status.wPortChange.C_PORT_CONNECTION = 1;
            }
            process_pending();
            assert(request_port == p->h && request.control.req == USB_B_REQUEST_HUB_GET_PORT_STATUS);
            reply();
            process_pending();
            assert(request_port == p->h && request.control.feature == USB_FEATURE_C_PORT_CONNECTION);
            if (k != EMPTY) {
                assert(event_port == p->h && event == EXT_PORT_DISCONNECTED && p->h->flags.waiting_recycle);
                event_port = NULL;
                if (slow) late_recycle = p->h;
                else assert(port_recycle(p->h) == ESP_OK);
            }
            // 清拔出通知時又插入，不會再收到獨立中斷。回讀的連接位必須生效。
            p->status.wPortStatus.PORT_CONNECTION = 1;
            reply();
            assert(!p->status.wPortChange.C_PORT_CONNECTION && p->resets == 2);
            unsigned start = elapsed;
            drain();
            assert(elapsed - start >= 101 && p->ready == 1 && p->resets == 4 && !p4_failed_ports());
        }
        assert(!p4_pending_ports() && peer->ready == 1 && peer->resets == 2 && !peer->disables);
        remove_hub(0);
        cases++;
    }
    printf("P4 停用與重置時換插、重複通知與回收先後通過 %u 組\n", cases);
}


// 在每次 GET_STATUS 前改變連接、啟用、暫停、過流和重置位。包含互相矛盾的回覆。
// 第 4 口必須仍能工作，且第 1 口在訊號恢復、實際拔插後能再次枚舉。
static void status_sweep(void)
{
    unsigned cases = 0;
    for (unsigned mode = 0; mode < 4; mode++) {
        for (unsigned at = 1; at <= 32; at++) {
            for (unsigned bits = 0; bits < 1024; bits++) {
                create_hub(0);
                port_test_t *p = ports[0];
                p->status.wPortStatus.PORT_CONNECTION = 1;
                p->status.wPortChange.C_PORT_CONNECTION = mode >> 1;
                p->status.wPortStatus.PORT_POWER = mode & 1;
                p->slow_free = p->transient = mode >> 1;
                p->missing_change = p->fail = mode & 1;
                p->echo_connection = true;
                p->inject_at = at;
                p->inject_change = bits & 31;
                p->inject_status = bits >> 5;
                p[3].status.wPortStatus.PORT_CONNECTION = 1;
                drain();
                assert(p[3].ready == 1 && !p4_pending_ports());
                if (p->inject_at) {
                    assert(!bits); // 此情境的正常辨識已沒有下一筆 GET_STATUS
                    remove_hub(0);
                    break;
                }
                p->status.wPortStatus.PORT_RESET = p->status.wPortStatus.PORT_SUSPEND = 0;
                if (p->status.wPortStatus.PORT_OVER_CURRENT) {
                    p->status.wPortStatus.PORT_OVER_CURRENT = 0;
                    p->status.wPortChange.C_PORT_OVER_CURRENT = 1;
                }
                p->transient = p->fail = 0;
                plug(p, false);
                drain();
                assert(!p->ready && !p4_hub_overcurrent() && !p4_failed_ports());
                plug(p, true);
                drain();
                assert(p->ready && p[3].ready == 1 && !p4_failed_ports());
                remove_hub(0);
                assert(!p4_pending_ports() && !p4_failed_ports() && !p4_hub_overcurrent());
                cases++;
            }
            if (ports[0][0].inject_at) break;
        }
    }
    assert(cases >= 4 * 4 * 1024);
    printf("P4 下游狀態回覆組合通過 %u 組\n", cases);
}

int main(void)
{
    ext_hub_config_t hc = {.port_driver = &mock, .proc_req_cb = hub_cb};
    assert(ext_hub_install(&hc) == ESP_OK);
    bitmap();
    ext_port_driver_config_t cfg = {.proc_req_cb = process_cb, .event_cb = event_cb, .hub_request_cb = request_cb};
    assert(ext_port_install(&cfg) == ESP_OK);
    p_ext_hub_driver->constant.port_driver = ext_port_get_driver();
    cold_power_modes();
    pair_ports();
    ls_descriptor_retry();
    attach_before_first_reset();
    early_reset_response();
    slow_reset_recovery();
    detach_while_recycling();
    detach_with_completions();
    detach_at_attach_check();
    setup_failure();
    descriptor_retries();
    control_errors();
    disable_readback();
    probe_readback();
    late_attach_after_recheck();
    control_readback();
    interrupt_endpoint();
    hub_changes();
    port_changes();
    replace_during_disable();
    replace_skipped_device();
    status_sweep();
    for (int i = 0; i < 4; i++) for (int change = 0; change <= 1; change++) {
        create_hub_timed(0, i == 3 ? 115 : 0);
        port_test_t *p = &ports[0][i];
        p->status.wPortStatus.PORT_CONNECTION = 1;
        p->status.wPortChange.C_PORT_CONNECTION = change;
        p->status.wPortStatus.PORT_LOW_SPEED = 1;
        p->missing_change = !change;
        elapsed = power_sets = 0;
        drain();
        assert(power_sets == 1);
        assert(p->ready == 1 && p->resets == 2 && !p4_failed_ports());
        assert(elapsed == 4 * (i == 3 ? 230 : 100) + (i != 3) + 2 * (100 + 10));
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
    assert(!power_sets && p4_failed_ports() == 2 && ports[0][3].ready == 1);
    assert(ports[0][0].resets == 3 && ports[0][1].resets == 6); // 無 EP0 只走第一次 Reset，ENUM 失敗走兩次
    assert(ports[0][2].resets == 2 && ports[0][3].resets == 2); // 讀卡器不重試
    ports[0][0].no_ep0 = false;
    plug(&ports[0][0], true);             // 關口流程結束後的真正拔插，重新給機會
    drain();
    assert(ports[0][0].ready && ports[0][0].resets == 5 && p4_failed_ports() == 1);
    port_test_t *swap = &ports[0][3];
    swap->slow_free = true;
    swap->status.wPortChange.C_PORT_CONNECTION = 1;   // 快速拔插，取狀態時連接與啟用位已恢復
    change(swap);
    drain();
    assert(swap->ready == 1 && swap->resets == 4);
    remove_hub(0);
    assert(!p4_failed_ports());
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
        assert(p->ready && p->resets == 6 && !p4_failed_ports());
        assert(ports[0][0].ready && ports[0][0].resets == 2);
        plug(p, false);
        drain();
    }
    port_test_t *gone = &ports[0][1];
    gone->unplug_on_disable = true;
    gone->transient = 1;
    plug(gone, true);
    drain();
    assert(!gone->ready && gone->resets == 8 && !p4_failed_ports());
    plug(gone, true);
    drain();
    assert(gone->ready && gone->resets == 10 && !p4_failed_ports());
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
    report_changes();
    assert(p4_skip_port(&hub[1], 2) && !p4_skip_port(&hub[1], 4));
    drain();
    assert(ports[0][0].ready == 1 && ports[0][0].resets == 4 && ports[0][3].ready == 1);
    assert(ports[0][2].resets == 4 && p4_failed_ports() == 2);
    plug(&ports[0][1], false);
    drain();
    assert(p4_failed_ports() == 1);
    remove_hub(0);
    assert(!p4_failed_ports());
    ports[1][0].stuck = true;
    plug(&ports[1][0], true);
    plug(&ports[1][3], true);
    drain();
    assert(ports[1][0].resets == 3 && ports[1][0].disables == 1 && p4_failed_ports() == 1 && ports[1][3].ready == 1);
    remove_hub(1);
    assert(!p4_failed_ports() && !p4_pending_ports());
    assert(ext_hub_uninstall() == ESP_OK);
    assert(ext_port_uninstall() == ESP_OK);
    puts("P4 IDF 下游口模擬通過（4 口、整組上電、重置、雙 Hub、拔插、子裝置回收、控制傳輸錯誤、關口複查、首次上電、短包、過流）");
}
