// 手機接 FUSB：P4 有兩組全速 USB 腳位，FUSB 接的是 PHY 0（GPIO24/25，平常給內建的 USB-Serial-JTAG 用，2026-12-11 實測
// FUSB 接電腦出現的就是它），USB-OTG 1.1（TinyUSB）預設在 PHY 1（GPIO26/27，這塊板沒接 Type-C）。
// 所以啟動 TinyUSB 前要對調，否則手機完全沒反應。對調後 FUSB 不再是序列埠；燒錄要先還回去，見下面的 p4_fusb_to_rom。
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/usb_serial_jtag_ll.h"
#include "hal/usb_wrap_ll.h"
#include "esp_rom_sys.h"
#include "soc/lp_system_reg.h"
#include "soc/soc.h"

void p4_fusb_to_phone(void)
{
    gpio_set_drive_capability(GPIO_NUM_24, GPIO_DRIVE_CAP_3);      // usb_phy 只會設 GPIO26/27
    gpio_set_drive_capability(GPIO_NUM_25, GPIO_DRIVE_CAP_3);
    // 剛通電時手機先看到的是內建的序列埠（303A:1001），先把 D+、D- 拉低 200 ms，讓手機清楚看到拔掉了再換成觸控裝置。
    // 換完要還原，不然之後 p4_fusb_to_rom 的序列埠出不來
    static const usb_serial_jtag_pull_override_vals_t unplug = {.dp_pd = true, .dm_pd = true};
    usb_serial_jtag_ll_phy_enable_pull_override(&unplug);
    vTaskDelay(pdMS_TO_TICKS(200));
    usb_wrap_ll_phy_select(&USB_WRAP, 0);
    usb_serial_jtag_ll_phy_disable_pull_override();
}

// 手機 APP 要燒錄：把 FUSB 還給內建的 USB-Serial-JTAG，重新開機進 ROM 下載模式（303A:1001），同一條線就能燒。
// 呼叫前要先 usb_disconnect 並等手機看到拔除。作法同 arduino-esp32 的 usb_persist_restart（P4）：
// 腳位對調記在 LP_SYS，重設後還在，所以一定要先換回來；要整個系統重設，只重設 CPU（esp_restart）時 ROM 不會重新初始化 USB。
// 旗標由 APP 燒完後清掉（EspRom.watchdogReset），拔掉電源也會沒有。
void p4_fusb_to_rom(void)
{
    usb_serial_jtag_ll_phy_select(0);
    usb_serial_jtag_ll_phy_enable_pad(true);
    REG_SET_BIT(LP_SYSTEM_REG_SYS_CTRL_REG, LP_SYSTEM_REG_FORCE_DOWNLOAD_BOOT);
    esp_rom_software_reset_system();
    while (true) { }
}
