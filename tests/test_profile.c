#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../common/mapper/profile.h"
#include "../common/mapper/hand.h"
static size_t rd(const char *f, uint8_t *b, size_t n) { FILE *h = fopen(f, "rb"); assert(h); n = fread(b, 1, n, h); fclose(h); return n; }
int main(int c, char **v)
{
    uint8_t b[2048]; profile_t p; (void)c;
    size_t n = rd(v[1], b, sizeof b);
    assert(profile_parse(b, n, &p) && !profile_parse(b, n - 1, &p));
    assert(p.rotation == 3 && p.screen_w == 2712 && p.screen_h == 1220 && p.toggle_code == 0x35 && p.node_count == 7);
    assert(p.cursor_x == 16384 && p.cursor_y == 49151 && p.sprint_angle == 30 && p.touch_ms == 4);
    profile_node_t m = p.nodes[6];
    assert(m.type == NODE_MENU && m.code == 0x15 && m.x == 39321 && m.y == 26214 && m.x2 == 13107 && m.y2 == 384);
    assert(p.joy_up == 0x1A && p.joy_left == 4 && p.joy_down == 0x16 && p.joy_right == 7);
    assert(p.joy_x == 11141 && p.joy_y == 47185 && p.joy_r == 9175);
    assert(p.look_x == 31457 && p.look_y == 7864 && p.look_w == 22282 && p.look_h == 40632);
    assert(p.sens_x == 384 && p.sens_y == 13 && p.look_mode == LOOK_RELAY);
    assert(p.nodes[0].type == NODE_HOLD && p.nodes[0].code == CODE_MOUSE_LEFT && p.nodes[2].code == 0x2C);
    profile_node_t s = p.nodes[5];
    assert(s.type == NODE_SWIPE && s.code == 0xE1 && s.x == 65535 && s.y == 0 && s.x2 == 16384 && s.y2 == 65535);
    assert(p.sprint_percent == 345);
    b[33] = 1; assert(profile_parse(b, n, &p) && !p.sprint_percent);              // APP 1.4 的關閉
    b[33] = b[34] = b[35] = 0; assert(profile_parse(b, n, &p) && !p.sprint_percent);   // 舊鍵位
    b[34] = 100; assert(profile_parse(b, n, &p) && !p.sprint_percent);            // 超出範圍
    b[40] = 200; assert(profile_parse(b, n, &p) && p.sprint_angle == 80);           // 角度上限
    b[41] = 200; assert(profile_parse(b, n, &p) && p.touch_ms == 0);              // 回報間隔超出範圍當不限
    // 版本 1（APP 1.9.4 以前）：頭 36 byte，沒有多功能鍵，游標在中心、斜跑 45°
    static uint8_t v1[2048];
    memcpy(v1, b, 36); memcpy(v1 + 36, b + 44, n - 44 - 10); v1[2] = 1; v1[5] = 6;
    assert(profile_parse(v1, n - 8 - 10, &p) && p.node_count == 6 && p.cursor_x == 32768 && p.sprint_angle == SPRINT_ANGLE_DEFAULT);
    v1[36 + 5 * 10] = NODE_MENU; assert(!profile_parse(v1, n - 8 - 10, &p));       // 版本 1 不認多功能鍵
    n = rd(v[2], b, sizeof b);
    assert(n == PROFILE_HEADER_V2 + PROFILE_MAX_NODES * PROFILE_NODE_V2 && profile_parse(b, n, &p) && p.node_count == PROFILE_MAX_NODES && !p.joy_up && !p.look_w && !p.sprint_percent);
    assert(p.nodes[0].radius == PROFILE_RADIUS_DEFAULT && !p.nodes[0].flags && !p.joy_range_w);
    // 版本 3：輪盤隨機框、觸發方式、落點半徑
    n = rd(v[3], b, sizeof b);
    assert(b[2] == 3 && n == PROFILE_HEADER_LEN + 7 * PROFILE_NODE_LEN && profile_parse(b, n, &p));
    assert(!profile_parse(b, n - 1, &p) && !profile_parse(b, n + 1, &p) && p.node_count == 7 && p.touch_ms == 4);
    assert(p.joy_range_x == 3277 && p.joy_range_y == 26214 && p.joy_range_w == 19661 && p.joy_range_h == 36044);
    assert(p.nodes[0].flags == NF_REPEAT && p.nodes[0].repeat_ms == 120 && p.nodes[0].radius == 5);
    assert(p.nodes[1].flags == NF_TAP_RELEASE && p.nodes[1].hold_ms == 0);
    assert(p.nodes[2].flags == NF_HOLD_FIRST && p.nodes[2].hold_ms == 250);
    assert(p.nodes[3].flags == (NF_TAP_PRESS | NF_HOLD_FIRST) && p.nodes[3].hold_ms == 100);
    assert(p.nodes[4].radius == 12 && !p.nodes[4].flags && p.nodes[5].radius == 5);
    assert(p.nodes[6].type == NODE_MENU && p.nodes[6].radius == 20 && p.nodes[6].x2 == 13107 && p.nodes[6].y2 == 384);
    b[43] = 1; assert(!profile_parse(b, n, &p)); b[43] = 0;                       // 步驟序列這一版還不支援
    b[PROFILE_HEADER_LEN + 17] = 1; assert(!profile_parse(b, n, &p)); b[PROFILE_HEADER_LEN + 17] = 0;
    b[2] = 4; assert(!profile_parse(b, n, &p)); b[2] = 5; assert(!profile_parse(b, n, &p)); b[2] = 3;
    b[48] = b[49] = 0; assert(profile_parse(b, n, &p) && !p.joy_range_w);           // 框寬 0 = 不隨機
    n = rd(v[4], b, sizeof b);
    assert(n == PROFILE_HEADER_LEN + PROFILE_MAX_NODES * PROFILE_NODE_LEN && profile_parse(b, n, &p) && p.node_count == PROFILE_MAX_NODES && p.nodes[39].radius == 6);
    // 背包鍵與游標按住才顯示
    n = rd(v[5], b, sizeof b);
    assert(profile_parse(b, n, &p) && p.cursor_hold && p.sprint_toggle && p.cursor_sens == 512 && p.node_count == 8);
    assert(p.nodes[7].type == NODE_BAG && p.nodes[7].flags == (NF_BAG_HOLD | NF_STOP_RUN) && !p.nodes[6].flags);
    profile_node_t g = p.nodes[7];
    assert(g.type == NODE_BAG && g.code == 0x2B && g.x == 19661 && g.y == 16384 && g.x2 == 49151 && g.y2 == 6554);
    b[42] = 2; assert(profile_parse(b, n, &p) && !p.cursor_hold && p.sprint_toggle);
    b[42] = 0; assert(profile_parse(b, n, &p) && !p.cursor_hold && !p.sprint_toggle && p.cursor_sens == 256);
    b[42] = 32 << 2; assert(profile_parse(b, n, &p) && p.cursor_sens == 256 && !p.cursor_hold);
    b[42] = 16 << 2; assert(profile_parse(b, n, &p) && p.cursor_sens == 128);
    b[42] = 63 << 2 | 1; assert(profile_parse(b, n, &p) && p.cursor_sens == 981 && p.cursor_hold);   // 2^(31/16) ≈ 3.83
    b[42] = 1 << 2; assert(profile_parse(b, n, &p) && p.cursor_sens == 67);
    b[42] = 0xC3;
    b[PROFILE_HEADER_LEN + 7 * PROFILE_NODE_LEN] = NODE_BAG + 1; assert(!profile_parse(b, n, &p));
    // 輪盤手勢：APP 分析 30 次模擬採樣寫出的模型（見 Dump.java 的 hand）
    {
        static uint8_t hb[HAND_MAX_LEN + 8];
        static hand_t h;
        size_t hn = rd(v[6], hb, sizeof hb);
        assert(hand_parse(hb, hn, &h) && h.id == 0x13572468 && h.n == 30 && h.n_push == 15 && h.n_turn == 15);
        assert(h.drift_r > .004f && h.drift_r < .03f && h.drift_ms >= 80 && h.drift_ms <= 3000);
        assert(h.push_scale > .4f && h.push_scale < .8f && h.turn_scale > .2f && h.turn_scale < .6f);   // 錄的 120–190 ms 換成播放 90 ms、轉向 70 ms
        for (int i = 0; i < h.n; i++) {
            assert(h.s[i].type == (i < 15 ? HAND_PUSH : HAND_TURN) && h.s[i].ms >= 100 && h.s[i].ms <= 260);
            assert(h.s[i].along[HAND_POINTS - 1] == 1 && h.s[i].side[HAND_POINTS - 1] == 0);
            if (i >= 24) assert(h.s[i].side[7] > .05f && h.s[i].dist > .7f);   // 沿圓弧往外凸（45° 轉向約 0.1 弦長）
        }
        assert(!hand_parse(hb, hn - 1, &h));
        // 網頁（touch-side/web/hand.js）分析一輪模擬採樣寫出的模型（見 web_hand.js）
        hn = rd(v[7], hb, sizeof hb);
        assert(hand_parse(hb, hn, &h) && h.id >> 16 == 0x5745 && h.n_push == 15 && h.n_turn == 15);
        assert(h.push_scale > .5f && h.push_scale < 1.3f && h.turn_scale > .4f && h.turn_scale < 1.1f);
        for (int i = 0; i < h.n; i++) assert(h.s[i].along[HAND_POINTS - 1] == 1 && h.s[i].dist > (i < 15 ? 1.05f : .6f));
    }
    // 後面接編輯資料（按鍵大小等）：映射讀到的內容和不接時完全相同，舊 APP 拿到的是前面那段
    {
        static profile_t core, full;
        n = rd(v[8], b, sizeof b);
        size_t c = profile_core_len(b, n);
        assert(b[2] == 3 && c == PROFILE_HEADER_LEN + 8 * PROFILE_NODE_LEN && n == c + PROFILE_VIEW_HEAD + 8 * PROFILE_VIEW_NODE);
        assert(profile_core_len(b, c) == c && profile_parse(b, c, &core) && profile_parse(b, n, &full) && !memcmp(&core, &full, sizeof core));
        assert(!core.joy_up && !core.look_w && !core.sprint_percent && !core.joy_range_w);
        for (size_t i = 0; i < n; i++) if (i != c) assert(!profile_core_len(b, i) && !profile_parse(b, i, &p));   // 截斷的一律不收
        assert(!profile_core_len(b, n + 1));
        for (int i = 0; i < 4; i++) { b[c + i] ^= 1; assert(!profile_parse(b, n, &p)); b[c + i] ^= 1; }
        assert(PROFILE_MAX_LEN == PROFILE_CORE_MAX + 26 + 40 * 16 && !profile_core_len(b, 0));
    }
    // 版本 4：組合鍵。順序、重複、主鍵自己都整理掉
    n = rd(v[9], b, sizeof b);
    size_t c4 = profile_core_len(b, n);
    assert(b[2] == 4 && c4 == PROFILE_HEADER_LEN + 9 * PROFILE_NODE_V4 && n == c4 + PROFILE_VIEW_HEAD + 9 * PROFILE_VIEW_NODE && profile_parse(b, n, &p));
    static const uint8_t want[9][PROFILE_COMBO_MAX] = {[1] = {0xE0}, [4] = {0x14, 0xE1, CODE_MOUSE_RIGHT}, [8] = {0xE0}};
    for (int i = 0; i < 9; i++) assert(!memcmp(p.nodes[i].combo, want[i], PROFILE_COMBO_MAX));
    assert(p.nodes[7].type == NODE_BAG && p.nodes[7].code == 0x09 && p.nodes[8].code == 0x09 && p.nodes[0].flags == NF_REPEAT);
    uint8_t *k4 = b + PROFILE_HEADER_LEN + 4 * PROFILE_NODE_V4;
    k4[18] = CODE_MOUSE_RIGHT; k4[19] = 0x14; k4[20] = 0x14;
    assert(profile_parse(b, n, &p) && !memcmp(p.nodes[4].combo, (uint8_t[]){0x14, CODE_MOUSE_RIGHT, 0}, 3));
    k4[19] = k4[1]; k4[20] = 0; assert(profile_parse(b, n, &p) && !memcmp(p.nodes[4].combo, (uint8_t[]){CODE_MOUSE_RIGHT, 0, 0}, 3));
    k4[19] = CODE_WHEEL_UP; assert(!profile_parse(b, n, &p)); k4[19] = 0;            // 滾輪不能當先按住的鍵
    k4[21] = 1; assert(!profile_parse(b, n, &p)); k4[21] = 0;
    b[2] = 3; assert(!profile_parse(b, n, &p)); b[2] = 4;
    // 版本 5：長短按和用途。內容見 Dump.java 的 press
    n = rd(v[10], b, sizeof b);
    size_t c5 = profile_core_len(b, n);
    assert(b[2] == 5 && c5 == PROFILE_HEADER_LEN + 13 * PROFILE_NODE_V4 && n == c5 + PROFILE_VIEW_HEAD + 13 * PROFILE_VIEW_NODE && profile_parse(b, n, &p));
    #define FL(i) (p.nodes[i].flags & (NF_SHORT | NF_LONG))
    assert(FL(7) == NF_SHORT && p.nodes[7].type == NODE_BAG && !(p.nodes[7].flags & NF_BAG_HOLD) && FL(8) == NF_LONG && p.nodes[7].split_ms == 180 && p.nodes[8].split_ms == 180);
    assert(FL(9) == NF_LONG && p.nodes[9].split_ms == 400 && p.nodes[9].combo[0] == 0xE0 && (p.nodes[9].flags & NF_REPEAT));   // 組合鍵不同，分界各自算
    assert(!FL(10) && !p.nodes[10].split_ms && !FL(11) && !p.nodes[11].split_ms);          // 滾輪、多功能鍵不能用
    assert(FL(12) == NF_SHORT && (p.nodes[12].flags & NF_STOP_RUN) && !(p.nodes[12].flags & NF_MASK) && p.nodes[0].flags == NF_REPEAT && !p.nodes[0].split_ms);
    uint8_t *k5 = b + PROFILE_HEADER_LEN + 7 * PROFILE_NODE_V4, *k8 = k5 + PROFILE_NODE_V4;
    k5[21] = 50; assert(profile_parse(b, n, &p) && p.nodes[7].split_ms == 180);              // 分界不同：取小的
    k5[21] = 0; k8[21] = 0; assert(profile_parse(b, n, &p) && p.nodes[7].split_ms == PROFILE_SPLIT_DEFAULT && p.nodes[8].split_ms == PROFILE_SPLIT_DEFAULT);
    k5[10] = NF_SHORT | NF_BAG_HOLD; assert(profile_parse(b, n, &p) && p.nodes[7].flags == NF_SHORT);
    k8[10] = NF_LONG | NF_HOLD_FIRST; assert(profile_parse(b, n, &p) && p.nodes[8].flags == NF_LONG);
    k8[10] = NF_LONG | NF_SHORT; assert(!profile_parse(b, n, &p)); k8[10] = NF_LONG;
    k8[16] = 200; assert(profile_parse(b, n, &p));                                           // 不認得的用途編號不影響
    b[2] = 6; assert(!profile_core_len(b, n) && !profile_parse(b, n, &p)); b[2] = 5;
    puts("APP、網頁與 S3-B 格式一致（含輪盤軌跡）");
}
