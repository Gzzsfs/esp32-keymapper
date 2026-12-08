// USB 複合裝置：介面 0 觸控屏、介面 1 鼠標+鍵盤、介面 2 給 APP 用的數據通道
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "mapper.h"

void usb_init(void);
// 送出目前觸點（座標已轉成手機直屏方向）。沒有變化時不送；USB 忙時回傳 false，下次再試。
bool usb_send_touch(const touch_t panel[MAPPER_SLOTS], uint32_t now_ms, uint8_t min_ms);
bool usb_send_mouse(uint8_t buttons, int32_t dx, int32_t dy, int32_t wheel);
// 標準 8 byte 鍵盤報告：修飾鍵、保留、6 個按鍵。沒有變化時不送；USB 忙時下次再試。
void usb_send_keyboard(const uint8_t report[8]);
uint32_t usb_touch_reports(void);
bool usb_mounted(void);                     // 手機已經把板子當成 USB 裝置接上
void usb_touch_stats(uint32_t *busy, uint32_t *max_gap, uint32_t *downs);
