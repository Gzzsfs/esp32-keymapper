// 與手機 APP 的通訊（USB 廠商介面）。幀：AB CD 命令 長度(2，小端) 內容
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum {
    APP_SET_PROFILE = 0x01,    // 內容 = profile 二進位；回覆 81 [1=成功 0=格式錯誤 2=已套用但存檔失敗]
    APP_GET_PROFILE = 0x02,    // 回覆 82 [profile 二進位，可能為空]
    APP_SET_EDIT    = 0x03,    // [0/1] 編輯模式：停止觸控，鼠標當普通鼠標，並回報按鍵
    APP_PING        = 0x04,    // 回覆 84 [協議版本, 旗標]；編輯模式需每秒 ping，否則 3 秒後自動退出
    APP_SET_ROTATION = 0x05,   // [0..3] 螢幕方向改變時由 APP 通知
    APP_CURSOR_ENABLE = 0x06, // 懸浮窗每秒續期，0 關閉
    APP_CURSOR_RATE = 0x07,   // [每秒幀數 30..240] 游標的畫面更新率，板子以兩倍頻率送出位置
    APP_CURSOR = 0x91,        // flags (顯示、按下), x/y 各 16 位小端，遊戲方向
    APP_KEY_EVENT   = 0x90,    // S3-B -> APP：[代碼, 1=按下 0=鬆開]
};
#define APP_PROTOCOL_VERSION 1
// PING 回覆的旗標：bit0 S3-A 連線 bit1 鍵盤 bit2 鼠標 bit3 編輯模式 bit4 遊戲模式 bit5 有鍵位

// 由 main.c 實作
uint8_t app_on_set_profile(const uint8_t *data, uint16_t len);
uint16_t app_on_get_profile(uint8_t *out, uint16_t max);
void app_on_edit(bool on);
void app_on_rotation(uint8_t rotation);
uint8_t app_on_flags(void);

void app_cursor_enable(bool on);
void app_cursor_rate(uint8_t fps);
void app_cursor_state(uint8_t out[5]);
void applink_start(void);
void applink_key_event(uint8_t code, bool down);    // 可從其他任務呼叫
