// 解析鼠標的 HID 報告描述符，支持 Report ID、16 位位移和側鍵。純 C，可在電腦上測試。
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct { uint16_t bit; uint8_t size; } hid_field_t;   // size = 0 表示沒有

typedef struct {
    uint8_t report_id;            // 0 = 報告不帶 ID
    hid_field_t buttons;          // size = 按鍵數
    hid_field_t x, y, wheel;
} mouse_layout_t;

typedef struct {
    uint8_t buttons;
    int32_t dx, dy, wheel;
} mouse_report_t;

// 找出所有含相對 X/Y 的鼠標報告，每個 Report ID 一份，最多 max 份，回傳份數。
// 有的接收器宣告兩種鼠標報告（不同 ID），實際只送後面那種，只認第一種就會「認到了但不動」
int mouse_parse_all(const uint8_t *desc, size_t len, mouse_layout_t *out, int max);
// 只要第一份
bool mouse_parse_descriptor(const uint8_t *desc, size_t len, mouse_layout_t *out);
// 報告不屬於此佈局（ID 不同或太短）時回傳 false
bool mouse_decode(const mouse_layout_t *m, const uint8_t *data, size_t len, mouse_report_t *out);
