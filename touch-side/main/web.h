// S3-B 的 Wi-Fi 熱點和網頁版鍵位編輯（http://192.168.4.1/CHY.html）。按 BOOT 開關熱點，燈亮藍色表示開著
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "mapper.h"

void web_start(void);
void web_keep_alive(void);                      // 更新固件時一直呼叫，熱點才不會因為閒置關掉
void web_reboot(void);                          // 更新寫好了：稍後重開，網頁會自動連回來
#ifndef KM_SINGLE
const char *web_ssid(void);                     // 熱點名稱
bool web_set_pass(const uint8_t *s, uint16_t n);   // 改熱點密碼：8 到 63 個可見 ASCII，存檔後才套用
#endif
void web_key_event(uint8_t code, bool down);    // 編輯中按下的鍵，給網頁綁定用；可從其他任務呼叫

// 由 main.c 實作
void app_touches(touch_t out[MAPPER_SLOTS]);
