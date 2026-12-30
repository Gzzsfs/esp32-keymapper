// HUSB（高速主機口）鎖在全速。供電擴展塢是高速集線器，鍵鼠是全速／低速設備，兩者之間要靠集線器的
// 交易轉換（split transaction），ESP-IDF 5.5 的主機驅動不支援：usb/hub.c 看到「高速集線器下面接非高速設備」
// 直接報錯、不建立設備。主機只講全速時，集線器會改用全速連上來，下面的鍵鼠就和接在 S3-A 一樣。
// 滑鼠 1000 次/秒在全速下夠用。
// 這個位元在控制器重設後會清掉，而驅動在安裝和出錯復原時都會重設，所以包住這兩個函式，每次重設後再設一次。
// 重設後控制器要約 25 ms 才切到主機模式，在那之前寫 HCFG 會被忽略（2026-12-12 實測），所以要先等它切好。
//
// 低速前導：全速主機經集線器和低速設備（很多便宜的有線鍵鼠）講話時，每個封包前要先送一個前導（PRE）。
// P4 的高速 PHY 預設不處理，要把 fc_06.pre_hphy_lsie 設 1；IDF 5.5.6 沒設（esp-usb #689，症狀是第一筆描述符就失敗）。
// 做法和 meshpunk、tab5-test、ESP32_P4_Launcher 相同。PHY 由驅動先重設再跑到這裡，之後重設控制器不影響 PHY，仍一併再設。
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "hal/usb_dwc_hal.h"
#include "hal/usb_dwc_ll.h"
#include "soc/usb_utmi_struct.h"

void __real_usb_dwc_hal_init_with_config(usb_dwc_hal_context_t *hal, int port_id, const usb_dwc_hal_config_t *config);
void __real_usb_dwc_hal_core_soft_reset(usb_dwc_hal_context_t *hal);

static bool lock_full_speed(usb_dwc_hal_context_t *hal)
{
    USB_UTMI.fc_06.pre_hphy_lsie = 1;
    for (int i = 0; i < 600 && !hal->dev->gintsts_reg.curmod; i++) esp_rom_delay_us(100);
    usb_dwc_ll_hcfg_set_fsls_supp_only(hal->dev);
    return hal->dev->hcfg_reg.fslssupp;
}

void __wrap_usb_dwc_hal_init_with_config(usb_dwc_hal_context_t *hal, int port_id, const usb_dwc_hal_config_t *config)
{
    __real_usb_dwc_hal_init_with_config(hal, port_id, config);
    if (lock_full_speed(hal)) ESP_EARLY_LOGI("husb", "USB 主機鎖在全速（擴展塢也用全速連）");
    else ESP_EARLY_LOGE("husb", "鎖定全速失敗");
    ESP_EARLY_LOGI("husb", "低速前導 %s", USB_UTMI.fc_06.pre_hphy_lsie ? "開" : "沒開成");
}

void __wrap_usb_dwc_hal_core_soft_reset(usb_dwc_hal_context_t *hal)
{
    __real_usb_dwc_hal_core_soft_reset(hal);
    lock_full_speed(hal);
}