// S3-A 專用，實作在 input-side/s3-hub.patch。只有 USB 主機任務接觸各個 port 物件。
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define S3_USB_CHANNELS 8
static inline bool s3_aux_room(unsigned used) { return used < S3_USB_CHANNELS - 2; }

// HCD 內鎖定後讀取已佔用的 pipe，包含正枚舉的 EP0、Hub 狀態端點和多端點介面。
unsigned s3_channels(void);
// 只限制呼叫任務這次申請的附帶端點，不阻擋 USB 主機任務開 EP0。
void s3_reserve_channels(bool reserve);
// 只在 USB 主機任務的配置描述符回呼內呼叫。
bool s3_skip_port(const void *parent, uint8_t port);
// 只在 Hub 的控制傳輸完成回呼內使用。回傳 false 時交回 IDF 的整座 Hub 錯誤處理。
bool s3_port_control_error(void *port, uint8_t request, uint8_t feature);
void s3_port_hub_overcurrent(void *port, bool over);
unsigned s3_failed_ports(void);
unsigned s3_pending_ports(void);
bool s3_hub_overcurrent(void);
