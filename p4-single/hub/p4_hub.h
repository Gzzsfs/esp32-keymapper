// P4 一般版，實作見 p4-hub.patch。埠物件只由 IDF USB 主機任務持有。
#pragma once
#include <stdbool.h>
#include <stdint.h>

// 只在同一 USB 主機任務的枚舉狀態機中呼叫，不儲存 parent。
void p4_ls_short_failed(const void *parent, uint8_t port);
bool p4_ls_address_first(const void *parent, uint8_t port);
// 只在 USB 主機任務的配置描述符回呼內呼叫。
bool p4_skip_port(const void *parent, uint8_t port);
// 只在 Hub 的控制傳輸完成回呼內使用。回傳 false 時交回 IDF 的整座 Hub 錯誤處理。
bool p4_port_control_error(void *port, uint8_t request, uint8_t feature);
void p4_port_hub_overcurrent(void *port, bool over);
unsigned p4_failed_ports(void);
unsigned p4_pending_ports(void);
bool p4_hub_overcurrent(void);
// 外接 Hub 在建立下游埠前失敗。僅供狀態提示，拔掉該 Hub 即清除。
bool p4_hub_setup_failed(void);
