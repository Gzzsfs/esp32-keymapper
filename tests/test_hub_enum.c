// 使用這版 IDF 完整的 enum.c，替換排程及 USBH 傳輸。驗證從第一次 GET_DESCRIPTOR 到 SET_CONFIGURATION。
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CONFIG_USB_HOST_CONTROL_TRANSFER_MAX_SIZE 1024
#define CONFIG_USB_HOST_SET_ADDR_RECOVERY_MS 10
#define ESP_STATIC_ASSERT _Static_assert
#define ESP_ERROR_CHECK(expr) assert((expr) == ESP_OK)
#define ESP_LOGD(tag, ...) do { if (0) printf(__VA_ARGS__); } while (0)
#define ESP_LOGI ESP_LOGD
#define ESP_LOGV ESP_LOGD
#define ESP_LOGW ESP_LOGD
#define ESP_LOGE ESP_LOGD
#define ESP_LOG_BUFFER_HEXDUMP(...) ((void)0)
#define heap_caps_calloc(n, size, caps) calloc(n, size)
#define heap_caps_free free
#define unlikely(x) (x)
#define pdMS_TO_TICKS(ms) (ms)
static unsigned read_wait;
static void vTaskDelay(unsigned ticks)
{
    if (ticks == CONFIG_USB_HOST_SET_ADDR_RECOVERY_MS) return;
    assert(ticks == 20 || ticks == 60);
    read_wait += ticks;
}
typedef void *hcd_port_handle_t;
typedef int esp_err_t;
enum { ESP_FAIL = -1, ESP_OK, ESP_ERR_INVALID_ARG, ESP_ERR_INVALID_STATE, ESP_ERR_NO_MEM,
       ESP_ERR_INVALID_RESPONSE, ESP_ERR_NOT_SUPPORTED, ESP_ERR_INVALID_SIZE, ESP_ERR_NOT_FOUND };
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#include "enum.c"
#pragma GCC diagnostic pop

struct usb_device_handle_s { uint8_t addr; };
static struct usb_device_handle_s device, parent = {42};
static usb_device_desc_t desc;
static urb_t *waiting;
static bool opened, locked, pending, resetting, child;
static unsigned started, canceled, complete, configured, strings, resets, saved;
static usb_speed_t speed;
static unsigned short_errors, addressed_short, queried;
static bool use_address;
bool p4_ls_address_first(const void *h, uint8_t port)
{
    assert(child && speed == USB_SPEED_LOW && h == &parent && port == 2 && !device.addr && !queried++);
    return use_address;
}
void p4_ls_short_failed(const void *h, uint8_t port)
{
    assert(child && speed == USB_SPEED_LOW && h == &parent && port == 2 && !device.addr && !short_errors++);
}

