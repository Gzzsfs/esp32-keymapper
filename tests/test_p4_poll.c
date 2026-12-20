// 直接執行 P4 修補後的排程函式、分配時的呼叫與 IDF 5.5.6 真正的 HAL 輪詢表。
// 省略實體暫存器與 DMA。只量是否同幀，不能據此推斷真機是否掉包。
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define USB_B_ENDPOINT_ADDRESS_EP_DIR_MASK 0x80
#define HAL_ASSERT assert
#define usb_dwc_ll_hcchar_init(...) ((void)0)
#define usb_dwc_ll_hctsiz_set_sched_info(r,n,o) ((void)(n))
#define usb_dwc_ll_haintmsk_dis_chan_intr(...) ((void)0)
#define usb_dwc_hal_chan_get_context(c) ((c)->chan_ctx)

enum { USB_DWC_XFER_TYPE_CTRL, USB_DWC_XFER_TYPE_ISOCHRONOUS, USB_DWC_XFER_TYPE_BULK, USB_DWC_XFER_TYPE_INTR };
typedef struct {
    unsigned type, bEndpointAddress, ls_via_fs_hub;
    struct { unsigned interval, offset, is_hs; } periodic;
} usb_dwc_hal_ep_char_t;
typedef struct {
    unsigned type;
    void *chan_ctx;
    struct { unsigned chan_idx, active; } flags;
} usb_dwc_hal_chan_t;
typedef struct {
    struct { unsigned chan_num_total; } constant_config;
    struct { int num_allocated; usb_dwc_hal_chan_t **hdls; } channels;
    uint32_t periodic_frame_list[32];
    int frame_list_len;
} usb_dwc_hal_context_t;
typedef struct { usb_dwc_hal_context_t *hal; } port_t;
typedef struct { usb_dwc_hal_ep_char_t ep_char; usb_dwc_hal_chan_t *chan_obj; } pipe_t;

#include "ls-schedule.inc"
// IDF 5.5.6 的 HAL 會將幀數轉成 int 與 unsigned 週期比較，僅略過這段原廠碼的型別警告。
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsign-compare"
#include "ls-hal.inc"
#pragma GCC diagnostic pop

static void program(port_t *port, pipe_t *pipe)
{
#include "ls-apply.inc"
}

static usb_dwc_hal_chan_t slots[16], *owners[16];
static usb_dwc_hal_context_t hal = {
    .constant_config.chan_num_total = 16, .channels.hdls = owners, .frame_list_len = 32
};
static port_t host = {&hal};
static pipe_t pipes[16];

static void open_endpoint(unsigned c, unsigned ls, unsigned dir, unsigned interval, unsigned offset)
{
    assert(!owners[c]);
    owners[c] = &slots[c];
    hal.channels.num_allocated++;
    slots[c] = (usb_dwc_hal_chan_t){.chan_ctx = &pipes[c], .flags.chan_idx = c};
    pipes[c] = (pipe_t){.chan_obj = &slots[c], .ep_char = {
        .type = USB_DWC_XFER_TYPE_INTR, .bEndpointAddress = dir | 1, .ls_via_fs_hub = ls,
        .periodic = {.interval = interval, .offset = offset}
    }};
    program(&host, &pipes[c]);
}

static uint32_t frames(unsigned c)
{
    uint32_t mask = 0;
    for (int i = 0; i < 32; i++)
        if (hal.periodic_frame_list[i] & (1u << c)) mask |= 1u << i;
    return mask;
}

static void release(unsigned c)
{
    slots[c].flags.active = 0;
    usb_dwc_hal_chan_free(&hal, &slots[c]);
    assert(!owners[c] && !frames(c));
}

int main(void)
{
    unsigned count = 0, changed = 0;
    const unsigned intervals[] = {1, 2, 3, 4, 7, 8, 10, 12, 15, 16, 20, 24, 31, 32, 40, 255};
    for (unsigned i = 0; i < sizeof intervals / sizeof intervals[0]; i++)
    for (unsigned j = 0; j < sizeof intervals / sizeof intervals[0]; j++)
    for (unsigned x = 0; x < 16 && x < intervals[i]; x++)
    for (unsigned y = 0; y < 16 && y < intervals[j]; y++) {
        // 先記錄同一個端點單插時的輪詢表，再模擬分配順序改變、原先序號被重用。
        open_endpoint(2, 1, 128, intervals[j], y);
        uint32_t alone = frames(2);
        assert(alone && pipes[2].ep_char.periodic.offset == y);
        release(2);
        open_endpoint(15, 1, 128, intervals[i], x);
        uint32_t stay = frames(15);
        slots[15].flags.active = 1;
        open_endpoint(2, 1, 128, intervals[j], y);
        assert(stay && frames(15) == stay && pipes[15].ep_char.periodic.offset == x);
        assert(pipes[2].ep_char.periodic.interval == intervals[j]);
        assert(__builtin_popcount(frames(2)) == __builtin_popcount(alone));
        if (intervals[i] == 1 || intervals[j] == 1 || !(alone & stay)) {
            assert(frames(2) == alone && pipes[2].ep_char.periodic.offset == y);
        } else {
            assert(!(frames(2) & stay));
            changed++;
        }
        release(2);
        release(15);
        count++;
    }

    // 全速設備和新 OUT 不動。兩個相位全滿時不改週期、不拒絕分配。
    open_endpoint(0, 0, 128, 8, 0);
    open_endpoint(1, 1, 128, 8, 0);
    assert(frames(1) == frames(0));
    open_endpoint(2, 1, 0, 8, 0);
    open_endpoint(3, 0, 128, 8, 0);
    assert(frames(2) == frames(1) && frames(3) == frames(1));
    for (unsigned c = 0; c < 4; c++) release(c);
    open_endpoint(0, 1, 128, 2, 0);
    open_endpoint(1, 1, 128, 2, 0);
    assert((frames(0) | frames(1)) == UINT32_MAX && !(frames(0) & frames(1)));
    open_endpoint(2, 1, 128, 10, 9);
    assert(pipes[2].ep_char.periodic.offset == 9 && frames(2) == 0x02020202);
    for (unsigned c = 0; c < 3; c++) release(c);
    assert(!hal.channels.num_allocated && changed);
    printf("P4 低速輪詢排程通過 %u 組，僅錯開原有重疊且可調整的 %u 組\n", count, changed);
}
