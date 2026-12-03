#include <assert.h>
#include <stdio.h>
#include "../common/mapper/profile.h"
static size_t rd(const char *f, uint8_t *b, size_t n) { FILE *h = fopen(f, "rb"); assert(h); n = fread(b, 1, n, h); fclose(h); return n; }
int main(int c, char **v)
{
    uint8_t b[2048]; profile_t p; (void)c;
    size_t n = rd(v[1], b, sizeof b);
    assert(profile_parse(b, n, &p) && !profile_parse(b, n - 1, &p));
    assert(p.rotation == 3 && p.screen_w == 2712 && p.screen_h == 1220 && p.toggle_code == 0x35 && p.node_count == 6);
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
    n = rd(v[2], b, sizeof b);
    assert(n == PROFILE_MAX_LEN && profile_parse(b, n, &p) && p.node_count == PROFILE_MAX_NODES && !p.joy_up && !p.look_w && !p.sprint_percent);
    puts("APP 與 S3-B 鍵位格式一致");
}
