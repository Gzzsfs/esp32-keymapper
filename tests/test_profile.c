#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../common/mapper/profile.h"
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
    assert(n == PROFILE_MAX_LEN && profile_parse(b, n, &p) && p.node_count == PROFILE_MAX_NODES && !p.joy_up && !p.look_w && !p.sprint_percent);
    puts("APP 與 S3-B 鍵位格式一致");
}
