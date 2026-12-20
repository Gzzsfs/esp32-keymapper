// S3-A 的通道測試。HAL 只模擬八個通道及互斥，實際的配額判斷、佇列和回收都由 IDF 執行。
#pragma once
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "s3_hub.h"

#define ESP_STATIC_ASSERT _Static_assert
typedef int esp_err_t;
enum { ESP_OK, ESP_ERR_INVALID_STATE, ESP_ERR_INVALID_ARG, ESP_ERR_NOT_SUPPORTED, ESP_ERR_NO_MEM };
#include "hcd.h"

#define SOC_USB_OTG_PERIPH_NUM 1
#define USB_DWC_QTD_LIST_MEM_ALIGN 512
#define USB_HAL_FRAME_LIST_LEN_32 32
#define CACHE_SYNC_FRAME_LIST(l) ((void)0)
#define ESP_LOGE(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGI(...) ((void)0)
#define DEFINE_CRIT_SECTION_LOCK_STATIC(l) static int l
#define esp_os_enter_critical(l) do { assert(!*(l)); *(l) = 1; } while (0)
#define esp_os_exit_critical(l) do { assert(*(l)); *(l) = 0; } while (0)
#define esp_cache_get_alignment(c, p) (*(p) = 32)

typedef void *TaskHandle_t, *SemaphoreHandle_t, *intr_handle_t;
typedef int usb_dwc_hal_fifo_config_t;
typedef struct { unsigned used; } usb_dwc_hal_context_t;
typedef struct { bool allocated; } usb_dwc_hal_chan_t;
typedef struct { int in_mps, non_periodic_out_mps, periodic_out_mps; } usb_hal_fifo_mps_limits_t;
typedef enum { USB_DWC_XFER_TYPE_CTRL, USB_DWC_XFER_TYPE_ISOCHRONOUS, USB_DWC_XFER_TYPE_BULK, USB_DWC_XFER_TYPE_INTR } usb_dwc_xfer_type_t;
typedef struct {
    usb_dwc_xfer_type_t type;
    unsigned bEndpointAddress, mps, dev_addr, ls_via_fs_hub;
    struct { unsigned interval, offset, is_hs; } periodic;
} usb_dwc_hal_ep_char_t;
typedef uint64_t usb_dwc_ll_dma_qtd_t;

static int app_task, usb_task;
static TaskHandle_t task = &app_task;
#define xTaskGetCurrentTaskHandle() task
static void usb_dwc_hal_get_mps_limits(usb_dwc_hal_context_t *hal, usb_hal_fifo_mps_limits_t *lim)
{
    assert(hal);
    *lim = (usb_hal_fifo_mps_limits_t){64, 64, 64};
}
static bool usb_dwc_hal_chan_alloc(usb_dwc_hal_context_t *, usb_dwc_hal_chan_t *, void *);
static void usb_dwc_hal_chan_free(usb_dwc_hal_context_t *, usb_dwc_hal_chan_t *);
#define usb_dwc_hal_chan_set_ep_char(h, c, e) assert((h)->used && (c)->allocated && (e)->mps)

// 在 HCD 第一次讀取通道數、離開鎖後，另一個任務可能先取得端點或讓埠斷線。
enum { NORMAL, ALLOC_EP0, ALLOC_EP1, DISCONNECT, DEINIT };
static int inject, live, fail_after = -1;
static void interleave(int mode);
static bool fail_alloc(void)
{
    if (fail_after == 0) return true;
    if (fail_after > 0) fail_after--;
    return false;
}
static void *test_calloc(size_t n, size_t size)
{
    if (fail_alloc()) return NULL;
    void *p = calloc(n, size);
    assert(p);
    live++;
    return p;
}
static void *test_dma(size_t alignment, size_t size)
{
    if (inject) {
        int mode = inject;
        inject = NORMAL;
        interleave(mode);
    }
    if (fail_alloc()) return NULL;
    void *p = NULL;
    assert(posix_memalign(&p, alignment, size) == 0);
    live++;
    return memset(p, 0, size);
}
static void test_free(void *p)
{
    if (p) { live--; free(p); }
}
#define heap_caps_aligned_calloc(a, b, c, d) test_dma((a), (b) * (c))
#define heap_caps_free test_free
#define calloc test_calloc
#define free test_free
#include "hcd-alloc.inc"
#undef free
#undef calloc

