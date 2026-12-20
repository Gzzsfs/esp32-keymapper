// P4 單板的「調鍵位模式」：P4 沒有 Wi-Fi，改成從 FUSB 變成一張 USB 有線網卡（CDC-NCM，iOS／macOS／Windows／Linux 內建支援），
// 手機打開 http://192.168.4.1/CHY.html 調鍵位。這時不是觸控裝置；按 BOOT 或網頁的「完成」重新開機，變回觸控裝置。
#pragma once
#include <stdbool.h>
#include <stdint.h>

bool p4_net_mode(void);                     // 這次開機是不是調鍵位模式（第一次呼叫時決定，之後不變）
void p4_net_reboot(bool net);               // 重新開機，net = 進調鍵位模式；否則回遊戲
bool p4_net_start(void);                    // 網卡、IP 和 DHCP；成功後就能開網頁伺服器
bool p4_net_linked(void);                   // 手機已經認到網卡
// 遊戲模式和網頁不能同時用，所以把這次遊戲模式「曾連上 USB、完成的 HID 傳輸數、嘗試重接次數」留在重新開機不會清的記憶體，網頁打開時看得到
void p4_session_save(bool linked, uint32_t reports, unsigned cuts);
void p4_session_last(int *state, uint32_t *reports, unsigned *cuts);       // state = -1：沒有紀錄
