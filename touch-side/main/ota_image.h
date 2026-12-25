// 無線更新的固件檢查，不碰硬體，tests/test_ota.c 直接測。S3-B 和 P4 同一份，改了兩棵樹都要換。
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// 固件檔裡留一個 "KMOTA=1"：有這個字串的固件開機後會確認自己能用。沒有的（舊固件）寫進去也沒人確認，
// 下次插電啟動程式就會退回，看起來像「更新了又變回去」，所以一開始就拒絕。
#define OTA_MARK "KMOTA=1"
#define OTA_HEAD 288                        // 映像檔頭 24 ＋ 段檔頭 8 ＋ esp_app_desc_t 256

typedef enum { OTA_OK = 0, OTA_NOT_APP, OTA_CHIP, OTA_BOARD } ota_check_t;

// 前 288 byte：是不是程式、晶片對不對、是不是這塊板的固件（S3-A 和 S3-B 晶片相同，要看專案名）
static inline ota_check_t ota_check_head(const uint8_t h[OTA_HEAD], uint16_t chip, const char *project)
{
    static const uint8_t desc_magic[4] = {0x32, 0x54, 0xCD, 0xAB};
    if (h[0] != 0xE9 || memcmp(h + 32, desc_magic, 4)) return OTA_NOT_APP;
    if ((h[12] | h[13] << 8) != chip) return OTA_CHIP;
    return strncmp((const char *)h + 80, project, 32) ? OTA_BOARD : OTA_OK;
}

// 邊收邊沿著段檔頭往下走，算出整份該有多長。檔案少一截時，後面會接到閃存裡上一次留下的內容，
// esp_ota_end 讀到亂七八糟的段長會直接 assert 重啟（2026-12-26 模擬器實測），所以要先自己擋下來
typedef struct { uint32_t pos, next, total; uint8_t left, hash, hd[8]; bool bad; } ota_walk_t;
static inline void ota_walk_start(ota_walk_t *w, const uint8_t h[24], uint32_t total)
{
    *w = (ota_walk_t){.next = 24, .total = total, .left = h[1], .hash = h[23], .bad = !h[1] || h[1] > 16};
}
static inline void ota_walk(ota_walk_t *w, const uint8_t *d, uint32_t n)
{
    while (w->left && !w->bad) {
        for (uint32_t i = w->pos > w->next ? w->pos : w->next; i < w->pos + n && i < w->next + 8; i++) w->hd[i - w->next] = d[i - w->pos];
        if (w->pos + n < w->next + 8) break;                // 這個段檔頭還沒收完
        const uint32_t len = w->hd[4] | w->hd[5] << 8 | w->hd[6] << 16 | (uint32_t)w->hd[7] << 24, at = w->next + 8;
        if (at > w->total || len > w->total - at) { w->bad = true; break; }
        w->next = at + len;
        w->left--;
    }
    w->pos += n;
}
// 最後補到 16 的倍數（含 1 byte 校驗），再接 32 byte 的 SHA-256
static inline bool ota_walk_ok(const ota_walk_t *w)
{
    return !w->bad && !w->left && w->pos == w->total && ((w->next + 16) & ~15u) + (w->hash ? 32 : 0) <= w->total;
}

// 邊收邊找 OTA_MARK，字串可能跨兩包。開頭的 K 不會在中間重複，配不上時只要看這個字是不是新的開頭
typedef struct { uint8_t matched; bool found; } ota_scan_t;
static inline void ota_scan(ota_scan_t *s, const uint8_t *d, size_t n)
{
    static const char mark[] = OTA_MARK;
    for (size_t i = 0; i < n && !s->found; i++) {
        if (d[i] == (uint8_t)mark[s->matched]) s->matched++;
        else s->matched = d[i] == (uint8_t)mark[0];
        s->found = s->matched == sizeof mark - 1;
    }
}
