// P4 單板第一次上板測試（idf.py -B build-test -DKM_NO_PHONE=1 build）：不開手機那邊的 USB，
// FUSB 留給電腦看日誌，確認 HUSB 讀得到鍵鼠：按鍵改變時印一行，滑鼠每秒印回報率和位移。
// 不接電腦時看板載 RGB 燈（status_led.c）。
#include <inttypes.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "kminput.h"
#include "soc/usb_dwc_struct.h"
#include "usb/usb_host.h"

static const char *TAG = "p4test";

// 列出 HUSB 上所有設備（含擴展塢裡的集線器），確認擴展塢有沒有接上、用什麼速度
static void client_cb(const usb_host_client_event_msg_t *msg, void *arg) {}

static void list_devices(usb_host_client_handle_t client)
{
    static const char *const speed[] = {"低速", "全速", "高速"};
    uint8_t addr[16];
    int n = 0;
    usb_host_client_handle_events(client, 0);
    usb_host_device_addr_list_fill(sizeof addr, addr, &n);
    ESP_LOGI(TAG, "HUSB：供電%s 連接%s 啟用%s 鎖全速%s｜設備 %d 個", USB_DWC_HS.hprt_reg.prtpwr ? "開" : "關",
             USB_DWC_HS.hprt_reg.prtconnsts ? "有" : "無", USB_DWC_HS.hprt_reg.prtena ? "是" : "否",
             USB_DWC_HS.hcfg_reg.fslssupp ? "是" : "否", n);
    for (int i = 0; i < n; i++) {
        usb_device_handle_t d;
        usb_device_info_t info;
        const usb_device_desc_t *desc;
        if (usb_host_device_open(client, addr[i], &d) != ESP_OK) continue;
        if (usb_host_device_info(d, &info) == ESP_OK && usb_host_get_device_descriptor(d, &desc) == ESP_OK)
            ESP_LOGI(TAG, "  設備 %u：%04X:%04X 類別 %02X %s", addr[i], desc->idVendor, desc->idProduct,
                     desc->bDeviceClass, info.speed <= USB_SPEED_HIGH ? speed[info.speed] : "?");
        usb_host_device_close(client, d);
    }
}

static void hosttest_task(void *arg)
{
    kmlink_state_t now, prev = {0};
    uint32_t last_reports = 0;
    usb_host_client_handle_t client = NULL;
    const usb_host_client_config_t ccfg = {.max_num_event_msg = 8, .async = {.client_event_callback = client_cb}};
    uint16_t last_x = 0, last_y = 0;
    for (int tick = 1;; tick++) {
        vTaskDelay(pdMS_TO_TICKS(10));
        kminput_snapshot(&now);
        if (now.mods != prev.mods || now.buttons != prev.buttons || memcmp(now.keys, prev.keys, 6) || (now.flags & 3) != (prev.flags & 3))
            ESP_LOGI(TAG, "鍵盤%s 滑鼠%s｜修飾鍵 %02X  按鍵 %02X %02X %02X %02X %02X %02X  滑鼠鍵 %02X",
                     now.flags & KMLINK_F_KEYBOARD ? "有" : "無", now.flags & KMLINK_F_MOUSE ? "有" : "無", now.mods,
                     now.keys[0], now.keys[1], now.keys[2], now.keys[3], now.keys[4], now.keys[5], now.buttons);
        prev = now;
        if (!client && usb_host_client_register(&ccfg, &client) != ESP_OK) client = NULL;
        if (client && tick % 200 == 0) list_devices(client);
        if (tick % 100) continue;
        uint32_t n = kminput_mouse_reports();
        if (n != last_reports)
            ESP_LOGI(TAG, "滑鼠 %" PRIu32 " 次/秒  位移 (%d, %d)  USB 錯誤累計 %u", n - last_reports,
                     (int16_t)(now.x - last_x), (int16_t)(now.y - last_y), (unsigned)(now.flags >> KMLINK_F_ERR_SHIFT));
        last_reports = n;
        last_x = now.x;
        last_y = now.y;
    }
}

void p4_hosttest_start(void)
{
    xTaskCreatePinnedToCore(hosttest_task, "p4test", 4096, NULL, 2, NULL, 1);
}