static bool usb_dwc_hal_chan_alloc(usb_dwc_hal_context_t *h, usb_dwc_hal_chan_t *c, void *pipe)
{
    assert(hcd_lock && !c->allocated && pipe);
    if (h->used >= 8) return false;
    h->used++;
    c->allocated = true;
    return true;
}
static void usb_dwc_hal_chan_free(usb_dwc_hal_context_t *h, usb_dwc_hal_chan_t *c)
{
    assert(hcd_lock && h->used && c->allocated);
    h->used--;
    c->allocated = false;
}

static port_t root;
static hcd_obj_t host = {.port_obj = {&root}};
static usb_dwc_hal_context_t hal;
static const usb_ep_desc_t desc = {.bEndpointAddress = 0x81, .wMaxPacketSize = 8, .bmAttributes = USB_TRANSFER_TYPE_INTR, .bInterval = 10};
static const hcd_pipe_config_t ep0 = {.dev_speed = USB_SPEED_LOW};
static const hcd_pipe_config_t ep1 = {.dev_addr = 2, .dev_speed = USB_SPEED_LOW, .ep_desc = &desc};

static void init_host(void)
{
    assert(!live && !hcd_lock && !hal.used);
    root = (port_t){.initialized = 1, .flags.conn_dev_ena = 1, .speed = USB_SPEED_FULL, .hal = &hal};
    TAILQ_INIT(&root.pipes_idle_tailq);
    TAILQ_INIT(&root.pipes_active_tailq);
    s_hcd_obj = &host;
}
static int alloc_pipe(const hcd_pipe_config_t *cfg, hcd_pipe_handle_t *out)
{
    assert(!*out);
    int err = hcd_pipe_alloc((hcd_port_handle_t)&root, cfg, out);
    assert(!hcd_lock && s3_channels() == hal.used && (err == ESP_OK) == (*out != NULL));
    if (!err) assert(hcd_pipe_get_mps(*out) == 8);
    return err;
}
static void occupy(const hcd_pipe_config_t *cfg)
{
    hcd_pipe_handle_t pipe = NULL;
    assert(alloc_pipe(cfg, &pipe) == ESP_OK);
}
static void interleave(int mode)
{
    assert(!hcd_lock && task == &app_task);
    task = &usb_task;
    if (mode == ALLOC_EP0 || mode == ALLOC_EP1) {
        unsigned before = s3_channels();
        hcd_pipe_handle_t pipe = NULL;
        assert(alloc_pipe(mode == ALLOC_EP0 ? &ep0 : &ep1, &pipe) == (before >= 8 ? ESP_ERR_NOT_SUPPORTED : ESP_OK));
    } else if (mode == DISCONNECT) root.flags.conn_dev_ena = 0;
    else if (mode == DEINIT) root.initialized = false;
    task = &app_task;
}
static void free_host(void)
{
    while (!TAILQ_EMPTY(&root.pipes_active_tailq)) {
        pipe_t *p = TAILQ_FIRST(&root.pipes_active_tailq);
        TAILQ_REMOVE(&root.pipes_active_tailq, p, tailq_entry);
        root.num_pipes_queued--;
        TAILQ_INSERT_TAIL(&root.pipes_idle_tailq, p, tailq_entry);
        root.num_pipes_idle++;
    }
    while (!TAILQ_EMPTY(&root.pipes_idle_tailq)) {
        assert(hcd_pipe_free((hcd_pipe_handle_t)TAILQ_FIRST(&root.pipes_idle_tailq)) == ESP_OK);
        assert(s3_channels() == hal.used);
    }
    assert(!live && !hcd_lock && !hal.used && !s3_channels() && !s3_aux_task);
}
