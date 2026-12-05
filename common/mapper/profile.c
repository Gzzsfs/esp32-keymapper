#include "profile.h"

static uint16_t u16(const uint8_t *p) { return p[0] | (p[1] << 8); }

// [0]'K' [1]'M' [2]版本 [3]rotation [4]toggle [5]node_count [6..7]w [8..9]h [10..13]上左下右
// [14]joy_x [16]joy_y [18]joy_r [20]look_x [22]look_y [24]look_w [26]look_h [28]sens_x [30]sens_y
// [32]look_mode（未知值當 0） [33]非 0 = 關閉奔跑（APP 1.4 寫過） [34..35]奔跑距離百分比，0 = 不用
// 版本 2 加上 [36]游標 x [38]游標 y [40]斜跑角度（度，0..80） [41]觸控回報間隔（毫秒，0 = 不限；舊版寫 0） [42..43]保留
// 之後每個節點 10 byte：type code x y x2 y2
bool profile_parse(const uint8_t *d, size_t len, profile_t *out)
{
    if (len < PROFILE_HEADER_V1 || d[0] != 'K' || d[1] != 'M' || (d[2] != 1 && d[2] != 2)) return false;
    bool v2 = d[2] == 2;
    size_t head = v2 ? PROFILE_HEADER_LEN : PROFILE_HEADER_V1;
    uint8_t n = d[5];
    if (d[3] > 3 || n > PROFILE_MAX_NODES || len != head + (size_t)n * PROFILE_NODE_LEN) return false;
    if (u16(&d[6]) == 0 || u16(&d[8]) == 0) return false;
    for (int i = 0; i < n; i++) {
        uint8_t type = d[head + i * PROFILE_NODE_LEN];
        if (type < NODE_HOLD || type > (v2 ? NODE_MENU : NODE_SWIPE)) return false;
    }

    *out = (profile_t){
        .rotation = d[3], .toggle_code = d[4], .node_count = n,
        .screen_w = u16(&d[6]), .screen_h = u16(&d[8]),
        .joy_up = d[10], .joy_left = d[11], .joy_down = d[12], .joy_right = d[13],
        .joy_x = u16(&d[14]), .joy_y = u16(&d[16]), .joy_r = u16(&d[18]),
        .sprint_percent = !d[33] && u16(&d[34]) >= 110 && u16(&d[34]) <= 800 ? u16(&d[34]) : 0,
        .look_x = u16(&d[20]), .look_y = u16(&d[22]), .look_w = u16(&d[24]), .look_h = u16(&d[26]),
        .sens_x = u16(&d[28]), .sens_y = u16(&d[30]), .look_mode = d[32] <= LOOK_STEADY ? d[32] : LOOK_SINGLE,
        .cursor_x = v2 ? u16(&d[36]) : 32768, .cursor_y = v2 ? u16(&d[38]) : 32768,
        .sprint_angle = !v2 ? SPRINT_ANGLE_DEFAULT : d[40] <= 80 ? d[40] : 80,
        .touch_ms = v2 && d[41] <= PROFILE_TOUCH_MS_MAX ? d[41] : 0,
    };
    for (int i = 0; i < n; i++) {
        const uint8_t *p = &d[head + i * PROFILE_NODE_LEN];
        out->nodes[i] = (profile_node_t){p[0], p[1], u16(p + 2), u16(p + 4), u16(p + 6), u16(p + 8)};
    }
    return true;
}
