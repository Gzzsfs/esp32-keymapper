// 直接編入 husb_fullspeed.c：安裝和重設控制器之後，都要鎖全速、打開低速前導，而且不能動到 PHY 的其他設定。
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include "soc/usb_utmi_struct.h"
typedef struct { struct { uint32_t curmod; } gintsts_reg; struct { uint32_t fslssupp; } hcfg_reg; } usb_dwc_dev_t;
typedef struct { usb_dwc_dev_t *dev; } usb_dwc_hal_context_t;
#define ESP_EARLY_LOGI(...) ((void)0)
#define ESP_EARLY_LOGE(...) ((void)0)
static usb_utmi_dev_t phy;
#define USB_UTMI phy
static usb_dwc_dev_t dwc;
static int waits;
static void esp_rom_delay_us(uint32_t us) { (void)us; if (++waits == 250) dwc.gintsts_reg.curmod = 1; } // 約 25 ms 才切到主機
static void usb_dwc_ll_hcfg_set_fsls_supp_only(usb_dwc_dev_t *d) { if (d->gintsts_reg.curmod) d->hcfg_reg.fslssupp = 1; }
static void reset(usb_dwc_hal_context_t *hal) { hal->dev = &dwc; dwc = (usb_dwc_dev_t){0}; waits = 0; }
void __real_usb_dwc_hal_init(usb_dwc_hal_context_t *hal, int port_id) { (void)port_id; reset(hal); }
void __real_usb_dwc_hal_core_soft_reset(usb_dwc_hal_context_t *hal) { reset(hal); }
#include "../p4-single/main/husb_fullspeed.c"

int main(void)
{
    usb_dwc_hal_context_t hal;
    phy.fc_06.val = 0x49; // 驅動設過的低速並行、保持喚醒，加上預設的轉向時間
    __wrap_usb_dwc_hal_init(&hal, 0);
    assert(phy.fc_06.val == 0x4d && dwc.hcfg_reg.fslssupp);
    phy.fc_06.val = 0x49;
    __wrap_usb_dwc_hal_core_soft_reset(&hal);
    assert(phy.fc_06.val == 0x4d && dwc.hcfg_reg.fslssupp);
    puts("P4 鎖全速與低速前導通過");
}
