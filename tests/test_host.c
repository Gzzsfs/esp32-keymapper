// 電腦端測試：./tests/run.sh
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../common/kmlink/kmlink.h"
#include "../input-side/main/hid_iface.h"
#include "../input-side/main/iface_order.h"
#include "../input-side/main/kbd_parser.h"
#include "../input-side/main/mouse_parser.h"
#include "../input-side/main/usb_watch.h"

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

    // 側鍵分兩段宣告（1..3 一段、4..5 一段）＋頂層集合標成 Pointer（0x00010001）的接收器／軌跡球
    n = unhex("05010901a10105091901290315002501950375018102190429059502750181029501750381010501093009311581257f750895028106c0", d);
    assert(mouse_parse_descriptor(d, n, &m) && m.buttons.bit == 0 && m.buttons.size == 5 && m.x.bit == 8 && m.y.bit == 16);
    uint8_t sb[] = {0x18, 4, 0xFC};                                  // 兩個側鍵按下, +4, -4
    assert(mouse_decode(&m, sb, sizeof sb, &r) && r.buttons == 0x18 && r.dx == 4 && r.dy == -4);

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
           a->buttons == b->buttons && a->x == b->x && a->y == b->y && a->wheel == b->wheel && a->flags == b->flags && a->diag == b->diag;
}

