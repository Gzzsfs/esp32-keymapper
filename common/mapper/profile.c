#include "profile.h"
#include <math.h>
#include <string.h>

static uint16_t u16(const uint8_t *p) { return p[0] | (p[1] << 8); }

// [0]'K' [1]'M' [2]版本 [3]rotation [4]toggle [5]node_count [6..7]w [8..9]h [10..13]上左下右
// [14]joy_x [16]joy_y [18]joy_r [20]look_x [22]look_y [24]look_w [26]look_h [28]sens_x [30]sens_y
// [32]look_mode（未知值當 0） [33]非 0 = 關閉奔跑（APP 1.4 寫過） [34..35]奔跑距離百分比，0 = 不用
// 版本 2 加上 [36]游標 x [38]游標 y [40]斜跑角度（度，0..80） [41]觸控回報間隔（毫秒，0 = 不限；舊版寫 0） [42..43]保留
//   [42] bit0 = 游標按住才顯示（2026-12-11 起；舊韌體當保留位忽略，照舊按一下切換）
//        bit1 = 按一下 Shift 切換奔跑（2026-12-11 起；舊韌體忽略，照舊按住 Shift）
//        bit2..7 = 遊戲游標靈敏度 v（2026-12-12 起；舊韌體忽略，照舊 1 倍）：0 = 1 倍，1..63 = 2^((v-32)/16) 倍（約 0.26～3.8）
// 版本 3 加上 [43]步驟數（預留給步驟序列，目前必須為 0）
//   [44]輪盤隨機框 x [46]y [48]w（0 = 不隨機） [50]h
// 之後每個節點：版本 1、2 為 10 byte：type code x y x2 y2（背包鍵 NODE_BAG：x y = 打開的位置，x2 y2 = 關閉的位置）
//   版本 3 為 18 byte，再加 [10]觸發旗標 NF_* [11]落點半徑（0 = 預設） [12]hold_ms [14]repeat_ms
//   [16]用途：開火、瞄準等專用按鈕的編號，只給網頁和 APP 顯示名稱，板子不看（2026-12-31 起，之前寫 0） [17]步驟數（預留，目前必須為 0）
// 版本 4（2026-12-29 起）：頭和版本 3 相同，每個節點 22 byte，再加 [18..20]組合鍵（要先按住的鍵，0 = 沒有） [21]保留，目前必須為 0
//   舊固件不認得版本 4，整份拒絕。不能當成沒有組合鍵：那樣 F 和 Ctrl+F 會一起觸發
// 版本 5（2026-12-31 起）：和版本 4 相同，[10] 多了 NF_SHORT、NF_LONG，[21]是長短按的分界（10 毫秒為單位）
//   舊固件一樣整份拒絕，否則短按和長按的位置會一起觸發
// APP 和網頁只有用到版本 3、4、5 的功能時才寫那個版本，否則照舊寫版本 2
//
// 後面可以再接一段編輯資料（2026-12-28 起，沒有也可以）。映射用不到，板子只核對長度、原樣存回；
// 網頁和 APP 靠它還原按鍵大小、關閉的功能原本的設定。前面那段的內容不變，舊 APP 來讀時只給前面那段：
//   [0]'K' [1]'X' [2]1 [3]節點數（和前面相同） [4]bit0 輪盤開 bit1 視角開 bit2 輪盤隨機開 [5]保留 [6..9]輪盤按鍵上左下右
//   [10]奔跑鈕大小（0 = 跟著輪盤） [12]奔跑距離百分比 [14]視角 w [16]h [18]隨機框 x [20]y [22]w [24]h
//   每個節點 16 byte：[0]圓圈半徑（相對螢幕短邊） [2]x2 [4]y2 [6]多功能半徑 [8]多功能靈敏度 [10]hold_ms [12]repeat_ms [14]觸發方式 [15]背包按住
size_t profile_core_len(const uint8_t *d, size_t len)
{
    if (len < PROFILE_HEADER_V1 || d[0] != 'K' || d[1] != 'M' || d[2] < 1 || d[2] > PROFILE_VERSION || d[5] > PROFILE_MAX_NODES) return 0;
    size_t n = d[5], core = d[2] == 1 ? PROFILE_HEADER_V1 + n * PROFILE_NODE_V2 : d[2] == 2 ? PROFILE_HEADER_V2 + n * PROFILE_NODE_V2
                                      : PROFILE_HEADER_LEN + n * (d[2] == 3 ? PROFILE_NODE_LEN : PROFILE_NODE_V4);
    if (len == core) return core;
    const uint8_t *x = d + core;
    return len == core + PROFILE_VIEW_HEAD + n * PROFILE_VIEW_NODE && x[0] == 'K' && x[1] == 'X' && x[2] == 1 && x[3] == n ? core : 0;
}

// 排好序、去掉重複和主鍵自己，mapper 才能直接比對兩個組合是不是一樣
static void add_combo(profile_node_t *k, const uint8_t *c)
{
    int n = 0;
    for (int j = 0; j < PROFILE_COMBO_MAX; j++) {
        if (!c[j] || c[j] == k->code || memchr(k->combo, c[j], n)) continue;
        int at = n++;
        for (; at && k->combo[at - 1] > c[j]; at--) k->combo[at] = k->combo[at - 1];
        k->combo[at] = c[j];
    }
}

