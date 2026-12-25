// 從網頁更新固件：S3-B 經 Wi-Fi 熱點，P4 經 USB 網卡。S3-B 和 P4 同一份，改了兩棵樹都要換。
// 閃存分兩個程式區，新固件寫進沒在用的那個；開機後網頁打得開才算成功，否則啟動程式退回原來的。
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_http_server.h"

bool ota_pending(void);                     // 剛更新完第一次開機，還沒確認能用
// 每次迴圈呼叫：web_up = 網頁伺服器已經打開；failed = 確定打不開，馬上退回舊版
void ota_confirm(bool web_up, bool failed);
// 用戶自己要重開（按「完成」、切換設定）而且網頁已經有人用過：不用等滿時間，直接算成功，否則會被當成失敗退回
void ota_accept(void);
uint32_t ota_slot_size(void);               // 能放多大的固件；0 = 還是舊分區，要先用電腦燒一次完整固件
const char *ota_slot(void);                 // 現在從哪個程式區開機
esp_err_t ota_post(httpd_req_t *r);         // POST /api/ota，內容是程式映像（不含啟動程式和分區表）
