#include "usb_net.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_netif_net_stack.h"
#include "esp_system.h"
#include "tinyusb.h"
#include "tinyusb_net.h"
#include "ota.h"
#include "usb.h"

static const char *TAG = "usbnet";

// ---------------------------------------------------------------- 模式

#define NET_MAGIC 0x50344E45u
static RTC_NOINIT_ATTR uint32_t net_boot;   // 重新開機後還在，斷電就沒了：插電一律從遊戲模式開始

bool p4_net_mode(void)
{
    static int8_t mode = -1;
    if (mode < 0) {
        // 剛更新完一定進網頁：換了固件 net_boot 的位址可能不同，記號讀不到；也要確認新固件還能再更新
        mode = ota_pending() || (net_boot == NET_MAGIC && esp_reset_reason() == ESP_RST_SW);
        net_boot = 0;                       // 只用一次：調鍵位模式出問題重開時會回到遊戲模式
    }
    return mode;
}

void p4_net_reboot(bool net)
{
    ESP_LOGI(TAG, "重新開機，%s", net ? "進調鍵位模式" : "回遊戲模式");
    net_boot = net ? NET_MAGIC : 0;
    usb_disconnect();                       // 先讓手機看到板子拔掉了，重開後才會重新認
    vTaskDelay(pdMS_TO_TICKS(300));
    esp_restart();
}

#define LAST_MAGIC 0x4C415354u
static RTC_NOINIT_ATTR struct { uint32_t magic, reports; uint16_t cuts, linked, check; } last;
static uint16_t last_sum(void) { return (uint16_t)(0x5A5A ^ last.reports ^ last.reports >> 16 ^ last.cuts ^ last.linked << 8); }

void p4_session_save(bool linked, uint32_t reports, unsigned cuts)
{
    // 調鍵位也會跑映射迴圈，但 USB 此時是網卡。不能用網卡的零值蓋掉上局。
    if (p4_net_mode()) return;
    static bool ever;
    ever |= linked;                         // 按 BOOT 前手機可能剛好鎖屏，這次有連上過就算
    last.magic = LAST_MAGIC;
    last.reports = reports;
    last.cuts = cuts;
    last.linked = ever;
    last.check = last_sum();
}

void p4_session_last(int *state, uint32_t *reports, unsigned *cuts)
{
    const bool ok = last.magic == LAST_MAGIC && last.check == last_sum();
    *state = ok ? last.linked != 0 : -1;
    *reports = ok ? last.reports : 0;
    *cuts = ok ? last.cuts : 0;
}

// ---------------------------------------------------------------- USB 描述符

#define NET_VID 0x303A
#define NET_PID 0x4016                      // 和觸控模式（0x4010、0x4015）分開，手機才不會沿用記住的描述符
#define STR_MAC 5                           // esp_tinyusb 固定把 MAC 放在這個編號（只開 HID、廠商、NCM 時）

static char serial[13], host_mac_str[13];
static const tusb_desc_device_t device_desc = {
    .bLength = sizeof(tusb_desc_device_t), .bDescriptorType = TUSB_DESC_DEVICE, .bcdUSB = 0x0200,
    .bDeviceClass = TUSB_CLASS_MISC, .bDeviceSubClass = MISC_SUBCLASS_COMMON, .bDeviceProtocol = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = NET_VID, .idProduct = NET_PID, .bcdDevice = 0x0100,
    .iManufacturer = 1, .iProduct = 2, .iSerialNumber = 3, .bNumConfigurations = 1,
};
static const char *strings[] = {(const char[]){0x09, 0x04}, "CHY Lab", "P4 Key Setup", serial, "P4 Key Setup", host_mac_str};
static const uint8_t config_desc[] = {
    TUD_CONFIG_DESCRIPTOR(1, 2, 0, TUD_CONFIG_DESC_LEN + TUD_CDC_NCM_DESC_LEN, 0, 100),     // 100 mA：和 iOS 觸控模式相同
    TUD_CDC_NCM_DESCRIPTOR(0, 4, STR_MAC, 0x81, 64, 0x02, 0x82, 64, CFG_TUD_NET_MTU),
};

