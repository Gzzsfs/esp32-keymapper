// 直接跑 S3-A 的 HID 錯誤回呼和恢復計時。模擬 close 成功時同步回呼 DISCONNECTED。
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "hid_iface.h"

typedef unsigned TickType_t;
typedef int esp_err_t;
typedef void *hid_host_device_handle_t;
typedef enum { HID_HOST_INTERFACE_EVENT_INPUT_REPORT, HID_HOST_INTERFACE_EVENT_TRANSFER_ERROR,
               HID_HOST_INTERFACE_EVENT_DISCONNECTED } hid_host_interface_event_t;
#define ESP_OK 0
#define portMAX_DELAY UINT32_MAX
#define pdMS_TO_TICKS(t) (t)
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define xTaskNotifyGive(t) ((void)0)
#define portENTER_CRITICAL(l) do { assert(!locked); locked = true; } while (0)
#define portEXIT_CRITICAL(l) do { assert(locked); locked = false; } while (0)
static bool locked, fail, closing, evicting;
static int devices[2];
static unsigned stops, starts;
static uint32_t now;
static uint32_t now_ms(void) { return now; }
static esp_err_t hid_host_device_get_raw_input_report_data(void *h, void *d, size_t n, size_t *len)
{ (void)h; (void)d; (void)n; (void)len; assert(0); return -1; }
#define on_input(...) ((void)0)
static esp_err_t hid_host_device_stop(void *h);
static esp_err_t hid_host_device_start(void *h);
static esp_err_t hid_host_device_close(void *h);
#include "hid-recover.inc"

static esp_err_t hid_host_device_stop(void *h)
{
    assert(!locked && h == ifaces[1].handle && ifaces[1].recovering);
    stops++;
    return ESP_OK;
}
static esp_err_t hid_host_device_start(void *h)
{
    assert(!locked && h == ifaces[1].handle && ifaces[1].recovering);
    starts++;
    return fail ? -1 : ESP_OK;
}
static esp_err_t hid_host_device_close(void *h)
{
    assert(!locked);
    if (evicting && !closing) {
        assert(h == ifaces[0].handle && !ifaces[0].started);
        closing = true;
        interface_cb(h, HID_HOST_INTERFACE_EVENT_TRANSFER_ERROR, &ifaces[0]);
        assert(!ifaces[0].recovering && !recovery_pending);
        interface_cb(h, HID_HOST_INTERFACE_EVENT_DISCONNECTED, &ifaces[0]);
        closing = false;
        return -1; // 拔出回呼已處理，外層 close 失敗也不能再啟動此 handle
    }
    if (fail && !closing) {
        closing = true;
        interface_cb(h, HID_HOST_INTERFACE_EVENT_DISCONNECTED, &ifaces[1]);
        closing = false;
    }
    return ESP_OK;
}

int main(void)
{
    now = UINT32_MAX - 4;
    for (int i = 0; i < 2; i++) {
        ifaces[i] = (iface_t){.handle = &devices[i], .kbd = true, .started = true, .keys = {4}, .mods = 2};
        interface_cb(&devices[i], HID_HOST_INTERFACE_EVENT_TRANSFER_ERROR, &ifaces[i]);
        assert(!ifaces[i].keys[0] && !ifaces[i].mods && ifaces[i].recovering);
        assert(recover_inputs() == (i ? 7 : 10));
        now += 3;
    }
    // 第一件拔掉後，原來的槽和 handle 位址同時被重用，舊的恢復不能誤停新介面。
    interface_cb(&devices[0], HID_HOST_INTERFACE_EVENT_DISCONNECTED, &ifaces[0]);
    assert(room && !ifaces[0].handle);
    ifaces[0] = (iface_t){.handle = &devices[0], .started = true, .keys = {7}};
    now += 4;
    assert(recover_inputs() == 3 && !stops);
    now += 3;
    assert(recover_inputs() == portMAX_DELAY && stops == 1 && starts == 1);
    assert(!ifaces[1].recovering && ifaces[0].keys[0] == 7);
    fail = true;
    interface_cb(&devices[1], HID_HOST_INTERFACE_EVENT_TRANSFER_ERROR, &ifaces[1]);
    now += 10;
    assert(recover_inputs() == portMAX_DELAY && !ifaces[1].handle && starts == 2);
    interface_cb(&devices[1], HID_HOST_INTERFACE_EVENT_TRANSFER_ERROR, &ifaces[1]);
    assert(recover_inputs() == portMAX_DELAY && stops == 2 && transfer_errors == 3 && !locked);
    fail = false;
    evicting = true;
    ifaces[0].recovering = true;
    assert(!close_iface(&ifaces[0], false) && ifaces[0].started);
    ifaces[0].recovering = false;
    assert(!close_iface(&ifaces[0], false) && !ifaces[0].handle);
    assert(recover_inputs() == portMAX_DELAY && starts == 2 && transfer_errors == 3);
    puts("S3-A HID 恢復通過（中途拔出、重用、同時出錯、重啟失敗、讓位時拔出、計時回繞）");
}