urb_t *urb_alloc(size_t size, int iso)
{
    assert(!iso);
    urb_t init = {.transfer = {.data_buffer = calloc(1, size), .data_buffer_size = size}};
    return memcpy(malloc(sizeof init), &init, sizeof init);
}
void urb_free(urb_t *u)
{
    assert(!waiting && !u->usb_host_inflight);
    free(u->transfer.data_buffer);
    free(u);
}
esp_err_t usbh_devs_open(uint8_t addr, usb_device_handle_t *h)
{
    if (addr) return ESP_ERR_NOT_FOUND;
    assert(!opened);
    *h = &device;
    opened = true;
    return ESP_OK;
}
esp_err_t usbh_dev_close(usb_device_handle_t d)
{
    assert(opened && !locked && d == &device);
    opened = false;
    return ESP_OK;
}
esp_err_t usbh_dev_enum_lock(usb_device_handle_t d)
{
    assert(d == &device && opened && !locked);
    locked = true;
    return ESP_OK;
}
esp_err_t usbh_dev_enum_unlock(usb_device_handle_t d)
{
    assert(d == &device && opened && locked && !waiting);
    locked = false;
    return ESP_OK;
}
esp_err_t usbh_dev_get_info(usb_device_handle_t d, usb_device_info_t *info)
{
    assert(d == &device);
    *info = (usb_device_info_t){.speed = speed, .parent = {.dev_hdl = child ? &parent : NULL, .port_num = child ? 2 : 0}};
    return ESP_OK;
}
esp_err_t usbh_dev_get_addr(usb_device_handle_t d, uint8_t *out)
{
    *out = d->addr;
    return ESP_OK;
}
esp_err_t usbh_dev_set_addr(usb_device_handle_t d, uint8_t addr)
{
    assert(d == &device && addr && !device.addr && resets == (use_address && queried ? 0 : 1));
    device.addr = addr;
    return ESP_OK;
}
esp_err_t usbh_dev_set_ep0_mps(usb_device_handle_t d, uint16_t mps)
{
    assert(d == &device && !d->addr && mps == desc.bMaxPacketSize0);
    return ESP_OK;
}
esp_err_t usbh_dev_set_desc(usb_device_handle_t d, const usb_device_desc_t *dd)
{
    assert(d == &device && !memcmp(dd, &desc, sizeof desc));
    return ESP_OK;
}
esp_err_t usbh_dev_get_desc(usb_device_handle_t d, const usb_device_desc_t **dd)
{
    assert(d == &device);
    *dd = &desc;
    return ESP_OK;
}
esp_err_t usbh_dev_set_config_desc(usb_device_handle_t d, const usb_config_desc_t *cfg)
{
    assert(d == &device && cfg->bConfigurationValue == 1);
    return ESP_OK;
}
esp_err_t usbh_dev_set_str_desc(usb_device_handle_t d, const usb_str_desc_t *str, int index)
{
    assert(d == &device && str->bLength == 4 && index >= 0 && index < 3);
    saved++;
    return ESP_OK;
}
esp_err_t usbh_dev_submit_ctrl_urb(usb_device_handle_t d, urb_t *u)
{
    assert(d == &device && opened && locked && !waiting && !u->usb_host_inflight);
    u->usb_host_inflight = true;
    waiting = u;
    return ESP_OK;
}
static bool request(usb_proc_req_source_t src, bool isr, void *arg)
{
    assert(src == USB_PROC_REQ_SOURCE_ENUM && !isr && !arg);
    pending = true;
    return false;
}
static void notify(enum_event_data_t *e, void *arg)
{
    assert(!arg);
    switch (e->event) {
    case ENUM_EVENT_STARTED: started++; break;
    case ENUM_EVENT_RESET_REQUIRED: assert(!resetting); resetting = true; break;
    case ENUM_EVENT_COMPLETED: complete++; break;
    case ENUM_EVENT_CANCELED: canceled++; break;
    default: abort();
    }
}