// ---------------------------------------------------------------- 網卡 <-> lwIP

static esp_netif_t *netif;

static esp_err_t on_usb_rx(void *buf, uint16_t len, void *ctx)      // 在 TinyUSB 任務裡
{
    if (!netif) return ESP_OK;
    void *copy = malloc(len);
    if (!copy) return ESP_ERR_NO_MEM;                               // 丟掉這一包，TCP 會重送
    memcpy(copy, buf, len);
    return esp_netif_receive(netif, copy, len, NULL);               // 用完（或失敗）由 free_rx 釋放
}

static void free_rx(void *h, void *buf) { free(buf); }

static esp_err_t transmit(void *h, void *buf, size_t len)           // 在 lwIP 任務裡
{
    if (!tud_ready()) return ESP_OK;                                // 沒接手機：丟掉
    for (int i = 0; i < 30; i++) {                                  // 傳送緩衝滿了就等一下，不要丟包等 TCP 逾時重送
        esp_err_t e = tinyusb_net_send_sync(buf, len, NULL, pdMS_TO_TICKS(100));
        if (e != ESP_FAIL) return e;
        vTaskDelay(1);
    }
    return ESP_FAIL;
}

#define TRY(x) do { esp_err_t e_ = (x); if (e_ != ESP_OK) { ESP_LOGE(TAG, "%s：%s", #x, esp_err_to_name(e_)); return false; } } while (0)

bool p4_net_start(void)
{
    uint8_t mac[6];
    TRY(esp_efuse_mac_get_default(mac));
    snprintf(serial, sizeof serial, "%02X%02X%02X%02X%02X%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    // 兩端各一個本地管理的 MAC（第一個 byte 的 bit1 = 1）：手機那張網卡，和板子自己
    uint8_t host[6] = {0x02, mac[1], mac[2], mac[3], mac[4], mac[5]}, own[6];
    memcpy(own, host, 6);
    own[0] = 0x06;
    snprintf(host_mac_str, sizeof host_mac_str, "%02X%02X%02X%02X%02X%02X", host[0], host[1], host[2], host[3], host[4], host[5]);

    TRY(esp_netif_init());
    // 不給閘道也不給 DNS：手機不會把這張網卡當成上網的出口，遊戲和其他 APP 照樣走 Wi-Fi 或行動網路
    static const esp_netif_ip_info_t ip = {.ip = {ESP_IP4TOADDR(192, 168, 4, 1)}, .netmask = {ESP_IP4TOADDR(255, 255, 255, 0)}};
    static const esp_netif_inherent_config_t base = {
        .flags = ESP_NETIF_DHCP_SERVER | ESP_NETIF_FLAG_AUTOUP, .ip_info = &ip, .if_key = "usbnet", .if_desc = "usb ncm", .route_prio = 10,
    };
    static const esp_netif_driver_ifconfig_t driver = {.handle = (void *)1, .transmit = transmit, .driver_free_rx_buffer = free_rx};
    const esp_netif_config_t cfg = {.base = &base, .driver = &driver, .stack = ESP_NETIF_NETSTACK_DEFAULT_ETH};
    esp_netif_t *n = esp_netif_new(&cfg);
    if (!n) { ESP_LOGE(TAG, "建立網路介面失敗"); return false; }
    TRY(esp_netif_set_mac(n, own));
    esp_netif_action_start(n, 0, 0, 0);
    netif = n;                              // 網路先準備好，再讓手機看到網卡：手機一接上就會要 IP

    tinyusb_net_config_t net = {.on_recv_callback = on_usb_rx};
    memcpy(net.mac_addr, host, 6);
    const tinyusb_config_t usb = {
        .device_descriptor = &device_desc, .string_descriptor = strings,
        .string_descriptor_count = sizeof strings / sizeof strings[0], .configuration_descriptor = config_desc,
    };
    TRY(tinyusb_driver_install(&usb));
    TRY(tinyusb_net_init(TINYUSB_USBDEV_0, &net));
    ESP_LOGI(TAG, "調鍵位模式：手機打開 http://192.168.4.1/CHY.html");
    return true;
}

bool p4_net_linked(void) { return tud_mounted(); }