// 長短按：整理成 mapper 可以直接用的樣子
static void fix_press(profile_t *p)
{
    for (int i = 0; i < p->node_count; i++) {
        profile_node_t *k = &p->nodes[i];
        if (k->type == NODE_MENU || k->code == CODE_WHEEL_UP || k->code == CODE_WHEEL_DOWN) k->flags &= ~(NF_SHORT | NF_LONG);   // 多功能鍵自己就分長短；滾輪沒有按住狀態
        if (k->flags & NF_SHORT) k->flags &= ~NF_MASK;            // 短按只點一下，沒有連點、按住可言（背包的「按住打開」也是）
        if (k->flags & NF_LONG) k->flags &= ~NF_HOLD_FIRST;       // 已經等過分界了，不再等一次
        if (!(k->flags & (NF_SHORT | NF_LONG))) k->split_ms = 0;
        else if (!k->split_ms) k->split_ms = PROFILE_SPLIT_DEFAULT;
    }
    // 同一個鍵的分界不一樣時取最小的，否則中間那段時間會兩個都觸發或都不觸發
    for (int i = 0; i < p->node_count; i++) for (int j = 0; j < p->node_count; j++) {
        profile_node_t *a = &p->nodes[i];
        const profile_node_t *b = &p->nodes[j];
        if (a->split_ms && b->split_ms && b->split_ms < a->split_ms && a->code == b->code && !memcmp(a->combo, b->combo, sizeof a->combo)) a->split_ms = b->split_ms;
    }
}

bool profile_parse(const uint8_t *d, size_t len, profile_t *out)
{
    len = profile_core_len(d, len);
    if (!len) return false;
    uint8_t ver = d[2];
    size_t head = ver == 1 ? PROFILE_HEADER_V1 : ver == 2 ? PROFILE_HEADER_V2 : PROFILE_HEADER_LEN;
    size_t node_len = ver >= 4 ? PROFILE_NODE_V4 : ver == 3 ? PROFILE_NODE_LEN : PROFILE_NODE_V2;
    uint8_t n = d[5];
    if (d[3] > 3) return false;
    if (u16(&d[6]) == 0 || u16(&d[8]) == 0) return false;
    if (ver >= 3 && d[43] != 0) return false;                    // 這一版還不會執行步驟序列
    for (int i = 0; i < n; i++) {
        const uint8_t *p = &d[head + i * node_len];
        if (p[0] < NODE_HOLD || p[0] > (ver >= 2 ? NODE_BAG : NODE_SWIPE)) return false;
        if (ver >= 3 && p[17] != 0) return false;
        if (ver >= 4) {
            if (ver == 4 ? p[21] != 0 : (p[10] & NF_SHORT) && (p[10] & NF_LONG)) return false;
            for (int j = 18; j < 18 + PROFILE_COMBO_MAX; j++) if (p[j] > CODE_MOUSE_FORWARD) return false;   // 滾輪沒有按住狀態
        }
    }

    *out = (profile_t){
        .rotation = d[3], .toggle_code = d[4], .node_count = n, .cursor_hold = ver >= 2 && (d[42] & 1), .sprint_toggle = ver >= 2 && (d[42] & 2),
        .cursor_sens = ver >= 2 && d[42] >> 2 ? (uint16_t)lroundf(256 * exp2f(((d[42] >> 2) - 32) / 16.f)) : 256,
        .screen_w = u16(&d[6]), .screen_h = u16(&d[8]),
        .joy_up = d[10], .joy_left = d[11], .joy_down = d[12], .joy_right = d[13],
        .joy_x = u16(&d[14]), .joy_y = u16(&d[16]), .joy_r = u16(&d[18]),
        .sprint_percent = !d[33] && u16(&d[34]) >= 110 && u16(&d[34]) <= 800 ? u16(&d[34]) : 0,
        .look_x = u16(&d[20]), .look_y = u16(&d[22]), .look_w = u16(&d[24]), .look_h = u16(&d[26]),
        .sens_x = u16(&d[28]), .sens_y = u16(&d[30]), .look_mode = d[32] <= LOOK_STEADY ? d[32] : LOOK_SINGLE,
        .cursor_x = ver >= 2 ? u16(&d[36]) : 32768, .cursor_y = ver >= 2 ? u16(&d[38]) : 32768,
        .sprint_angle = ver < 2 ? SPRINT_ANGLE_DEFAULT : d[40] <= 80 ? d[40] : 80,
        .touch_ms = ver >= 2 && d[41] <= PROFILE_TOUCH_MS_MAX ? d[41] : 0,
    };
    if (ver >= 3) {
        out->joy_range_x = u16(&d[44]); out->joy_range_y = u16(&d[46]);
        out->joy_range_w = u16(&d[48]); out->joy_range_h = u16(&d[50]);
        if (!out->joy_range_h) out->joy_range_w = 0;
    }
    for (int i = 0; i < n; i++) {
        const uint8_t *p = &d[head + i * node_len];
        profile_node_t *k = &out->nodes[i];
        *k = (profile_node_t){p[0], p[1], u16(p + 2), u16(p + 4), u16(p + 6), u16(p + 8), .radius = PROFILE_RADIUS_DEFAULT};
        if (ver >= 3) {
            k->flags = p[10] & (NF_MASK | NF_STOP_RUN | (ver >= 5 ? NF_SHORT | NF_LONG : 0));
            if (p[11]) k->radius = p[11];
            k->hold_ms = u16(p + 12);
            k->repeat_ms = u16(p + 14);
        }
        if (ver >= 4) add_combo(k, p + 18);
        if (ver >= 5) k->split_ms = p[21] * 10;
    }
    fix_press(out);
    return true;
}