enum fault { CLEAN, STALL, SHORT, WRONG, REMOVED, ABORTED, NO_REPLY, BUS_ERROR, BAD_CONFIG, BAD_DEVICE, BAD_SET, BAD_MPS, BAD_LEN, CHANGED, NO_CONFIG };
// 裝置與配置描述符在類別驅動開始前就可能失敗。記下收到的實際請求，逐次回覆。
static enum_stage_t inject_at;
static usb_transfer_status_t injected;
static unsigned fail_first, attempts, initial_count, assigned;
static uint8_t initial_lengths[3];
static bool cancel_retry;
static void reply(enum fault fault, int index, int full)
{
    usb_transfer_t *t = &waiting->transfer;
    const usb_setup_packet_t *r = (const void *)t->data_buffer;
    uint8_t *body = t->data_buffer + sizeof(*r);
    unsigned n = r->wLength;
    assert(n + sizeof(*r) <= (size_t)t->num_bytes && t->num_bytes <= (int)t->data_buffer_size);
    t->status = USB_TRANSFER_STATUS_COMPLETED;
    if (r->bRequest == 6) { // GET_DESCRIPTOR
        if (r->wValue == 0x0100) {
            if (!device.addr) {
                assert(n == 8 || n == 64);
                assert(initial_count < sizeof initial_lengths);
                initial_lengths[initial_count++] = n;
                if (n == 64) {
                    assert(!child && speed == USB_SPEED_FULL);
                    n = sizeof desc;
                }
            } else if (n == 8) {
                assert(use_address && queried && assigned == 1 && !initial_count && !addressed_short++);
            } else {
                assert(n == sizeof desc && addressed_short == (use_address && queried));
            }
            memcpy(body, &desc, n);
            if (n == 8 && fault == BAD_MPS) body[7] = 64;
            if (n == 8 && fault == BAD_LEN) body[0] = 8;
            if (n == sizeof desc && fault == CHANGED) body[2] ^= 1;
            if (n == sizeof desc && fault == NO_CONFIG) body[17] = 0;
            if (fault == BAD_DEVICE) t->status = USB_TRANSFER_STATUS_STALL;
        } else if (r->wValue == 0x0200) {
            const uint8_t cfg[] = {9,2,25,0,1,1,0,0x80,10, 9,4,0,0,1,desc.bDeviceClass ? 9 : 3,0,0,0, 7,5,0x81,3,8,0,10};
            assert(n == 8 || n == sizeof cfg);
            memcpy(body, cfg, n);
            if (fault == BAD_CONFIG && n == sizeof cfg) t->status = USB_TRANSFER_STATUS_STALL;
        } else {
            assert((r->wValue >> 8) == 3 && (n == 2 || n == 4));
            int which = r->wValue & 255;
            assert(which <= 3 && (!which || which == desc.iManufacturer || which == desc.iProduct || which == desc.iSerialNumber));
            const uint8_t good[] = {4,3,which ? 'X' : 9, which ? 0 : 4};
            memcpy(body, good, n);
            if (which) strings |= 1u << (which - 1);
            if (index == which && (n == 4) == full) {
                switch (fault) {
                case STALL: t->status = USB_TRANSFER_STATUS_STALL; break;
                case SHORT: n--; break;
                case WRONG: assert(n == 2); body[1] = 0; break;
                case REMOVED: t->status = USB_TRANSFER_STATUS_NO_DEVICE; break;
                case ABORTED: t->status = USB_TRANSFER_STATUS_CANCELED; break;
                case NO_REPLY: t->status = USB_TRANSFER_STATUS_TIMED_OUT; break;
                case BUS_ERROR: t->status = USB_TRANSFER_STATUS_ERROR; break;
                default: break;
                }
            }
        }
    } else if (r->bRequest == 9) { // SET_CONFIGURATION
        assert(!n && r->wValue == 1 && device.addr);
        configured++;
        if (fault == BAD_SET) t->status = USB_TRANSFER_STATUS_STALL;
    } else {
        assert(r->bRequest == 5 && !n && r->wValue && !device.addr);
        assigned++;
    }
    if (p_enum_driver->single_thread.stage == inject_at && ++attempts <= fail_first) {
        t->status = injected;
        if (injected == USB_TRANSFER_STATUS_COMPLETED) {
            // 即使 64 位元組請求有舊資料，只有七個新位元組也不能取用 MPS。
            assert(n >= 8);
            n = 7;
        }
    }
    t->actual_num_bytes = t->status == USB_TRANSFER_STATUS_COMPLETED ? (int)(n + sizeof(*r)) : 0;
    waiting->usb_host_inflight = false;
    waiting = NULL;
    t->callback(t);
}

static void one(int kind, unsigned mask, enum fault f, int index, int full)
{
    child = kind >= 2 && kind != 5;
    speed = kind == 3 || kind == 5 ? USB_SPEED_LOW : USB_SPEED_FULL;
    desc = (usb_device_desc_t){.bLength = sizeof desc, .bDescriptorType = 1,
        .bDeviceClass = (kind == 1 || kind == 4) ? USB_CLASS_HUB : 0, .bMaxPacketSize0 = speed == USB_SPEED_LOW ? 8 : 64,
        .bNumConfigurations = 1, .iManufacturer = (mask & 1) ? 1 : 0,
        .iProduct = (mask & 2) ? 2 : 0, .iSerialNumber = (mask & 4) ? 3 : 0};
    started = canceled = complete = configured = strings = resets = saved = device.addr = 0;
    read_wait = initial_count = assigned = attempts = 0;
    queried = short_errors = addressed_short = 0;
    assert(enum_start(7) == ESP_OK);
    for (int step = 0; pending || resetting || waiting; step++) {
        assert(step < 128);
        if (pending) {
            pending = false;
            if (cancel_retry && read_wait && p_enum_driver->single_thread.stage == ENUM_STAGE_GET_SHORT_DEV_DESC) {
                assert(enum_cancel(7) == ESP_OK);
            }
            assert(enum_process() == ESP_OK);
        } else if (resetting) {
            resetting = false;
            resets++;
            assert(enum_proceed(7) == ESP_OK);
        } else reply(f, index, full);
    }
    assert(started == 1 && complete + canceled == 1 && !waiting && !opened && !locked);
    assert(p_enum_driver->single_thread.stage == ENUM_STAGE_IDLE);
}

