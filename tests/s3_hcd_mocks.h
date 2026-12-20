// S3-A 的通道測試。用 IDF 的 HCD、HAL 通道分配與輪詢表，模擬暫存器、DMA 完成和互斥。
#pragma once
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "s3_hub.h"

#define ESP_STATIC_ASSERT _Static_assert
typedef int esp_err_t;
enum { ESP_OK, ESP_ERR_INVALID_STATE, ESP_ERR_INVALID_ARG, ESP_ERR_NOT_SUPPORTED, ESP_ERR_NO_MEM, ESP_ERR_INVALID_SIZE };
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
typedef enum { USB_DWC_HAL_CHAN_EVENT_NONE, USB_DWC_HAL_CHAN_EVENT_CPLT,
               USB_DWC_HAL_CHAN_EVENT_ERROR, USB_DWC_HAL_CHAN_EVENT_HALT_REQ } usb_dwc_hal_chan_event_t;
typedef enum { USB_DWC_HAL_CHAN_ERROR_XCS_XACT, USB_DWC_HAL_CHAN_ERROR_BNA,
               USB_DWC_HAL_CHAN_ERROR_PKT_BBL, USB_DWC_HAL_CHAN_ERROR_STALL } usb_dwc_hal_chan_error_t;
typedef struct { unsigned addr, mps, ls; } reg_t_s3;
typedef struct { unsigned enabled; reg_t_s3 regs[8]; } mock_dwc_t;
typedef struct {
    reg_t_s3 *regs;
    void *chan_ctx;
    unsigned pid, stage, type;
    bool in;
    struct { unsigned chan_idx; bool active; } flags;
    usb_dwc_hal_chan_event_t event;
} usb_dwc_hal_chan_t;
static mock_dwc_t controller;
static usb_dwc_hal_chan_t *owners[8];
static uint32_t frames[32];
typedef struct {
    struct { unsigned num_allocated; usb_dwc_hal_chan_t **hdls; } channels;
    struct { bool fifo_sizes_set; } flags;
    struct { unsigned chan_num_total; } constant_config;
    mock_dwc_t *dev;
    uint32_t *periodic_frame_list;
    int frame_list_len;
} usb_dwc_hal_context_t;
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
// IDF HAL 使用真實的通道號和 32 幀輪詢表，暫存器只保留能在主機核對的資料。
#define HAL_ASSERT assert
#define BENDPOINTADDRESS_NUM_MSK 15
#define BENDPOINTADDRESS_DIR_MSK 128
#define usb_dwc_ll_chan_get_regs(hw, i) (&(hw)->regs[i])
#define usb_dwc_ll_hcint_read_and_clear_intrs(r) ((void)0)
#define usb_dwc_ll_hcintmsk_set_intr_mask(r, m) ((void)0)
#define usb_dwc_ll_hctsiz_init(r) ((void)0)
#define usb_dwc_ll_hctsiz_set_sched_info(r, n, off) ((void)(n))
#define usb_dwc_hal_chan_get_context(c) ((c)->chan_ctx)
#define usb_dwc_ll_hcchar_init(r, a, ep, n, type, dir, low) (*(r) = (reg_t_s3){a, n, low})
static void usb_dwc_ll_haintmsk_en_chan_intr(mock_dwc_t *dev, unsigned mask)
{
    assert(!(dev->enabled & mask));
    dev->enabled |= mask;
}
static void usb_dwc_ll_haintmsk_dis_chan_intr(mock_dwc_t *dev, unsigned mask)
{
    assert(dev->enabled & mask);
    dev->enabled &= ~mask;
}
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsign-compare"
#include "hal-chan.inc"
#pragma GCC diagnostic pop
static bool bound(const usb_dwc_hal_chan_t *c)
{
    return owners[c->flags.chan_idx] == c && (controller.enabled & (1u << c->flags.chan_idx));
}

#define IRAM_ATTR
#define CACHE_SYNC_DATA_BUFFER_C2M(p, u) ((void)0)
#define CACHE_SYNC_DATA_BUFFER_M2C(p, u) ((void)0)
#define CACHE_SYNC_XFER_DESCRIPTOR_LIST_C2M(b) ((void)0)
#define CACHE_SYNC_XFER_DESCRIPTOR_LIST_M2C(b) ((void)0)
#define esp_rom_delay_us(n) assert((n) == 1000)
#define usb_dwc_hal_port_get_cur_frame_num(h) 0
#define usb_dwc_hal_chan_set_dir(c, dir) ((c)->in = (dir))
#define usb_dwc_hal_chan_set_pid(c, value) ((c)->pid = (value))
#define usb_dwc_hal_chan_get_qtd_idx(c) 0
#define usb_dwc_hal_chan_get_error(c) USB_DWC_HAL_CHAN_ERROR_STALL
enum { USB_DWC_HAL_XFER_DESC_FLAG_SETUP = 1, USB_DWC_HAL_XFER_DESC_FLAG_IN = 2, USB_DWC_HAL_XFER_DESC_FLAG_HOC = 4 };
enum { USB_DWC_HAL_XFER_DESC_STS_SUCCESS, USB_DWC_HAL_XFER_DESC_STS_NOT_EXECUTED, USB_DWC_HAL_XFER_DESC_STS_PKTERR, USB_DWC_HAL_XFER_DESC_STS_BUFFER_ERR };
#define usb_dwc_hal_xfer_desc_fill(d, i, buf, n, f) ((void)(buf), ((usb_dwc_ll_dma_qtd_t *)(d))[i] = ((uint64_t)(n) << 8) | (f))
#define usb_dwc_hal_xfer_desc_clear(d, i) (((usb_dwc_ll_dma_qtd_t *)(d))[i] = 0)
#define usb_dwc_hal_xfer_desc_parse(d, i, rem, status) do { (void)((usb_dwc_ll_dma_qtd_t *)(d))[i]; *(rem) = 0; *(status) = USB_DWC_HAL_XFER_DESC_STS_SUCCESS; } while (0)

