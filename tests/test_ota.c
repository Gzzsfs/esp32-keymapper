// 無線更新的固件檢查（touch-side/main/ota_image.h）。S3-B 和 P4 同一份。
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "ota_image.h"

static void head(uint8_t h[OTA_HEAD], uint16_t chip, const char *project)
{
    memset(h, 0, OTA_HEAD);
    h[0] = 0xE9; h[12] = chip & 0xFF; h[13] = chip >> 8;
    memcpy(h + 32, (const uint8_t[]){0x32, 0x54, 0xCD, 0xAB}, 4);
    strncpy((char *)h + 80, project, 32);
}

static bool scan(const char *s, size_t n, size_t step)
{
    ota_scan_t m = {0};
    for (size_t i = 0; i < n; i += step) ota_scan(&m, (const uint8_t *)s + i, n - i < step ? n - i : step);
    return m.found;
}

// 三段的假固件，用各種大小的包送進去
static bool walk(const uint8_t *b, uint32_t n, uint32_t step)
{
    ota_walk_t w;
    ota_walk_start(&w, b, n);
    for (uint32_t i = 0; i < n && !w.bad; i += step) ota_walk(&w, b + i, n - i < step ? n - i : step);
    return ota_walk_ok(&w);
}

int main(int argc, char **argv)
{
    {
        static uint8_t b[400];
        const uint32_t len[3] = {260, 0, 40};
        b[1] = 3; b[23] = 1;
        uint32_t at = 24;
        for (int i = 0; i < 3; i++) { b[at + 4] = len[i] & 0xFF; b[at + 5] = len[i] >> 8; at += 8 + len[i]; }
        const uint32_t end = ((at + 16) & ~15u) + 32;
        for (uint32_t step = 1; step <= end; step++) {
            assert(walk(b, end, step));
            assert(!walk(b, end - 1, step) && !walk(b, 200, step) && !walk(b, 26, step));
        }
        b[24 + 7] = 0xFF; assert(!walk(b, end, 7));         // 段長大到會溢位
        b[24 + 7] = 0; b[1] = 0; assert(!walk(b, end, 7));
    }
    uint8_t h[OTA_HEAD];
    head(h, 9, "touch_side");
    assert(ota_check_head(h, 9, "touch_side") == OTA_OK);
    assert(ota_check_head(h, 18, "p4_single") == OTA_CHIP);                 // S3 的固件不能進 P4
    head(h, 9, "input_side");
    assert(ota_check_head(h, 9, "touch_side") == OTA_BOARD);                // 同樣是 S3 晶片的 S3-A
    head(h, 9, "touch_side2");
    assert(ota_check_head(h, 9, "touch_side") == OTA_BOARD);
    head(h, 18, "p4_single");
    assert(ota_check_head(h, 18, "p4_single") == OTA_OK);
    h[32] = 0; assert(ota_check_head(h, 18, "p4_single") == OTA_NOT_APP);   // 啟動程式：有 0xE9，沒有程式說明
    memset(h, 0xFF, sizeof h); assert(ota_check_head(h, 9, "touch_side") == OTA_NOT_APP);

    static const char yes[] = "..KMOTA=1..", twice[] = "KMKMOTA=1", no[] = "KMOTA=0 KMOTA 1 MOTA=1";
    for (size_t step = 1; step < 12; step++) {                              // 字串被切在任何位置都要找得到
        assert(scan(yes, sizeof yes, step));
        assert(scan(twice, sizeof twice, step));
        assert(!scan(no, sizeof no, step));
    }
    // 帶檔名時檢查編好的程式：晶片、專案名、記號
    if (argc == 4) {
        FILE *f = fopen(argv[1], "rb"); assert(f);
        static uint8_t b[4 << 20]; size_t n = fread(b, 1, sizeof b, f); fclose(f);
        assert(n > OTA_HEAD && ota_check_head(b, atoi(argv[2]), argv[3]) == OTA_OK && scan((char *)b, n, 4096) && walk(b, n, 4096) && !walk(b, n - 1, 4096));
        puts("編好的固件能從網頁更新");
    }
    puts("無線更新固件檢查通過");
}