int main(void)
{
    enum_config_t cfg = {.proc_req_cb = request, .enum_event_cb = notify};
    void *client = NULL;
    assert(enum_install(&cfg, &client) == ESP_OK);
    unsigned total = 0, recovered = 0, stops = 0;
    // 直插普通設備、空 Hub、Hub 後全速及低速鍵鼠、第二層 Hub。
    for (int kind = 0; kind < 5; kind++)
    for (unsigned mask = 0; mask < 8; mask++)
    for (int f = CLEAN; f <= BAD_SET; f++)
    for (int i = 0; i <= 3; i++)
    for (int full = 0; full <= 1; full++) {
        if ((f == CLEAN || f >= BAD_CONFIG) && (i || full)) continue;
        if ((i && !(mask & (1u << (i-1)))) || (f == WRONG && full)) continue;
        bool skip_next = (i == 1 && !(mask & 2)) || (i == 2 && !(mask & 4));
        // 專測最容易被誤放行的路徑。拔出／取消後不應補送任何請求。
        if (f >= REMOVED && f <= BUS_ERROR && !skip_next) continue;
        one(kind, mask, f, i, full);
        total++;
        if (f >= BAD_CONFIG || (skip_next && (!kind || f > WRONG))) {
            assert(canceled == 1 && configured == (f == BAD_SET));
            stops++;
            continue;
        }
        assert(complete == 1 && configured == 1 && resets == 1);
        if (f == CLEAN) {
            assert(strings == mask && saved == (unsigned)__builtin_popcount(mask));
        } else if (!i) {
            assert(!strings && !saved);
        } else {
            // 製造商讀取被拒、沒有產品名、仍有序號時，序號必須真的讀回。
            assert(strings == mask && saved + 1 == (unsigned)__builtin_popcount(mask));
            if (skip_next) recovered++;
        }
    }
    assert(recovered == 80);
    static const enum_stage_t stage[] = {
        ENUM_STAGE_CHECK_SHORT_DEV_DESC, ENUM_STAGE_CHECK_FULL_DEV_DESC,
        ENUM_STAGE_CHECK_SHORT_CONFIG_DESC, ENUM_STAGE_CHECK_FULL_CONFIG_DESC,
        ENUM_STAGE_CHECK_ADDR, ENUM_STAGE_CHECK_CONFIG
    };
    static const usb_transfer_status_t status[] = {
        USB_TRANSFER_STATUS_ERROR, USB_TRANSFER_STATUS_TIMED_OUT, USB_TRANSFER_STATUS_COMPLETED,
        USB_TRANSFER_STATUS_STALL, USB_TRANSFER_STATUS_CANCELED, USB_TRANSFER_STATUS_NO_DEVICE,
        USB_TRANSFER_STATUS_OVERFLOW
    };
    unsigned checks = 0;
    for (int kind = 0; kind < 5; kind++)
    for (unsigned i = 0; i < sizeof stage / sizeof *stage; i++)
    for (unsigned j = 0; j < sizeof status / sizeof *status; j++)
    for (fail_first = 1; fail_first <= 3; fail_first++) {
        inject_at = stage[i];
        injected = status[j];
        if (i >= 4 && injected == USB_TRANSFER_STATUS_COMPLETED) continue;
        one(kind, 7, CLEAN, 0, 0);
        const bool retry = (kind == 1 || (!kind && !i)) && i < 4 &&
                           (injected == USB_TRANSFER_STATUS_ERROR || injected == USB_TRANSFER_STATUS_TIMED_OUT ||
                            injected == USB_TRANSFER_STATUS_COMPLETED || (!i && injected == USB_TRANSFER_STATUS_STALL));
        const unsigned added = retry ? (fail_first < 3 ? fail_first : 2) : 0;
        assert(attempts == 1 + added && complete == (retry && fail_first < 3));
        assert(read_wait == (added == 2 ? 80u : added == 1 ? 20u : 0u));
        assert(initial_count == (i == 0 ? 1 + added : 1) && initial_lengths[0] == 8);
        if (initial_count > 1) assert(initial_lengths[1] == 64);
        if (initial_count > 2) assert(initial_lengths[2] == 8);
        assert(resets <= 1 && assigned <= 1 && configured <= 1);
        if (complete) assert(resets == 1 && assigned == 1 && configured == 1 && saved == 3);
        assert(short_errors == (kind == 3 && !i && (injected == USB_TRANSFER_STATUS_ERROR ||
                                                       injected == USB_TRANSFER_STATUS_TIMED_OUT)));
        checks++;
    }
    assert(checks == 600);
    cancel_retry = true;
    inject_at = ENUM_STAGE_CHECK_SHORT_DEV_DESC;
    injected = USB_TRANSFER_STATUS_ERROR;
    fail_first = 1;
    one(1, 7, CLEAN, 0, 0);
    assert(canceled && initial_count == 1 && initial_lengths[0] == 8 && !resets && !assigned && !configured && read_wait == 20);
    // 同一個枚舉器接著識別另一件設備，不能沿用上次的重讀長度或計數。
    cancel_retry = false;
    inject_at = ENUM_STAGE_IDLE;
    one(1, 7, CLEAN, 0, 0);
    assert(complete && !read_wait && initial_count == 1 && initial_lengths[0] == 8 && assigned == 1 && configured == 1);
    printf("根口讀取與拔線通過 %u 組，取消時未重送，下一件正常\n", checks + 2);
    unsigned alternate = 0;
    use_address = true;
    for (int kind = 0; kind <= 5; kind++) for (unsigned mask = 0; mask < 8; mask++) {
        one(kind, mask, CLEAN, 0, 0);
        assert(complete && configured && assigned == 1 && !short_errors && !read_wait);
        assert(queried == (kind == 3) && addressed_short == queried && initial_count == !queried && resets == !queried);
        alternate++;
    }
    for (enum fault f = BAD_MPS; f <= NO_CONFIG; f++) {
        one(3, 0, f, 0, 0);
        assert(canceled && !configured && !resets && !initial_count && assigned == 1 && addressed_short == 1);
        alternate++;
    }
    for (unsigned i = 0; i < sizeof stage / sizeof *stage; i++)
    for (unsigned j = 0; j < sizeof status / sizeof *status; j++) {
        inject_at = stage[i];
        injected = status[j];
        if (i >= 4 && injected == USB_TRANSFER_STATUS_COMPLETED) continue;
        fail_first = 1;
        one(3, 7, CLEAN, 0, 0);
        assert(attempts == 1 && canceled && !complete && !short_errors && !read_wait && !resets);
        assert(assigned == 1 && !initial_count && addressed_short == (inject_at != ENUM_STAGE_CHECK_ADDR));
        assert(configured == (inject_at == ENUM_STAGE_CHECK_CONFIG));
        alternate++;
    }
    use_address = false;
    inject_at = ENUM_STAGE_IDLE;
    one(3, 0, CLEAN, 0, 0);
    assert(complete && !addressed_short && initial_count == 1 && resets == 1 && assigned == 1 && configured == 1);
    printf("低速先配址、直連隔離及異常描述符通過 %u 組\n", alternate + 1);
    assert(enum_uninstall() == ESP_OK);
    printf("Hub 枚舉與可選字串通過 %u 組，略過後繼續 %u，保留取消 %u\n", total, recovered, stops);
    return 0;
}
