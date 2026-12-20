// 外部 Hub 驅動以下的 USBH 測試替身。每筆 URB 在交還給驅動之前不可重用或釋放。
#pragma once
#define CONFIG_USB_HOST_CONTROL_TRANSFER_MAX_SIZE 1024
#define DEFINE_CRIT_SECTION_LOCK_STATIC(lock)
#define esp_os_enter_critical(lock) ((void)0)
#define esp_os_exit_critical(lock) ((void)0)
#define esp_os_enter_critical_safe esp_os_enter_critical
#define esp_os_exit_critical_safe esp_os_exit_critical
#define ESP_EARLY_LOGE ESP_LOGE
#define ESP_LOG_BUFFER_HEXDUMP(...) ((void)0)
#define esp_err_to_name(e) "err"
#define heap_caps_malloc(n, caps) malloc(n)

static struct usb_device_handle_s hub[2] = {{1}, {2}};
static unsigned frees, arms;
static uint16_t irq_packet_size = 1;
static bool fail_arm, fail_ctrl;
static int open_hubs;
esp_err_t usbh_devs_num(int *n) { *n = open_hubs; return ESP_OK; }
#include "ext_hub.h"
struct usbh_ep_handle_s { usbh_ep_config_t config; urb_t *pending, *done; bool halted; };

urb_t *urb_alloc(size_t size, int iso)
{
    assert(!iso);
    urb_t initial = {.transfer = {.data_buffer = calloc(1, size), .data_buffer_size = size}};
    return memcpy(malloc(sizeof initial), &initial, sizeof initial);
}
void urb_free(urb_t *urb)
{
    assert(!urb->usb_host_inflight);
    free(urb->transfer.data_buffer);
    free(urb);
}
esp_err_t usbh_ep_alloc(usb_device_handle_t dev, usbh_ep_config_t *cfg, usbh_ep_handle_t *ep)
{
    assert(dev && cfg->bEndpointAddress == 0x81);
    *ep = calloc(1, sizeof **ep);
    (*ep)->config = *cfg;
    return ESP_OK;
}
esp_err_t usbh_ep_free(usbh_ep_handle_t ep)
{
    assert(!ep->pending && !ep->done);
    free(ep);
    return ESP_OK;
}
esp_err_t usbh_dev_submit_ctrl_urb(usb_device_handle_t dev, urb_t *urb)
{
    assert(dev && !urb->usb_host_inflight && urb->transfer.num_bytes <= (int)urb->transfer.data_buffer_size);
    if (fail_ctrl) return ESP_ERR_INVALID_STATE;
    urb->usb_host_inflight = true;
    return ESP_OK;
}
esp_err_t usbh_ep_enqueue_urb(usbh_ep_handle_t ep, urb_t *urb)
{
    arms++;
    if (!ep) return ESP_OK; // 單獨測位圖時只計重啟次數
    assert(!ep->pending && !ep->done && !urb->usb_host_inflight && !ep->halted);
    if (fail_arm) return ESP_ERR_INVALID_STATE;
    ep->pending = urb;
    urb->usb_host_inflight = true;
    return ESP_OK;
}
static void finish_irq(usbh_ep_handle_t ep, usb_transfer_status_t status, uint8_t bitmap)
{
    assert(ep->pending && !ep->done);
    ep->done = ep->pending;
    ep->pending = NULL;
    ep->done->transfer.status = status;
    ep->done->transfer.data_buffer[0] = bitmap;
    ep->done->transfer.actual_num_bytes = 1;
    usbh_ep_event_t event = USBH_EP_EVENT_URB_DONE;
    if (status == USB_TRANSFER_STATUS_ERROR) event = USBH_EP_EVENT_ERROR_XFER;
    if (status == USB_TRANSFER_STATUS_STALL) event = USBH_EP_EVENT_ERROR_STALL;
    ep->halted = event != USBH_EP_EVENT_URB_DONE;
    ep->config.ep_cb(ep, event, ep->config.ep_cb_arg, false);
}
esp_err_t usbh_ep_dequeue_urb(usbh_ep_handle_t ep, urb_t **urb)
{
    *urb = ep->done;
    ep->done = NULL;
    return ESP_OK;
}
esp_err_t usbh_ep_command(usbh_ep_handle_t ep, usbh_ep_cmd_t cmd)
{
    if (cmd == USBH_EP_CMD_FLUSH && ep->pending) finish_irq(ep, USB_TRANSFER_STATUS_CANCELED, 0);
    if (cmd == USBH_EP_CMD_CLEAR) ep->halted = false;
    return ESP_OK;
}
esp_err_t usbh_dev_close(usb_device_handle_t dev) { assert(dev && open_hubs > 0); open_hubs--; frees++; return ESP_OK; }
esp_err_t usbh_devs_open(uint8_t addr, usb_device_handle_t *dev)
{
    assert(addr && addr <= 2);
    open_hubs++;
    *dev = &hub[addr - 1];
    return ESP_OK;
}
esp_err_t usbh_dev_get_config_desc(usb_device_handle_t dev, const usb_config_desc_t **cfg)
{
    static const usb_config_desc_t desc = {.bNumInterfaces = 1, .wTotalLength = 25};
    assert(dev);
    *cfg = &desc;
    return ESP_OK;
}
// 固定一個 Hub 介面，帶一個中斷 IN 端點。這裡不測 USB 通用描述符解析器。
static const usb_standard_desc_t *usb_parse_next_descriptor_of_type(const usb_standard_desc_t *d, int len,
                                                                   int type, int *offset)
{
    static const usb_intf_desc_t iface = {.bNumEndpoints = 1, .bInterfaceClass = USB_CLASS_HUB};
    assert(d && len == 25 && type == USB_B_DESCRIPTOR_TYPE_INTERFACE);
    return (*offset)++ ? NULL : (const usb_standard_desc_t *)&iface;
}
static const usb_ep_desc_t *usb_parse_endpoint_descriptor_by_index(const usb_intf_desc_t *d, int index,
                                                                  int len, int *offset)
{
    static usb_ep_desc_t ep = {.bEndpointAddress = 0x81, .bmAttributes = 3, .bInterval = 12};
    assert(d && !index && len == 25 && offset);
    ep.wMaxPacketSize = irq_packet_size;
    return &ep;
}