static void usb_dwc_hal_chan_activate(usb_dwc_hal_chan_t *c, usb_dwc_ll_dma_qtd_t *d, int n, int stage)
{
    assert(bound(c) && !c->flags.active && c->regs->mps && d && n > stage);
    if (n == 3) {
        assert((d[0] & USB_DWC_HAL_XFER_DESC_FLAG_SETUP) && c->pid == (unsigned)(stage != 0));
        assert(c->in == !!(d[stage] & USB_DWC_HAL_XFER_DESC_FLAG_IN));
    }
    c->flags.active = true;
    c->stage = stage;
    c->event = USB_DWC_HAL_CHAN_EVENT_CPLT;
}
static usb_dwc_hal_chan_event_t usb_dwc_hal_chan_decode_intr(usb_dwc_hal_chan_t *c)
{
    assert(bound(c) && c->flags.active);
    c->flags.active = false;
    return c->event;
}
static bool usb_dwc_hal_chan_request_halt(usb_dwc_hal_chan_t *c)
{
    assert(bound(c));
    if (c->flags.active) c->event = USB_DWC_HAL_CHAN_EVENT_HALT_REQ;
    return !c->flags.active;
}
static void usb_dwc_hal_chan_mark_halted(usb_dwc_hal_chan_t *c)
{
    assert(bound(c));
    c->flags.active = false;
}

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
// IDF 原檔的等時傳輸參數及 SETUP 長度斷言在主機編譯器下有兩類警告。
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wsign-compare"
#include "hcd-alloc.inc"
#pragma GCC diagnostic pop
#undef free
#undef calloc

static bool _internal_pipe_event_notify(pipe_t *p, bool isr)
{
    assert(isr && p->cs_flags.waiting_halt);
    return false;
}
static void _internal_pipe_event_wait(pipe_t *p)
{
    bool yield = false;
    assert(hcd_lock && p->cs_flags.waiting_halt);
    assert(_intr_hdlr_chan(p, p->chan_obj, &yield) == HCD_PIPE_EVENT_URB_DONE);
}

static port_t root;
static hcd_obj_t host = {.port_obj = {&root}};
static usb_dwc_hal_context_t hal;
static const usb_ep_desc_t desc = {.bEndpointAddress = 0x81, .wMaxPacketSize = 8, .bmAttributes = USB_TRANSFER_TYPE_INTR, .bInterval = 10};
static const hcd_pipe_config_t ep0 = {.dev_speed = USB_SPEED_LOW};
static const hcd_pipe_config_t ep1 = {.dev_addr = 2, .dev_speed = USB_SPEED_LOW, .ep_desc = &desc};

static void init_host(void)
{
    assert(!live && !hcd_lock && !hal.channels.num_allocated);
    hal = (usb_dwc_hal_context_t){.dev = &controller, .periodic_frame_list = frames, .frame_list_len = 32,
                                  .channels.hdls = owners, .constant_config.chan_num_total = 8, .flags.fifo_sizes_set = true};
    root = (port_t){.initialized = 1, .state = HCD_PORT_STATE_ENABLED, .flags.conn_dev_ena = 1, .speed = USB_SPEED_FULL, .hal = &hal};
    TAILQ_INIT(&root.pipes_idle_tailq);
    TAILQ_INIT(&root.pipes_active_tailq);
    s_hcd_obj = &host;
}
static int alloc_pipe(const hcd_pipe_config_t *cfg, hcd_pipe_handle_t *out)
{
    assert(!*out);
    int err = hcd_pipe_alloc((hcd_port_handle_t)&root, cfg, out);
    assert(!hcd_lock && s3_channels() == hal.channels.num_allocated && (err == ESP_OK) == (*out != NULL));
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
        assert(s3_channels() == hal.channels.num_allocated);
    }
    assert(!live && !hcd_lock && !hal.channels.num_allocated && !s3_channels() && !s3_aux_task);
    assert(!root.s3_fixed && !root.num_pipes_idle && !root.num_pipes_queued);
    assert(!controller.enabled);
    for (unsigned i = 0; i < 8; i++) assert(!owners[i]);
    for (unsigned i = 0; i < 32; i++) assert(!frames[i]);
}
