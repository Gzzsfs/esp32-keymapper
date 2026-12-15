// 遊戲模式的 USB 識別。網卡、ROM 和固定板號不參加輪換。
#pragma once
#include <stdbool.h>
#include <stdint.h>

// 開關編號與 S3 一致。
enum { ID_SERIAL, ID_PRODUCT, ID_MAKER, ID_INTERFACE, ID_REVISION, ID_PAIR, ID_COUNT };
#define ID_BIT(i) (1u << (i))
typedef struct { char maker[16], interface[16]; uint16_t revision; } usbid_labels_t;

#define USBID_LEN 18                        // "B-" 加 16 位十六進位。長度和 MAC（12 位）不同，APP 靠這個分辨

// 放在 RTC 記憶體：軟體重新開機（換模式、網頁改設定）沿用同一個序號，斷電就沒了
typedef struct { uint32_t magic; uint8_t rnd[8]; uint32_t check; } usbid_rec_t;

unsigned usbid_pair_index(const usbid_rec_t *r, unsigned count, bool rotate);
void usbid_labels(usbid_labels_t *out, unsigned mask, const usbid_rec_t *r);
bool usbid_ok(const usbid_rec_t *r);
void usbid_seal(usbid_rec_t *r, const uint8_t rnd[8]);
// B 板 USB 產品名，隨機尾碼與序號分開產生。
#define USBID_NAME_LEN 7
void usbid_product(char out[USBID_NAME_LEN + 1], const usbid_rec_t *r);
void usbid_serial(char out[USBID_LEN + 1], const usbid_rec_t *r);

// 唯讀查詢（EP0，兩種模式都能用）：序號會換的時候，APP 用它認板，燒錄前核對是不是同一塊。
//   bmRequestType 0xC0、bRequest 0x4E、wValue 0、wIndex 0、wLength 24
//   回覆 "CHYB"、結構版本 1、長度 24、板型（2 = B，3 = P4）、模式（0 Android 1 iOS）、序號（0 固定 1 每次更換）、APP 協議版本、0、0、
//   板號 12 byte = SHA-256("CHY-B-v1" + MAC 6 byte) 的前 12 byte
#define USBID_REQ 0x4E
#define USBID_INFO 24
#define USBID_SEED 14
bool usbid_query(uint8_t type, uint8_t request, uint16_t value, uint16_t index, uint16_t length);
void usbid_seed(uint8_t out[USBID_SEED], const uint8_t mac[6]);      // 拿去算 SHA-256 的內容
void usbid_info(uint8_t out[USBID_INFO], uint8_t board, bool ios, bool fresh, uint8_t proto, const uint8_t digest[12]);

// RTC 留存，不把每次上電的資料寫到 Flash。
typedef struct { usbid_rec_t serial, product, labels, pair; } usbid_state_t;
typedef struct {
    char product[20], serial[USBID_LEN + 1];
    usbid_labels_t labels;
    uint16_t vid, pid;
} usbid_profile_t;
void usbid_prepare(usbid_profile_t *out, usbid_state_t *state, unsigned mask, bool cold,
                   bool p4, bool ios, const uint8_t mac[6], void (*random8)(uint8_t *));
