// 鍵鼠沒認到時：判斷原因（經 kmlink 的 diag 告訴 S3-B 和 APP），並決定什麼時候讓 USB 口重新上電再認一次。
// ESP-IDF 的 USB 主機識別失敗後會把口停用，等人拔插；很多用戶的「插上了卻偵測不到」就是停在這裡（2026-12-15）。
// 純函式，tests/test_host.c 在電腦上測。
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif

typedef struct {
    bool conn;          // USB 口上有東西（D+ 或 D- 被拉高）
    bool kbd, mouse;    // 已經能用的。鍵盤自帶的「鼠標介面」這類還沒送過資料的不算，見 iface_order.h
    bool idle;          // 這兩秒沒有按鍵也沒有移動
    bool over;          // 板上限流開關或 P4 外接 Hub 回報過流
    uint8_t devices;    // 驅動知道的設備，包括識別失敗的
    uint8_t ready;      // 其中識別完成的
    uint8_t hubs;
#ifdef KM_P4_HUB
    bool hub_error;     // Hub 本身無法建立下游埠，和個別埠的失敗數分開
    uint8_t pending;    // 尚未建立 USBH 物件的埠也可能在上電或重試
#endif
    uint8_t fails;      // P4 一般版只計仍失敗的埠，其餘版本記累積次數。驅動刪除設備後，從 devices 看不出來
    uint8_t channels;   // 用掉的 USB 通道（S3 共 8 個、P4 高速口 16 個）：每個設備 1 個、Hub 再加 1 個、每個開著的介面 1 個
} usb_seen_t;

typedef struct {
    uint32_t since, gone;
    uint8_t tries, devices, ready, have;
#ifdef KM_P4_HUB
    uint8_t pending, fails;
#endif
    uint8_t best;       // 試到現在認到過的。重新連接時東西會先消失再回來，不能當成新插的、把次數清零
    bool cut;           // 剛要求重新連接
} usb_watch_t;

#if CONFIG_IDF_TARGET_ESP32P4
#define USB_CHANNELS 16     // 高速口（HUSB）
#else
#define USB_CHANNELS 8
#endif

// 回傳 true = 現在讓 USB 口重新上電。*diag 填入 KMLINK_D_*
bool usb_watch(usb_watch_t *w, const usb_seen_t *s, uint32_t now, uint8_t *diag);

// 設備的配置描述符裡有沒有鍵鼠（HID）或 Hub 介面。都沒有的（擴展塢的讀卡器、網卡等）不用接，把 USB 通道留給鍵鼠
bool usb_config_useful(const uint8_t *d, size_t len);

// 把 HID 介面的輸出端點（鍵盤燈用，這裡不用）從配置描述符裡拿掉：驅動佔用介面時每個端點都要一個 USB 通道，
// 通道用完時整個介面就打不開。輪詢間隔寫成 0 的也改成 10 ms，不然驅動不接
void usb_config_trim(uint8_t *d, size_t len);