static void test_link(void)
{
    kmlink_rx_t rx = {0}; kmlink_state_t prev, s = {7, 1, 2, {4, 0xA5, 0x5A, 0xA5}, 3, 0xA55A, 65535, 9, 3, 5}, r;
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

static void test_kbd(void)
{
    uint8_t d[512], mods = 0, k[6] = {0}; kbd_layout_t m;
    // 標準 6 鍵鍵盤
    size_t n = unhex("05010906a101050719e029e71500250195087501810295017508810395067508150026ff00050719002aff0081002501950575010508190129059102950175039103c0", d);
    assert(kbd_parse_descriptor(d, n, &m) && !m.has_id);
    const uint8_t a[] = {0x02, 0, 0x1A, 0x04, 0, 0, 0, 0};                       // Shift + W + A
    assert(kbd_decode(&m, a, 8, &mods, k) && mods == 2 && k[0] == 0x1A && k[1] == 4 && !k[2]);
    const uint8_t over[] = {0x02, 0, 1, 1, 1, 1, 1, 1};                          // 按太多鍵：保留上一次
    assert(kbd_decode(&m, over, 8, &mods, k) && k[0] == 0x1A);
    const uint8_t up[8] = {0};
    assert(kbd_decode(&m, up, 8, &mods, k) && !mods && !k[0]);

    // 2.4G 組合接收器：鍵盤在 Report ID 5，修飾鍵 8 位元＋120 鍵位元圖；同一份描述符裡也有鼠標
    n = unhex("050c0901a101850319002a3c031500263c03950175108100c005010980a101850205011981298315002501950375018102950175058101c005010906a101850105071500250119002977957875018102c005010902a10185060901a1000509190129031500250195057501810295017503810105010930093109381581257f750895038106c0c006ffff0901a10185050901150026ff00750895038102c0", d);
    mouse_layout_t mm;
    assert(kbd_parse_descriptor(d, n, &m) && m.has_id && m.n == 1 && m.f[0].id == 1 && mouse_parse_descriptor(d, n, &mm));
    uint8_t r[16] = {1}; r[1 + 0x1A / 8] = 1 << (0x1A % 8); r[1 + 0x2C / 8] |= 1 << (0x2C % 8);       // W、空格
    mods = 2;                                                                                       // 這份報告沒有修飾鍵：不能動
    assert(kbd_decode(&m, r, sizeof r, &mods, k) && k[0] == 0x1A && k[1] == 0x2C && !k[2] && mods == 2);
    r[0] = 6; assert(!kbd_decode(&m, r, sizeof r, &mods, k) && k[0] == 0x1A);                        // 鼠標的報告

    // 修飾鍵和全鍵無衝位元圖在同一份、帶 Report ID
    n = unhex("05010906a1018501050719e029e71500250175019508810205071900296f95708102c0", d);
    assert(kbd_parse_descriptor(d, n, &m) && m.n == 2);
    uint8_t q[16] = {1, 0x01}; for (int u = 4; u < 12; u++) q[2 + u / 8] |= 1 << (u % 8);             // Ctrl + 8 個字母：只留 6 個
    assert(kbd_decode(&m, q, 16, &mods, k) && mods == 1 && k[0] == 4 && k[5] == 9);

    // 鼠標、媒體鍵、電源鍵不能當成鍵盤
    n = unhex("05010902a1010901a100050919012903150025019503750181029501750581010501093009311581257f750895028106c0c0", d);
    assert(!kbd_parse_descriptor(d, n, &m));
    n = unhex("05010980a101850205011981298315002501950375018102950175058101c0", d);
    assert(!kbd_parse_descriptor(d, n, &m));

    // LED (Page 0x08) 之後先寫 Usage Min/Max 再切回 Usage Page 0x07，且外層集合為自定義 0xFF00：不能漏認
    n = unhex("0600ff0901a101050719e029e715002501750195088102050819012905950575019102950175039103150026ff007508950619002aff0005078100c0", d);
    assert(kbd_parse_descriptor(d, n, &m) && !m.has_id);
    const uint8_t led_first[] = {0x01, 0x1A, 0x07, 0, 0, 0, 0};                    // Ctrl + W + D（沒有保留 byte）
    mods = 0; memset(k, 0, sizeof k);
    assert(kbd_decode(&m, led_first, sizeof led_first, &mods, k) && mods == 1 && k[0] == 0x1A && k[1] == 0x07 && !k[2]);

    // 16-bit 鍵碼陣列（Report Size = 16）＋超過 12 個前置獨立按鍵位元欄位
    n = unhex("05010906a10185020507"
              "09e009e109e209e309e409e509e609e709680969096a096b096c096d096e096f"
              "15002501750195108102"
              "150026ff0019002aff00751095048100c0", d);
    assert(kbd_parse_descriptor(d, n, &m) && m.has_id && m.n == 17);
    const uint8_t k16[] = {2, 0x05, 0x00, 0x1A, 0x00, 0x04, 0x00, 0, 0, 0, 0};     // 左 Ctrl + 左 Alt + W + A
    mods = 0; memset(k, 0, sizeof k);
    assert(kbd_decode(&m, k16, sizeof k16, &mods, k) && mods == 5 && k[0] == 0x1A && k[1] == 4 && !k[2]);
    srand(3);
    for (int i = 0; i < 200000; i++) {                                           // 真的描述符隨機改壞，配合 ASan
        uint8_t src[256]; size_t l = unhex("05010906a1018501050719e029e71500250175019508810205071900296f95708102c0", src);
        for (int e = rand() % 6; e > 0; e--) src[rand() % l] = rand();
        l = 1 + rand() % l;
        uint8_t *p = malloc(l); memcpy(p, src, l);
        if (kbd_parse_descriptor(p, l, &m)) kbd_decode(&m, p, rand() % (l + 1), &mods, k);
        free(p);
    }
}

// 無線接收器（2026-12-15 很多用戶反饋無線鍵鼠用不了）：每個介面怎麼讀
static void test_iface(void)
{
    uint8_t d[512]; hid_iface_t f; hid_state_t s;
    // 1. 鍵鼠套裝：介面 0 標準 Boot 鍵盤，介面 1 非 Boot（鼠標 ID 1，16 位位移＋媒體鍵 ID 3＋電源鍵 ID 4）
    size_t n = unhex("05010906a101050719e029e71500250195087501810295017508810395067508150026ff00050719002aff0081002501950575010508190129059102950175039103c0", d);
    assert(hid_iface_boot_keyboard(&f, d, n) && f.kbd && f.fixed && !f.mouse);              // 一般鍵盤照舊切 Boot
    s = (hid_state_t){0};
    const uint8_t key[8] = {0x02, 0, 0x1A, 0, 0, 0, 0, 0};
    assert(!hid_iface_input(&f, key, 8, &s) && s.mods == 2 && s.keys[0] == 0x1A);
    const char *recv = "05010902a10185010901a1000509190129051500250195057501810295017503810105010930093116018026ff7f75109502810609381581257f750895018106c0c0"
                       "050c0901a1018503150026ff0219002aff02751095018100c0"
                       "05010980a10185041500250175019503098109820983810295058101c0";
    n = unhex(recv, d);
    assert(!hid_iface_other(&f, d, n, true, true));                                          // 鍵鼠都有了：不佔通道
    assert(hid_iface_other(&f, d, n, true, false) && f.mouse && !f.kbd);                      // 舊版整個設備有 Boot 就跳過
    assert(!hid_iface_other(&f, d, n, false, true));                                         // 媒體鍵、電源鍵不算鍵盤
    hid_iface_other(&f, d, n, true, false);
    s = (hid_state_t){0};
    const uint8_t mv[] = {1, 0x01, 0xFE, 0xFF, 0x03, 0x00, 0xFF};
    assert(hid_iface_input(&f, mv, sizeof mv, &s) && s.buttons == 1 && s.dx == -2 && s.dy == 3 && s.wheel == -1);
    const uint8_t vol[] = {3, 0xE9, 0x00};
    assert(!hid_iface_input(&f, vol, sizeof vol, &s) && s.dx == -2 && s.buttons == 1);       // 媒體鍵不影響鼠標

    // 2. 鍵盤和鼠標在同一個 Boot 鍵盤介面（鍵盤 ID 1、鼠標 ID 6）：不能切 Boot，兩種都要
    n = unhex("050c0901a101850319002a3c031500263c03950175108100c005010980a101850205011981298315002501950375018102950175058101c005010906a101850105071500250119002977957875018102c005010902a10185060901a1000509190129031500250195057501810295017503810105010930093109381581257f750895038106c0c006ffff0901a10185050901150026ff00750895038102c0", d);
    assert(!hid_iface_boot_keyboard(&f, d, n) && f.kbd && f.mouse && !f.fixed);
    s = (hid_state_t){0};
    uint8_t r[16] = {1}; r[1 + 0x1A / 8] = 1 << (0x1A % 8);
    assert(!hid_iface_input(&f, r, sizeof r, &s) && s.keys[0] == 0x1A);
    const uint8_t m6[] = {6, 0x01, 0xFE, 0x03, 0x01};
    assert(hid_iface_input(&f, m6, sizeof m6, &s) && s.dx == -2 && s.dy == 3 && s.wheel == 1 && s.keys[0] == 0x1A);

    // 3. Boot 鍵盤帶 Report ID：不理會切 Boot 的接收器會送 9 byte，舊版把 ID 當成修飾鍵（像一直按著 Ctrl）
    n = unhex("05010906a1018501050719e029e715002501750195088102950175088103950675081500" "26ff0019002aff008100c0", d);
    assert(!hid_iface_boot_keyboard(&f, d, n) && f.kbd && !f.mouse && !f.fixed);
    s = (hid_state_t){0};
    const uint8_t k9[] = {1, 0x02, 0, 0x04, 0, 0, 0, 0, 0};
    hid_iface_input(&f, k9, sizeof k9, &s);
    assert(s.mods == 2 && s.keys[0] == 4 && !s.keys[1]);

    // 4. 沒有 Report ID 的全鍵無衝鍵盤宣稱 Boot、卻不理會切換：收到的不是 8 byte 就照描述符讀
    n = unhex("05010906a101050719e029e7150025017501950881021900297795788102c0", d);
    assert(hid_iface_boot_keyboard(&f, d, n) && f.fixed && f.parsed);
    s = (hid_state_t){0};
    uint8_t q[16] = {0x01}; q[1 + 0x16 / 8] |= 1 << (0x16 % 8);                               // Ctrl + S
    hid_iface_input(&f, q, sizeof q, &s);
    assert(s.mods == 1 && s.keys[0] == 0x16);
    const uint8_t b8[8] = {0x04, 0, 0x07, 0, 0, 0, 0, 0};                                     // 有切成 Boot 時照 8 byte
    hid_iface_input(&f, b8, 8, &s);
    assert(s.mods == 4 && s.keys[0] == 7);
    const uint8_t roll[8] = {0, 0, 1, 1, 1, 1, 1, 1};                                         // 按太多鍵：保留上一次
    hid_iface_input(&f, roll, 8, &s);
    assert(s.keys[0] == 7);

    // 5. 看不懂的鼠標描述符：Boot 格式
    n = unhex("06ffff0901a10185050901150026ff00750895038102c0", d);
    assert(hid_iface_boot_mouse(&f, d, n) && f.mouse && f.layout.x.size == 8);
    s = (hid_state_t){0};
    const uint8_t bm[3] = {0x02, 0x05, 0xFB};
    assert(hid_iface_input(&f, bm, 3, &s) && s.buttons == 2 && s.dx == 5 && s.dy == -5);
    assert(hid_iface_boot_mouse(&f, NULL, 0) && f.layout.x.size == 8);                       // 沒有描述符也用 Boot

    // 7. 同一個介面宣告兩種鼠標報告（ID 1、ID 2），實際只送 ID 2：以前只認第一種，認到了但不動
    #define MICE_HEAD(id) 0x05,1,0x09,2,0xA1,1,0x85,id,0x09,1,0xA1,0
    #define MICE_BTN 0x05,9,0x19,1,0x29,8,0x15,0,0x25,1,0x95,8,0x75,1,0x81,2
    #define MICE_XY(bits) 0x05,1,0x09,0x30,0x09,0x31,0x15,0x81,0x25,0x7f,0x75,bits,0x95,2,0x81,6
    {
        static const uint8_t two[] = {MICE_HEAD(1), MICE_BTN, MICE_XY(8), 0xC0, 0xC0, MICE_HEAD(2), MICE_BTN, MICE_XY(16), 0xC0, 0xC0};
        static const uint8_t a1[] = {1, 1, 5, 0xFA}, a2[] = {2, 2, 0x2C, 0x01, 0xFF, 0xFF};
        for (int way = 0; way < 2; way++) {
            if (way) assert(!hid_iface_boot_mouse(&f, two, sizeof two)); else assert(hid_iface_other(&f, two, sizeof two, false, false));
            assert(f.mouse && !f.kbd && f.layout.report_id == 1 && f.extras == 1 && f.extra[0].report_id == 2);
            s = (hid_state_t){0};
            assert(hid_iface_input(&f, a2, sizeof a2, &s) && s.dx == 300 && s.dy == -1 && s.buttons == 2);
            assert(hid_iface_input(&f, a1, sizeof a1, &s) && s.dx == 305 && s.dy == -7 && s.buttons == 1);
            assert(!hid_iface_input(&f, a2, 4, &s) && s.dx == 305 && s.buttons == 1);                       // 短包不收
            const uint8_t other[] = {3, 1, 5, 6};
            assert(!hid_iface_input(&f, other, sizeof other, &s) && s.dx == 305);                          // 沒宣告的 ID 不收
        }
        // 同一個集合裡放兩個 ID；第二種只有位移，不能放開第一種按住的鍵
        static const uint8_t one[] = {MICE_HEAD(1), MICE_BTN, MICE_XY(8), 0x85, 2, MICE_XY(16), 0xC0, 0xC0};
        assert(hid_iface_other(&f, one, sizeof one, false, false) && f.extras == 1 && !f.extra[0].buttons.size);
        s = (hid_state_t){0};
        const uint8_t only[] = {2, 7, 0, 8, 0};
        assert(hid_iface_input(&f, a1, sizeof a1, &s) && hid_iface_input(&f, only, sizeof only, &s) && s.buttons == 1 && s.dx == 12 && s.dy == 2);
        // 鍵盤報告和第二種鼠標報告用同一個 ID 時不當成附帶鍵盤；不同 ID 照舊
        static const uint8_t keys[] = {0x05,1,0x09,6,0xA1,1,0x85,3,0x05,7,0x19,0xE0,0x29,0xE7,0x15,0,0x25,1,0x75,1,0x95,8,0x81,2,0x19,0,0x29,0x65,0x25,0x65,0x75,8,0x95,6,0x81,0,0xC0};
        uint8_t mix[sizeof two + sizeof keys]; memcpy(mix, two, sizeof two); memcpy(mix + sizeof two, keys, sizeof keys);
        assert(!hid_iface_boot_mouse(&f, mix, sizeof mix)); hid_iface_hub_mouse_keys(&f, mix, sizeof mix); assert(f.parsed && f.extras == 1);
        s = (hid_state_t){0};
        const uint8_t kw[] = {3, 2, 0x1A, 0, 0, 0, 0, 0};
        assert(!hid_iface_input(&f, kw, sizeof kw, &s) && s.mods == 2 && s.keys[0] == 0x1A);
        assert(hid_iface_input(&f, a2, sizeof a2, &s) && s.dx == 300 && s.mods == 2 && s.keys[0] == 0x1A); // 第二種鼠標報告不能誤當鍵盤
        mix[sizeof two + 7] = 2;
        assert(!hid_iface_boot_mouse(&f, mix, sizeof mix)); hid_iface_hub_mouse_keys(&f, mix, sizeof mix); assert(!f.parsed);
        // 超過上限只留前幾種，重複的 ID 不重複收
        uint8_t many[6 * 64]; size_t l = 0;
        for (int id = 1; id <= 6; id++) { const uint8_t c[] = {MICE_HEAD(id == 2 ? 1 : id), MICE_BTN, MICE_XY(8), 0xC0, 0xC0}; memcpy(many + l, c, sizeof c); l += sizeof c; }
        assert(hid_iface_other(&f, many, l, false, false) && f.extras == HID_MICE - 1 && f.layout.report_id == 1 && f.extra[0].report_id == 3);
        srand(23);
        for (int i = 0; i < 100000; i++) {
            size_t z = 1 + rand() % sizeof mix; uint8_t *p = malloc(z); memcpy(p, mix, z);
            for (int e = rand() % 6; e > 0; e--) p[rand() % z] = rand();
            if (rand() & 1) hid_iface_other(&f, p, z, false, false); else { hid_iface_boot_mouse(&f, p, z); hid_iface_hub_mouse_keys(&f, p, z); }
            assert(f.extras < HID_MICE);
            hid_iface_input(&f, p, rand() % (z + 1), &s);
            free(p);
        }
    }

    // 6. 雙 Boot 鍵盤介面的附帶介面（燈效／多媒體，帶 Report ID 1 但無鍵盤鍵）：絕不能當成 8 byte 鍵盤把 0x01 讀成左 Ctrl 常按
    n = unhex("0600ff0901a10185010902150026ff00750895088102c0", d);
    assert(!hid_iface_boot_keyboard(&f, d, n) && !f.kbd && !f.mouse && !f.fixed);
    s = (hid_state_t){0};
    const uint8_t idle_id1[9] = {0x01, 0, 0, 0, 0, 0, 0, 0, 0};
    assert(!hid_iface_input(&f, idle_id1, sizeof idle_id1, &s) && s.mods == 0);
    // 讀不到描述符時才退回 8 byte Boot，且收到 9 byte（帶 Report ID）時仍不能誤把首 byte 當成 Ctrl
    assert(hid_iface_boot_keyboard(&f, NULL, 0) && f.kbd && f.fixed && !f.parsed);
    {   // 有鍵盤按鍵但排法看不懂（按鍵陣列沒對齊 byte）：退回標準 8 byte，不能整把沒反應
        static const uint8_t odd[] = {0x05,1,0x09,6,0xA1,1,0x75,4,0x95,1,0x81,1,0x05,7,0x19,0,0x29,0x65,0x15,0,0x25,0x65,0x75,8,0x95,6,0x81,0,0xC0};
        const uint8_t w[8] = {0, 0, 0x1A}, id[2] = {1, 0};
        hid_state_t k = {0};
        assert(hid_iface_boot_keyboard(&f, odd, sizeof odd) && f.kbd && f.fixed && !f.parsed);
        hid_iface_input(&f, w, 8, &k);
        assert(k.keys[0] == 0x1A && !k.mods);
        hid_iface_input(&f, id, 2, &k);                     // 不是 8 byte 的不讀，Report ID 1 不會變成左 Ctrl
        assert(k.keys[0] == 0x1A && !k.mods);
    }
    assert(!hid_iface_input(&f, idle_id1, sizeof idle_id1, &s) && s.mods == 0);
    const uint8_t boot_ctrl[8] = {0x01, 0, 0x06, 0, 0, 0, 0, 0};
    assert(!hid_iface_input(&f, boot_ctrl, sizeof boot_ctrl, &s) && s.mods == 1 && s.keys[0] == 0x06);

    srand(5);                                                                                 // 隨機改壞描述符和報告，配合 ASan
    for (int i = 0; i < 100000; i++) {
        uint8_t src[256]; size_t l = unhex(recv, src);
        for (int e = rand() % 6; e > 0; e--) src[rand() % l] = rand();
        l = 1 + rand() % l;
        uint8_t *p = malloc(l); memcpy(p, src, l);
        switch (i % 3) {
        case 0: hid_iface_boot_keyboard(&f, p, l); break;
        case 1: hid_iface_boot_mouse(&f, p, l); break;
        default: hid_iface_other(&f, p, l, rand() & 1, rand() & 1); break;
        }
        hid_iface_input(&f, p, rand() % (l + 1), &s);
        free(p);
    }
}

// 每 250 ms 看一次，回傳第一次要求重新連接的時間（-1 = 沒有）
static int run(usb_watch_t *w, usb_seen_t s, uint32_t *t, int ms, uint8_t *d)
{
    for (int i = 0; i < ms; i += 250) { *t += 250; if (usb_watch(w, &s, *t, d)) return i + 250; }
    return -1;
}

static void test_watch(void)
{
    usb_watch_t w = {0}; uint32_t t = 0; uint8_t d;
    const usb_seen_t none = {.idle = true}, stuck = {.conn = true, .idle = true, .devices = 1, .channels = 1},
        hub = {.conn = true, .idle = true, .devices = 1, .ready = 1, .hubs = 1, .channels = 2},
        both = {.conn = true, .kbd = true, .mouse = true, .devices = 3, .ready = 3, .channels = 6};
    // 沒插東西：說沒有設備，不重試
    assert(run(&w, none, &t, 1000, &d) < 0 && d == KMLINK_D_TRYING);
    assert(run(&w, none, &t, 60000, &d) < 0 && d == KMLINK_D_NONE);
    // 識別失敗：4 秒後重試，之後一直試，間隔變長
    assert(run(&w, stuck, &t, 9000, &d) <= 4250 && d == KMLINK_D_TRYING);
    int n = 1; uint32_t t0 = t;
    while (t - t0 < 300000) if (run(&w, stuck, &t, 1000, &d) > 0) n++;
    assert(d == KMLINK_D_FAILED && n >= 10 && n <= 20);
    // 重新連接時短暫沒有東西，不能說成「沒插」
    assert(run(&w, none, &t, 1000, &d) < 0 && d == KMLINK_D_TRYING);
    // 認到了就停
    assert(run(&w, both, &t, 60000, &d) < 0 && d == KMLINK_D_OK);
    // Hub 一個個認：每次多一個設備就重新計時，不能打斷
    w = (usb_watch_t){0}; t = 0;
    for (int i = 1; i <= 6; i++) { usb_seen_t s = hub; s.devices = s.ready = i; assert(run(&w, s, &t, 3500, &d) < 0); }
    // 只有 Hub、不是鍵鼠、通道用完、過流
    w = (usb_watch_t){0}; t = 0; run(&w, hub, &t, 9000, &d); usb_watch(&w, &hub, t += 250, &d); assert(d == KMLINK_D_HUB_ONLY);
    usb_seen_t s = hub; s.hubs = 0; usb_watch(&w, &s, t += 250, &d); assert(d == KMLINK_D_NOT_HID);
    s.channels = 8; usb_watch(&w, &s, t += 250, &d); assert(d == KMLINK_D_FULL);
    s.over = true; assert(run(&w, s, &t, 60000, &d) < 0 && d == KMLINK_D_OVERCURRENT);
    // 第三個埠過流，原來的鍵鼠仍在。保持警告，等 Hub 通知，不能自動重連。
    s = both; s.over = true; s.fails = 1; s.idle = true;
    assert(run(&w, s, &t, 60000, &d) < 0 && d == KMLINK_D_OVERCURRENT);
    assert(run(&w, both, &t, 1000, &d) < 0 && d == KMLINK_D_OK);
    // 只接鍵盤（正常用法）：永遠不重試
    w = (usb_watch_t){0}; t = 0;
    s = (usb_seen_t){.conn = true, .kbd = true, .idle = true, .devices = 1, .ready = 1, .channels = 2};
    assert(run(&w, s, &t, 600000, &d) < 0 && d == KMLINK_D_OK);
    // 鍵盤能用、鼠標識別失敗：閒著才重試，最多兩次；正在用就不打斷
    s.devices = 3; s.hubs = 1; s.ready = 2;
    s.idle = false; n = 0; t0 = t;                         // 第一次也不能斷掉正在使用的鍵鼠
    while (t - t0 < 600000) if (run(&w, s, &t, 1000, &d) > 0) n++;
    assert(n == 0 && d == KMLINK_D_FAILED);
    s.idle = true; n = 0; t0 = t;
    while (t - t0 < 600000) if (run(&w, s, &t, 1000, &d) > 0) n++;
    assert(n == 2);
    // Hub 上的鼠標識別失敗：驅動已經刪掉設備（設備數 = 完成數），靠 fails 才知道。以前會說正常、不重試
    w = (usb_watch_t){0};
    s = (usb_seen_t){.conn = true, .kbd = true, .idle = true, .devices = 2, .ready = 2, .hubs = 1, .channels = 4, .fails = 1};
    assert(run(&w, s, &t, 9000, &d) > 0 && d == KMLINK_D_FAILED);
    s.fails = 0; assert(run(&w, s, &t, 600000, &d) < 0 && d == KMLINK_D_OK);
    // 空的 Hub：試三次就停，不要讓燈一直閃；有識別失敗的就一直試
    w = (usb_watch_t){0}; n = 0; t0 = t;
    while (t - t0 < 600000) if (run(&w, hub, &t, 1000, &d) > 0) n++;
    assert(n == 3 && d == KMLINK_D_HUB_ONLY);
    s = hub; s.fails = 1; n = 0; t0 = t;
    while (t - t0 < 600000) if (run(&w, s, &t, 1000, &d) > 0) n++;
    assert(n > 10 && d == KMLINK_D_FAILED);
    // 哪些設備要接：鍵鼠、Hub 要，讀卡器（大容量儲存）、網卡不要；壞掉的描述符不能讀過頭
    static const uint8_t kb[] = {9, 2, 34, 0, 1, 1, 0, 0xA0, 50, 9, 4, 0, 0, 1, 3, 1, 1, 0, 9, 0x21, 0x11, 1, 0, 1, 0x22, 63, 0, 7, 5, 0x81, 3, 8, 0, 10},
        hubc[] = {9, 2, 25, 0, 1, 1, 0, 0xE0, 50, 9, 4, 0, 0, 1, 9, 0, 0, 0, 7, 5, 0x81, 3, 1, 0, 12},
        card[] = {9, 2, 32, 0, 1, 1, 0, 0x80, 250, 9, 4, 0, 0, 2, 8, 6, 80, 0, 7, 5, 0x81, 2, 64, 0, 0, 7, 5, 2, 2, 64, 0, 0};
    assert(usb_config_useful(kb, sizeof kb) && usb_config_useful(hubc, sizeof hubc) && !usb_config_useful(card, sizeof card));
    assert(!usb_config_useful(kb, 12) && !usb_config_useful(kb, 0) && !usb_config_useful((const uint8_t[]){0, 4, 3}, 3));
    s = (usb_seen_t){.conn = true, .kbd = true, .idle = true, .devices = 3, .ready = 2, .hubs = 1};
    s.channels = 8; assert(run(&w, s, &t, 9000, &d) > 0 && d == KMLINK_D_FULL);              // 重來一次，真正的鍵鼠會先拿到通道
    // 時間回繞
    w = (usb_watch_t){0}; t = UINT32_MAX - 1000; usb_watch(&w, &stuck, t, &d);
    assert(run(&w, stuck, &t, 9000, &d) == 4000);
}

// 一個設備一直識別失敗時，重新連接會讓鍵盤也消失再回來。次數要算在一起，不能每次清零（2026-12-17 修：以前鍵盤每 6 秒斷一次，沒有上限）
static int reconnects(bool idle, int ms, bool fixed_later)
{
    usb_watch_t w = {0}; uint8_t d = 0; int n = 0; uint32_t t = 0, up = 0;
    while (t < (uint32_t)ms) {
        const uint32_t e = t - up;
        usb_seen_t s = {.conn = e > 300, .idle = idle};
        if (e > 700) s.devices = s.ready = s.hubs = 1;
        if (e > 1300) { s.devices = s.ready = 2; s.kbd = true; }
        if (e > 1800) { if (fixed_later && n) { s.devices = s.ready = 3; s.mouse = true; } else s.fails = 1; }
        s.channels = s.devices + s.hubs + s.kbd + s.mouse;
        if (usb_watch(&w, &s, t, &d)) { n++; t += 900; up = t; }
        t += 250;
    }
    assert(d == (fixed_later ? KMLINK_D_OK : KMLINK_D_FAILED));
    return n;
}

static void test_watch_loop(void)
{
    assert(reconnects(false, 600000, false) == 0);         // 正在用時不重連整座 Hub
    assert(reconnects(true, 600000, false) == 2);          // 閒著：最多兩次
    assert(reconnects(true, 600000, true) == 1);           // 第二次就認到了：停
    // 用戶拔掉壞的、換一個也失敗：重新計次數，要再試
    usb_watch_t w = {0}; uint32_t t = 0; uint8_t d;
    usb_seen_t s = {.conn = true, .kbd = true, .idle = true, .devices = 3, .ready = 3, .hubs = 1, .channels = 5, .fails = 1};
    for (int i = 0; i < 2; i++) assert(run(&w, s, &t, 60000, &d) > 0);
    assert(run(&w, s, &t, 600000, &d) < 0);
    s.devices = s.ready = 2; usb_watch(&w, &s, t += 250, &d);
    assert(run(&w, s, &t, 9000, &d) > 0);

    // 慢 Hub 逐口進展，設備數沒增加時也不能打斷。
    w = (usb_watch_t){0};
    s.fails = 0;
    for (s.pending = 4; s.pending; s.pending--) assert(run(&w, s, &t, 3000, &d) < 0 && d == KMLINK_D_TRYING);
    assert(run(&w, s, &t, 20000, &d) < 0);
    s.fails = 1;
    for (int i = 0; i < 2; i++) assert(run(&w, s, &t, 9000, &d) > 0);
    assert(run(&w, s, &t, 60000, &d) < 0);
    s.fails = 0;
    assert(run(&w, s, &t, 5000, &d) < 0);
    s.fails = 1;                                         // 拔掉失敗的設備又插上，ready 不變
    assert(run(&w, s, &t, 3000, &d) < 0);
    assert(run(&w, s, &t, 2000, &d) > 0);

    // 輸出端點拿掉、間隔 0 改 10；長度不變，其他設備的端點不動
    uint8_t c[] = {9, 2, 64, 0, 2, 1, 0, 0xA0, 50, 9, 4, 0, 0, 2, 3, 1, 1, 0, 9, 0x21, 0x11, 1, 0, 1, 0x22, 63, 0, 7, 5, 0x02, 3, 8, 0, 4, 7, 5, 0x81, 3, 8, 0, 0,
                   9, 4, 1, 0, 2, 8, 6, 80, 0, 7, 5, 0x83, 2, 64, 0, 0, 7, 5, 4, 2, 64, 0, 0};
    uint8_t want[sizeof c]; memcpy(want, c, sizeof c);
    want[13] = 1; want[28] = 0xFF; want[40] = 10;
    usb_config_trim(c, sizeof c); assert(!memcmp(c, want, sizeof c));
    usb_config_trim(c, sizeof c); assert(!memcmp(c, want, sizeof c));                        // 再做一次也一樣
    // 協議值 3 以上的 HID 介面改成 0，驅動才肯打開；0..2 和不是 HID 的介面不動
    uint8_t proto[] = {9,4,0,0,1,3,0,3,0, 7,5,0x81,3,8,0,1, 9,4,1,0,1,3,1,2,0, 7,5,0x82,3,8,0,1, 9,4,2,0,1,3,1,0xFF,0, 7,5,0x83,3,8,0,1, 9,4,3,0,1,8,6,0x50,0, 7,5,0x84,2,64,0,0};
    usb_config_trim(proto, sizeof proto);
    assert(proto[7] == 0 && proto[23] == 2 && proto[39] == 0 && proto[55] == 0x50);
    // 同一個介面的額外 IN 不使用，另一個介面自己的第一個 IN 必須保留。
    uint8_t many[] = {9,4,0,0,3,3,1,1,0, 7,5,0x81,3,8,0,1, 7,5,0x82,3,8,0,1, 7,5,2,3,8,0,1,
                      9,4,1,0,1,3,1,2,0, 7,5,0x83,3,8,0,3};
    usb_config_trim(many, sizeof many);
    assert(many[4] == 1 && many[10] == 5 && many[17] == 0xff && many[24] == 0xff);
    assert(many[34] == 1 && many[40] == 5 && many[41] == 0x83 && many[45] == 3);
    srand(9);
    for (int i = 0; i < 100000; i++) {
        size_t l = 1 + rand() % sizeof c; uint8_t *p = malloc(l); memcpy(p, c, l);
        for (int e = rand() % 5; e > 0; e--) p[rand() % l] = rand();
        usb_config_trim(p, l); free(p);
    }
}

// 通道有限時誰先開。一個設備的介面用字串表示：K、M = 標準鍵盤、鼠標，m、k = 非標準的鼠標、鍵盤，x = 看不懂的；小寫 f 接在後面 = 假的，不會送資料
typedef struct { iface_info_t w[12], o[6]; char wt[12], ot[6]; bool wf[12], of[6], done[12]; int n, used; } sim_t;

static void sim_plug(sim_t *s, const char *dev, uint8_t addr)
{
    s->used++;
    // 'z' 代表標稱 Boot 鍵盤的無效廠商介面（與 'K' 一樣是 Boot 鍵盤參數，但打開讀完描述符會被關掉）
    bool first = true;
    for (; *dev; dev++) {
        const bool boot = *dev == 'K' || *dev == 'M' || *dev == 'z';
        s->w[s->n] = (iface_info_t){.addr = addr, .used = true, .boot = boot, .first = boot && first, .kbd = *dev == 'K' || *dev == 'z', .mouse = *dev == 'M'};
        if (boot) first = false;
        s->wt[s->n] = *dev;
        if (dev[1] == 'f') { s->wf[s->n] = true; dev++; }
        s->n++;
    }
}

static bool sim_open(sim_t *s)                             // 同 main.c 的 open_waiting，通道 8 個
{
    bool skip[12] = {0}, opened = false;
    while (true) {
        int best = -1, rank = 9;
        for (int i = 0; i < s->n; i++) if (s->w[i].used && !skip[i]) {
            int r = iface_rank(s->w, s->n, i, s->o, 6);
            if (r < 0) s->w[i].used = false;
            else if (r < rank) { best = i; rank = r; }
        }
        if (best < 0) return opened;
        skip[best] = true;
        int f = 0;
        while (f < 6 && s->o[f].used) f++;
        unsigned reserve = iface_reserve(&s->w[best], rank, s->o, 6, false);
        if (f == 6 || !s3_has_room(s->used, reserve)) {
            int v = iface_victim(&s->w[best], rank, s->o, 6);
            if (v >= 0) { assert(!s->o[v].seen); s->o[v].used = false; s->used--; skip[best] = false; }
            continue;
        }
        s->w[best].used = false;
        if (s->wt[best] == 'z') continue;                  // 標稱 Boot 鍵盤但描述符無鍵鼠欄位：打開看過後立刻關閉釋放通道
        bool k = s->wt[best] == 'K', m = s->wt[best] == 'M', hk, hm;
        if (s->wt[best] == 'm') { iface_have(&s->w[best], s->o, 6, &hk, &hm); m = !hm; }
        if (s->wt[best] == 'k') { iface_have(&s->w[best], s->o, 6, &hk, &hm); k = !hk || iface_second_kbd(s->o, 6, s->w[best].addr); }
        if (!k && !m) continue;
        s->o[f] = (iface_info_t){.addr = s->w[best].addr, .used = true, .boot = s->w[best].boot, .kbd = k, .mouse = m, .real_kbd = k && rank < 2, .real_mouse = m && rank < 2};
        s->of[f] = s->wf[best];
        s->used++;
        opened = true;
    }
}

static void sim_use(sim_t *s, uint8_t addr)                // 用戶動了這個設備的鍵盤和鼠標
{
    for (int i = 0; i < 6; i++) if (s->o[i].used && !s->of[i] && s->o[i].addr == addr) {
        s->o[i].seen = true; s->o[i].real_kbd |= s->o[i].kbd; s->o[i].real_mouse |= s->o[i].mouse; s->o[i].typed |= s->o[i].kbd;
    }
}

static bool works(const sim_t *s, uint8_t addr, bool mouse)
{
    for (int i = 0; i < 6; i++) if (s->o[i].used && !s->of[i] && s->o[i].addr == addr && (mouse ? s->o[i].mouse : s->o[i].kbd)) return true;
    return false;
}

static void test_order(void)
{
    // 把較早報到的介面放在較後面的格子，模擬拔插後中途多出空位。
    iface_info_t pending[] = {
        {.used = true, .addr = 2, .boot = true, .kbd = true},
        {.used = true, .addr = 2, .boot = true, .mouse = true},
        {.used = true, .addr = 2, .boot = true, .kbd = true, .first = true},
    };
    assert(iface_rank(pending, 3, 2, NULL, 0) == 0);
    assert(iface_rank(pending, 3, 0, NULL, 0) == 2 && iface_rank(pending, 3, 1, NULL, 0) == 2);
    pending[2].used = false;
    assert(iface_rank(pending, 3, 0, NULL, 0) == 0 && iface_rank(pending, 3, 1, NULL, 0) == 2);
    iface_info_t opened = pending[0];
    pending[0].used = false;
    assert(iface_rank(pending, 3, 1, &opened, 1) == 2);   // 一旦有主介面，剩下的仍須預留通道

    static const struct { int hubs; const char *a, *b; } CASES[] = {
        {1, "K", "M"}, {2, "K", "M"},
        {1, "KMfx", "m"}, {2, "KMfx", "m"},                // 電競鍵盤帶假鼠標＋非標準的真鼠標：以前真鼠標永遠不開
        {2, "KMfx", "M"}, {2, "KxMf", "MKfx"}, {1, "KMf", "MKf"},
        {2, "xK", "xM"},                                   // 標準介面不是第一個
        {2, "zKMf", "M"}, {2, "K", "zMKf"},               // 第一個標稱鍵盤的介面不含鍵鼠，留下兩個 Boot
        {1, "zKxMf", "MKf"}, {2, "zzK", "zzM"},            // 連續略過無效介面，仍要讓兩件真設備先開
        {1, "KMfx", "x m"},
    };
    for (unsigned c = 0; c < sizeof CASES / sizeof *CASES; c++) for (int order = 0; order < 2; order++) {
        const char *a = CASES[c].a, *b = CASES[c].b;
        // 開機時都插著
        sim_t s = {.used = 2 * CASES[c].hubs};
        sim_plug(&s, order ? b : a, order ? 2 : 1); sim_plug(&s, order ? a : b, order ? 1 : 2);
        sim_open(&s);
        assert(works(&s, 1, false) && works(&s, 2, true) && s.used <= 8);
        // 先插一個、用過了，再插另一個
        s = (sim_t){.used = 2 * CASES[c].hubs};
        sim_plug(&s, order ? b : a, order ? 2 : 1); sim_open(&s); sim_use(&s, order ? 2 : 1);
        assert(s.used <= 6);                              // 第二件設備必須拿得到 EP0 和第一個 IN
        sim_plug(&s, order ? a : b, order ? 1 : 2); sim_open(&s);
        assert(works(&s, 1, false) && works(&s, 2, true) && s.used <= 8);
    }
    // 鍵鼠套裝接收器單獨用，標準和非標準的鼠標都要開
    sim_t s = {.used = 2}; sim_plug(&s, "KMx", 1); sim_open(&s); assert(works(&s, 1, false) && works(&s, 1, true));
    s = (sim_t){.used = 2}; sim_plug(&s, "Km", 1); sim_open(&s); assert(works(&s, 1, false) && works(&s, 1, true));
    assert(s3_has_room(5, S3_RESERVE_PAIR) && !s3_has_room(6, S3_RESERVE_PAIR));
    assert(s3_has_room(6, S3_RESERVE_EP0) && !s3_has_room(7, S3_RESERVE_EP0));
    assert(s3_has_room(7, S3_RESERVE_NONE) && !s3_has_room(8, S3_RESERVE_NONE));
    // 一層 Hub，兩個主介面都報鍵盤。鼠標無須先等另一把鍵盤有輸入。
    for (int order = 0; order < 2; order++) for (int boot = 0; boot < 2; boot++) {
        s = (sim_t){.used = 2};
        if (order) sim_plug(&s, "K", 1);
        sim_plug(&s, boot ? "KfM" : "Kfm", 2);
        if (!order) sim_plug(&s, "K", 1);
        sim_open(&s);
        assert(s.used == 7 && works(&s, 1, false) && works(&s, 2, true));
    }
    s = (sim_t){.used = 4}; sim_plug(&s, "KMfxx", 1); sim_open(&s);
    assert(s.used == 6 && s.w[1].used && s.w[2].used);
    sim_plug(&s, "M", 2); sim_open(&s);
    assert(s.used == 8 && works(&s, 2, true));
    assert(iface_spare(s.o, 6, 8, true) == -1);           // 永遠不犧牲主介面
    s = (sim_t){.used = 2}; sim_plug(&s, "KMf", 1); sim_open(&s);
    assert(iface_spare(s.o, 6, 7, false) == -1 && iface_spare(s.o, 6, 6, true) == -1);
    assert(iface_spare(s.o, 6, 7, true) == 1 && iface_spare(s.o, 6, 8, true) == 1);
    s.o[1].seen = true;
    assert(iface_spare(s.o, 6, 8, true) == -1);           // 真用過的接收器不能關
    // 雙 Boot 鍵盤介面的電競／磁軸鍵盤：主介面還沒送過按鍵時也開第二個（全鍵無衝，2026-12-24）；若第一個是假廠商介面 (z) 關掉後，第二個仍能接手
    s = (sim_t){.used = 2}; sim_plug(&s, "KKf", 1); sim_plug(&s, "M", 2); sim_open(&s);
    int kcnt = 0; for (int i = 0; i < 6; i++) if (s.o[i].used && s.o[i].addr == 1 && s.o[i].kbd) kcnt++;
    assert(kcnt == 2 && works(&s, 1, false) && works(&s, 2, true));
    s = (sim_t){.used = 2}; sim_plug(&s, "zK", 1); sim_plug(&s, "M", 2); sim_open(&s);
    kcnt = 0; for (int i = 0; i < 6; i++) if (s.o[i].used && s.o[i].addr == 1 && s.o[i].kbd) kcnt++;
    assert(kcnt == 1 && works(&s, 1, false) && works(&s, 2, true));
    // 帶驅動的鍵盤只從第二個鍵盤介面送按鍵，標準或非標準都要能用；鼠標先插、後插、同時插都不受影響
    static const char *const SECOND[] = {"KfK", "Kfk", "Kfxk", "KfMfk", "KfMfK", "KfkMf"};
    for (unsigned c = 0; c < sizeof SECOND / sizeof *SECOND; c++) for (int order = 0; order < 3; order++) {
        s = (sim_t){.used = 2};
        if (order == 1) { sim_plug(&s, "M", 2); sim_open(&s); }
        sim_plug(&s, SECOND[c], 1);
        if (order == 2) { sim_open(&s); assert(works(&s, 1, false)); }
        if (order != 1) sim_plug(&s, "M", 2);
        sim_open(&s);
        assert(works(&s, 1, false) && works(&s, 2, true) && s.used <= 8);
    }
    // 主介面已經送過按鍵：不再開第二個。讓位時先關假鼠標，再關加開的鍵盤，主介面不動
    s = (sim_t){.used = 2}; sim_plug(&s, "K", 1); sim_open(&s); sim_use(&s, 1);
    assert(!iface_second_kbd(s.o, 6, 1));
    s.o[0].typed = s.o[0].seen = false;
    assert(iface_second_kbd(s.o, 6, 1) && !iface_second_kbd(s.o, 6, 2));
    iface_info_t aux[3] = {{.used = true, .addr = 1, .boot = true, .kbd = true, .real_kbd = true}, {.used = true, .addr = 1, .kbd = true}, {.used = true, .addr = 1, .mouse = true}};
    const iface_info_t want = {.used = true, .addr = 2, .boot = true, .mouse = true, .first = true};
    assert(!iface_second_kbd(aux, 3, 1) && iface_victim(&want, 0, aux, 3) == 2 && iface_victim(&want, IFACE_SECOND_KBD, aux, 3) == -1);
    aux[2].used = false;
    assert(iface_victim(&want, 0, aux, 3) == 1);
    aux[1].used = false;
    assert(iface_victim(&want, 0, aux, 3) == -1);
    // 兩層擴展塢＋有線鍵盤＋無線接收器：通道剛好不夠。在有線鍵盤按過鍵，就把接收器沒用過的鍵盤讓給它的鼠標
    for (int order = 0; order < 2; order++) for (int std = 0; std < 2; std++) {
        s = (sim_t){.used = 4};
        if (order) sim_plug(&s, "KMf", 1);
        sim_plug(&s, std ? "KMx" : "Km", 2);
        if (!order) sim_plug(&s, "KMf", 1);
        sim_open(&s); assert(works(&s, 1, false) && works(&s, 2, false) && !works(&s, 2, true));
        assert(!sim_open(&s));                             // 還沒有證據：不動
        sim_use(&s, 1); sim_open(&s);
        assert(works(&s, 1, false) && works(&s, 2, true) && s.used <= 8);
    }
}

// Hub 本體已取得位址但類別描述符讀不到。回報故障，不為此打斷另一座上的鍵鼠。
static void test_hub_setup_failure(void)
{
    usb_watch_t w = {0};
    usb_seen_t s = {.conn = true, .idle = true, .devices = 1, .ready = 1, .hubs = 1, .hub_error = true};
    uint8_t d;
    unsigned cuts = 0;
    for (unsigned t = 250; t <= 60000; t += 250) cuts += usb_watch(&w, &s, t, &d);
    assert(cuts == 3 && d == KMLINK_D_FAILED);
    s.hub_error = false;
    assert(!usb_watch(&w, &s, 60250, &d) && d == KMLINK_D_HUB_ONLY);
    s.hub_error = true;
    s.devices = s.ready = 3;
    s.hubs = 2;
    s.kbd = true;
    for (unsigned t = 60500; t <= 120000; t += 250) {
        s.idle = t > 90000;
        assert(!usb_watch(&w, &s, t, &d) && d == KMLINK_D_FAILED);
    }
    s.channels = USB_CHANNELS;
    assert(!usb_watch(&w, &s, 120250, &d) && d == KMLINK_D_FULL);
    s.mouse = true;
    assert(!usb_watch(&w, &s, 120500, &d) && d == KMLINK_D_OK);
    s.over = true;
    assert(!usb_watch(&w, &s, 120750, &d) && d == KMLINK_D_OVERCURRENT);
}

int main(void) { test_mouse(); test_kbd(); test_iface(); test_link(); test_watch(); test_watch_loop(); test_hub_setup_failure(); test_order(); puts("全部通過"); }
