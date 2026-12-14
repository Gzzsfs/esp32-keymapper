// 電腦端測試：./tests/run.sh
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../common/kmlink/kmlink.h"
#include "../input-side/components/kminput/mouse_parser.h"

static size_t unhex(const char *h, uint8_t *o)
{
    size_t n = strlen(h) / 2;
    for (size_t i = 0; i < n; i++) { unsigned v; sscanf(h + 2 * i, "%2x", &v); o[i] = v; }
    return n;
}

static void test_mouse(void)
{
    uint8_t d[512]; mouse_layout_t m; mouse_report_t r;
    // MCHOSE A5 V2 Ultra 的真實描述符
    size_t n = unhex("05010902a10185010901a1000509190129051500250195057501810295017503810105010930093116018026ff7f75109502810609381581257f750895018106050c0a38021581257f750895018106c0c0", d);
    assert(mouse_parse_descriptor(d, n, &m));
    assert(m.report_id == 1 && m.buttons.bit == 0 && m.buttons.size == 5);
    assert(m.x.bit == 8 && m.x.size == 16 && m.y.bit == 24 && m.y.size == 16);
    assert(m.wheel.bit == 40 && m.wheel.size == 8);
    uint8_t rep[] = {1, 0x11, 0x2C, 0x01, 0x0C, 0xFE, 0xFF, 0x00};   // 左鍵+前進, +300, -500, 滾輪 -1
    assert(mouse_decode(&m, rep, sizeof rep, &r));
    assert(r.buttons == 0x11 && r.dx == 300 && r.dy == -500 && r.wheel == -1);
    rep[0] = 2; assert(!mouse_decode(&m, rep, sizeof rep, &r));
    rep[0] = 1; assert(!mouse_decode(&m, rep, 3, &r));

    // 標準 Boot 鼠標（3 鍵、8 位、無 ID）
    n = unhex("05010902a1010901a100050919012903150025019503750181029501750581010501093009311581257f750895028106c0c0", d);
    assert(mouse_parse_descriptor(d, n, &m) && m.report_id == 0 && m.buttons.size == 3 && m.x.size == 8 && !m.wheel.size);
    uint8_t b[] = {1, 0xFF, 5};
    assert(mouse_decode(&m, b, 3, &r) && r.dx == -1 && r.dy == 5 && r.wheel == 0);

    // 12 位 X/Y
    n = unhex("05010902a1010901a100050919012908150025019508750181020501093009311601f826ff07750c95028106c0c0", d);
    assert(mouse_parse_descriptor(d, n, &m) && m.x.bit == 8 && m.x.size == 12 && m.y.bit == 20);
    uint8_t t[] = {0, 0xFE, 0x3F, 0x00};                             // x = -2, y = 3
    assert(mouse_decode(&m, t, 4, &r) && r.dx == -2 && r.dy == 3);
    // 2.4G 組合接收器：鼠標在 Report ID 6，前面還有其他集合
    n = unhex("050c0901a101850319002a3c031500263c03950175108100c005010980a101850205011981298315002501950375018102950175058101c005010906a101850105071500250119002977957875018102c005010902a10185060901a1000509190129031500250195057501810295017503810105010930093109381581257f750895038106c0c006ffff0901a10185050901150026ff00750895038102c0", d);
    assert(mouse_parse_descriptor(d, n, &m) && m.report_id == 6 && m.x.bit == 8 && m.y.bit == 16 && m.wheel.bit == 24);

    // 鍵盤描述符不能誤判成鼠標
    n = unhex("05010906a101050719e029e71500250195087501810295017508810395067508150026ff00050719002aff0081002501950575010508190129059102950175039103c0", d);
    assert(!mouse_parse_descriptor(d, n, &m));
    // 任意截斷和隨機資料都不能越界（配合 ASan）
    srand(1);
    for (int i = 0; i < 200000; i++) {
        size_t l = rand() % 64; uint8_t *p = malloc(l ? l : 1);
        for (size_t k = 0; k < l; k++) p[k] = rand();
        if (mouse_parse_descriptor(p, l, &m)) mouse_decode(&m, p, l, &r);
        free(p);
    }
}

static bool same(const kmlink_state_t *a, const kmlink_state_t *b)
{
    return a->session == b->session && a->seq == b->seq && a->mods == b->mods && !memcmp(a->keys, b->keys, 6) &&
           a->buttons == b->buttons && a->x == b->x && a->y == b->y && a->wheel == b->wheel && a->flags == b->flags;
}

static void test_link(void)
{
    kmlink_rx_t rx = {0}; kmlink_state_t prev, s = {7, 1, 2, {4, 0xA5, 0x5A, 0xA5}, 3, 0xA55A, 65535, 9, 3}, r;
    uint8_t f[KMLINK_FRAME_LEN]; int ok = 0;
    kmlink_encode(&s, f);
    for (int i = 0; i < KMLINK_FRAME_LEN; i++) if (kmlink_feed(&rx, f[i], &r)) ok++;
    assert(ok == 1 && same(&s, &r));

    // 隨機雜訊、掉 byte、壞 byte：不能解出錯誤的幀，線路恢復後必須重新同步
    srand(2); int good = 0, late = 0, bad_frames = 0, clean = 0;
    for (int i = 0; i < 100000; i++) {
        prev = s; s.seq = i; s.x = rand(); s.y = rand(); s.keys[2] = rand(); kmlink_encode(&s, f);
        int mode = rand() % 10, at = rand() % KMLINK_FRAME_LEN;
        if (mode > 1) clean++;
        if (mode == 1) f[at] ^= 1 << (rand() % 8);
        for (int k = 0; k < KMLINK_FRAME_LEN; k++) {
            if (mode == 0 && k == at) continue;
            if (kmlink_feed(&rx, f[k], &r)) { if (same(&s, &r)) good++; else if (same(&prev, &r)) late++; else bad_frames++; }
        }
    }
    printf("link: 乾淨幀 %d，收到 %d，遲到但內容正確 %d，錯誤幀 %d\n", clean, good, late, bad_frames);
    assert(bad_frames == 0 && good > clean * 85 / 100);
}

int main(void) { test_mouse(); test_link(); puts("全部通過"); }
