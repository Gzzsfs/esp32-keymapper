// P4 單板的板載 RGB 燈。接手機後 FUSB 不能再看日誌，靠燈色判斷卡在哪一段：
//   青 = 調鍵位模式（USB 網卡）：常亮 = 手機認到網卡了，閃 = 還沒
//   紫 = 手機還沒接上（測試版沒有手機，不會亮紫）
//   紅 = HUSB 沒有設備｜黃 = 有設備但還沒認到鍵鼠｜藍 = 只認到鍵盤或滑鼠其中一個｜綠 = 都認到｜白 = 正在按鍵或移動滑鼠
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/rmt_tx.h"
#include "esp_log.h"
#include "kminput.h"
#include "soc/usb_dwc_struct.h"
#include "usb.h"
#include "usb_net.h"

#define LED_GPIO 51                         // WS2812

static rmt_channel_handle_t led_ch;
static rmt_encoder_handle_t led_enc;

static void led_init(void)
{
    // 10 MHz 計時：0 = 高 0.4 us 低 0.8 us，1 = 高 0.8 us 低 0.4 us
    const rmt_bytes_encoder_config_t e = {
        .bit0 = {.level0 = 1, .duration0 = 4, .level1 = 0, .duration1 = 8},
        .bit1 = {.level0 = 1, .duration0 = 8, .level1 = 0, .duration1 = 4},
        .flags.msb_first = 1,
    };
    const rmt_tx_channel_config_t c = {.gpio_num = LED_GPIO, .clk_src = RMT_CLK_SRC_DEFAULT,
                                       .resolution_hz = 10 * 1000 * 1000, .mem_block_symbols = 48, .trans_queue_depth = 2};
    if (rmt_new_bytes_encoder(&e, &led_enc) != ESP_OK || rmt_new_tx_channel(&c, &led_ch) != ESP_OK ||
        rmt_enable(led_ch) != ESP_OK) {
        led_ch = NULL;
        ESP_LOGW("led", "RGB 燈初始化失敗，只能看日誌");
    }
}

static void led_show(uint32_t rgb)
{
    static uint32_t shown = UINT32_MAX;
    if (!led_ch || rgb == shown) return;
    const uint8_t grb[3] = {rgb >> 8, rgb >> 16, rgb};
    const rmt_transmit_config_t t = {0};
    if (rmt_transmit(led_ch, led_enc, grb, sizeof grb, &t) == ESP_OK && rmt_tx_wait_all_done(led_ch, 20) == ESP_OK)
        shown = rgb;
}

static void led_task(void *phone)
{
    kmlink_state_t now, prev = {0};
    int active = 0;                         // 白燈還要亮幾輪（每輪 10 ms）
    led_init();
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(10));
        kminput_snapshot(&now);
        const bool kb = now.flags & KMLINK_F_KEYBOARD, ms = now.flags & KMLINK_F_MOUSE;
        if (now.mods != prev.mods || now.buttons != prev.buttons || memcmp(now.keys, prev.keys, 6) ||
            now.x != prev.x || now.y != prev.y) active = 10;
        else if (active) active--;
        prev = now;
        if (phone && p4_net_mode()) {
            led_show(active ? 0x181818 : p4_net_linked() || xTaskGetTickCount() / pdMS_TO_TICKS(400) % 2 ? 0x002020 : 0);
            continue;
        }
        led_show(phone && !usb_mounted() ? 0x180020 : (kb || ms) && active ? 0x181818 : kb && ms ? 0x002000 :
                 kb || ms ? 0x000028 : USB_DWC_HS.hprt_reg.prtconnsts ? 0x201400 : 0x200000);
    }
}

void p4_led_start(bool phone)
{
    xTaskCreatePinnedToCore(led_task, "led", 3072, phone ? (void *)1 : NULL, 1, NULL, 0);
}
