// 手機接 FUSB：P4 有兩組全速 USB 腳位，FUSB 接的是 PHY 0（GPIO24/25，平常給內建的 USB-Serial-JTAG 用，2026-12-11 實測
// FUSB 接電腦出現的就是它），USB-OTG 1.1（TinyUSB）預設在 PHY 1（GPIO26/27，這塊板沒接 Type-C）。
// 所以啟動 TinyUSB 前要對調，否則手機完全沒反應。對調後 FUSB 不再是序列埠，燒錄要按住 BOOT 再按 RESET 進下載模式。
#include "driver/gpio.h"
#include "hal/usb_wrap_ll.h"

void p4_fusb_to_phone(void)
{
    gpio_set_drive_capability(GPIO_NUM_24, GPIO_DRIVE_CAP_3);      // usb_phy 只會設 GPIO26/27
    gpio_set_drive_capability(GPIO_NUM_25, GPIO_DRIVE_CAP_3);
    usb_wrap_ll_phy_select(&USB_WRAP, 0);
}
