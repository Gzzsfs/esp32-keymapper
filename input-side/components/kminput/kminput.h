// USB Host 讀取鍵鼠（可經 Hub），整理成 kmlink_state_t。
// S3-A 用它經 UART 送給 S3-B；P4 單板直接交給同一顆晶片上的映射。
#pragma once
#include <stdint.h>
#include "kmlink.h"

// 安裝 USB Host 和 HID 驅動，之後在背景處理插拔。
// peripheral_map：0 = 預設控制器（S3 只有一個；P4 是高速口）；P4 的 BIT0 = 高速口、BIT1 = 全速口。
// core：USB 任務跑在哪個核心。on_change：有新報告、插拔或出錯時呼叫（在 HID 驅動的任務裡，要很快返回）。
void kminput_start(unsigned peripheral_map, int core, void (*on_change)(void));

// 目前狀態：修飾鍵、按鍵、滑鼠鍵、累加位移、flags（鍵盤／滑鼠已連接、傳輸錯誤次數）。不填 session、seq。
void kminput_snapshot(kmlink_state_t *s);

// 診斷：收到的滑鼠報告總數（算回報率用）
uint32_t kminput_mouse_reports(void);
