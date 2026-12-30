// iOS／iPadOS 多指防卡視角與低頓挫回歸／壓力測試：
// 直接擷取 touch-side/main/usb.c 的 send_pad 搭配 touch-side/main/ios_look.h 與 mapper.c 實測：
//   1. 任何情況下送出的報告絕不出現剛好 3 指（避免 iOS 輔助使用「縮放」三指手勢整組取消）。
//   2. 進入三指以上（W+Q、左鍵+Q、W+左鍵，不論先滑後按、先按後滑、同毫秒按下、USB 忙延遲）時：
//      - 視角指的按下（0->1）絕不與任何墊底指的按下落在同一份報告，且墊底必已提前落定；
//      - 視角指按住期間（含雙指接力換手、單指穩定換手、加按左鍵開火再放開 4->3 指），墊底指絕不中途重按搶走《和平精英》視角控制權。
//   3. 低頓挫驗證：先滑視角再按第 2 鍵（含單指穩定模式）從抬手到首筆 USB 位移報告 <= 28ms（消除舊版 ~73ms 頓挫），
//      分兩份 USB 報告線性補回位移不瞬移、總位移 100% 守恆；壓槍微停／折返（60~250ms）不誤抬手。
//   4. 6 指隨機亂按 + 30% USB 忙碌下，墊底格與真按鍵格切換必先送 Tip=0 放開，絕不跨座標硬拖。
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mapper.h"
#include "../touch-side/main/ios_look.h"

#define IOS_FINGERS 7
#define RID_IOS_MOUSE 1
#define RID_IOS_PAD 2
#define RID_IOS_ABS 3
#define KEEPALIVE_MS 20

static bool ios = true, net = false;
static uint32_t T, stat_busy, stat_gap, stat_downs;
static uint32_t pad_log_w, pad_merged;
#define PAD_LOG_N 128
static struct { uint32_t ms; uint8_t mask, forced; } pad_log[PAD_LOG_N];

static int usb_busy_pct;
static uint32_t usb_block_until;
static bool linked(void) { return true; }
static bool tud_hid_n_ready(int i)
{
    (void)i;
    if (T < usb_block_until) return false;
    return (rand() % 100) >= usb_busy_pct;
}
static int64_t esp_timer_get_time(void) { return (int64_t)T * 1000LL; }
static bool tud_hid_n_report(int i, int id, const void *r, int n);

#include "pad.inc"

static int report_hist[8];
static bool prev_tip[IOS_FINGERS];
static bool prev_is_dummy[IOS_FINGERS];
static int cur_look_mode;
static uint8_t cur_retap_ms = IOS_LOOK_RETAP_DEFAULT;
static bool check_camera_law;
static float total_look_travel;
static float last_report_look_step;
static uint32_t last_look_move_ms;
static uint16_t prev_look_x[3], prev_look_y[3];

#define ABS_LOG_MAX 256
static abs_mouse_report_t abs_log[ABS_LOG_MAX];
static int abs_log_n;
// 相對滑鼠：累計送出的位移、按鍵變化次數，last_id = 最後一份滑鼠報告是哪一種
static struct { long x, y; int n, downs, ups; uint8_t btn; uint32_t down_ms, up_ms; } rel;
static int last_mouse_id;

static bool is_dummy_pos(uint16_t x, uint16_t y)
{
    return (abs((int)x - (int)dummy_x[0]) <= 2 && abs((int)y - (int)dummy_y[0]) <= 2) ||
           (abs((int)x - (int)dummy_x[1]) <= 2 && abs((int)y - (int)dummy_y[1]) <= 2);
}

static bool tud_hid_n_report(int i, int id, const void *v, int size)
{
    (void)i;
    if (id == RID_IOS_ABS) {
        assert(size == sizeof(abs_mouse_report_t));
        const abs_mouse_report_t *a = (const abs_mouse_report_t *)v;
        assert(a->buttons == 0 && rel.btn == 0);          // 只用來定位：不帶按鍵，也絕不能在按住時插進來
        if (abs_log_n < ABS_LOG_MAX) abs_log[abs_log_n++] = *a;
        last_mouse_id = id;
        return true;
    }
    if (id == RID_IOS_MOUSE) {
        assert(size == sizeof(mouse_report_out_t));
        const mouse_report_out_t *q = (const mouse_report_out_t *)v;
        assert(q->wheel == 0);
        if (q->buttons & ~rel.btn) { rel.downs++; rel.down_ms = T; }
        if (rel.btn & ~q->buttons) { rel.ups++; rel.up_ms = T; }
        rel.btn = q->buttons;
        rel.x += q->x; rel.y += q->y; rel.n++;
        last_mouse_id = id;
        return true;
    }
    assert(id == RID_IOS_PAD && size == sizeof(pad_report_t));
    const pad_report_t *r = (const pad_report_t *)v;

    int active = 0;
    for (int k = 0; k < IOS_FINGERS; k++) {
        if (r->f[k].flags & 1) active++;
    }
    assert(active != 3); // 鐵律 1：任何時刻絕不能向 iOS 送出剛好 3 指！
    report_hist[active]++;

    int first_btn = (cur_look_mode == LOOK_RELAY) ? 3 : 2;
    bool look_down = false, look_began = false;
    bool dummy_began = false;
    int real_keys_down = (r->f[0].flags & 1) ? 1 : 0;
    float step_move = 0.0f;

    for (int k = 0; k < IOS_FINGERS; k++) {
        bool d = (r->f[k].flags & 1) != 0;
        bool dum = d && is_dummy_pos(r->f[k].x, r->f[k].y);

        // 鐵律 4：同一格按住期間，絕不能在未送 Tip=0 的情況下從墊底直接變成真按鍵（反之亦然）
        if (d && prev_tip[k]) {
            assert(dum == prev_is_dummy[k]);
        }

        if (k >= 1 && k < first_btn) {
            if (d) look_down = true;
            if (d && !prev_tip[k]) {
                look_began = true;
            } else if (d && prev_tip[k]) {
                float dist = hypotf((float)((int)r->f[k].x - (int)prev_look_x[k]),
                                    (float)((int)r->f[k].y - (int)prev_look_y[k]));
                total_look_travel += dist;
                if (dist > step_move) step_move = dist;
            }
            if (d) { prev_look_x[k] = r->f[k].x; prev_look_y[k] = r->f[k].y; }
        } else if (k >= first_btn && k < PAD_DUMMY) {
            if (d && !dum) real_keys_down++;
        }

        if (dum && !prev_tip[k]) dummy_began = true;

        prev_tip[k] = d;
        if (d) prev_is_dummy[k] = dum;
    }

    if (step_move > 0.0f) {
        last_report_look_step = step_move;
        last_look_move_ms = T;
    }

    if (check_camera_law) {
        // 鐵律 2a：無論按著幾個鍵（含單按 1 個方向鍵 W + 雙指接力！），只要視角指在畫面上，任何墊底指絕不能新按下（0->1）搶走《和平精英》視角控制權！
        if (look_down) assert(!dummy_began);
        // 鐵律 2b：三指以上多鍵態中視角指新按下（0->1）時，主墊底必須早已在先前報告中落定（絕不同幀競爭 NSSet 順序）！
        if (look_began && real_keys_down >= 2) {
            assert((r->f[PAD_DUMMY].flags & 1) != 0);
            assert(!dummy_began);
        }
    }
    return true;
}

static profile_t make_pubg_ipad_profile(int look_mode)
{
    // 對齊實機 2388x1668 iPad 橫屏鍵位：W 移動、Q 探頭、左鍵開火、右鍵開鏡、空白跳躍
    profile_t p;
    memset(&p, 0, sizeof p);
    p.rotation = 1;
    p.screen_w = 2388;
    p.screen_h = 1668;
    p.joy_up = 0x1A;    // W
    p.joy_left = 0x04;  // A
    p.joy_down = 0x16;  // S
    p.joy_right = 0x07; // D
    p.joy_x = 9000;
    p.joy_y = 48000;
    p.joy_r = 9000;
    p.look_x = 32768;
    p.look_y = 12000;
    p.look_w = 26000;
    p.look_h = 42000;
    p.sens_x = 256;
    p.sens_y = 256;
    p.look_mode = (uint8_t)look_mode;
    p.node_count = 4;
    // Q = 0x14 探頭、左鍵開火、右鍵開鏡、空白 = 0x2C 跳躍（全部放在 x > 0.70 以和上方墊底區明確區分）
    p.nodes[0] = (profile_node_t){.type = NODE_HOLD, .code = 0x14, .x = 50000, .y = 26000};
    p.nodes[1] = (profile_node_t){.type = NODE_HOLD, .code = CODE_MOUSE_LEFT, .x = 57000, .y = 53000};
    p.nodes[2] = (profile_node_t){.type = NODE_HOLD, .code = CODE_MOUSE_RIGHT, .x = 61000, .y = 32000};
    p.nodes[3] = (profile_node_t){.type = NODE_HOLD, .code = 0x2C, .x = 62000, .y = 44000};
    return p;
}

static void init_ios_mapper(mapper_t *m)
{
    mapper_init(m);
    m->slot_limit = 6;
    m->relay_min = 20;
    m->relay_short = 30;
    m->relay_long = 45;
    m->relay_follow = true;
    m->catchup_window = 3;
    m->cursor_system = true;
}

static void step_ios_1ms(ios_look_t *il, mapper_t *m, const profile_t *p, const kmlink_state_t *in)
{
    T++;
    bool relay = (p->look_mode == LOOK_RELAY);
    ios_look_step(il, m, p, in, T, cur_retap_ms,
                  usb_ios_lift_settled(relay),
                  usb_ios_dummy_wait(T, ios_look_lead_for(cur_retap_ms)),
                  usb_ios_look_reported(relay),
                  usb_ios_pad_seq());

    float gx0 = 0.35f, gy0 = 0.01f, gx1 = 0.31f;
    float dx0, dy0, dx1, dy1;
    mapper_to_panel(p->rotation, gx0, gy0, &dx0, &dy0);
    mapper_to_panel(p->rotation, gx1, gy0, &dx1, &dy1);
    usb_set_dummy_pair(dx0, dy0, dx1, dy1, relay);

    touch_t panel[MAPPER_SLOTS];
    for (int i = 0; i < MAPPER_SLOTS; i++) {
        panel[i].down = m->touch[i].down;
        mapper_to_panel(p->rotation, m->touch[i].x, m->touch[i].y, &panel[i].x, &panel[i].y);
    }
    send_pad(panel, T, 8);
    bool pointer = m->game_mode && m->cursor_active;
    float cs = p->cursor_sens ? p->cursor_sens / 256.f : 1;
    usb_send_ios_cursor(pointer, m->cursor_seq, pointer ? m->mouse_buttons : 0, m->cursor_x, m->cursor_y,
                        m->mouse_dx * cs, m->mouse_dy * cs, T);
}

static void flush_all_up(int look_mode)
{
    cur_look_mode = look_mode;
    usb_busy_pct = 0;
    usb_block_until = 0;
    check_camera_law = false;
    touch_t zero[MAPPER_SLOTS] = {0};
    for (int i = 0; i < 60; i++) {
        T++;
        send_pad(zero, T, 8);
    }
    memset(prev_tip, 0, sizeof prev_tip);
    memset(prev_is_dummy, 0, sizeof prev_is_dummy);
}

// 測試六大實戰劇本 × 三種視角模式 × 乾淨/忙碌 USB
static void run_combat_scenarios(int look_mode, int busy_pct, bool hard_block_on_edge)
{
    flush_all_up(look_mode);
    profile_t p = make_pubg_ipad_profile(look_mode);
    mapper_t m;
    init_ios_mapper(&m);
    ios_look_t il = {0};
    kmlink_state_t in = {.session = 1, .flags = KMLINK_F_KEYBOARD | KMLINK_F_MOUSE};

    usb_busy_pct = busy_pct;
    check_camera_law = true;

    step_ios_1ms(&il, &m, &p, &in);

    // 劇本 1：先滑視角 -> 按住 W -> 再按住 Q（使用者最常卡死的 W+Q+轉視角！）+ 長距離拉槍觸發多次接力/邊界換手
    total_look_travel = 0;
    for (int i = 0; i < 120; i++) { in.x += 4; step_ios_1ms(&il, &m, &p, &in); }
    in.keys[0] = 0x1A; // + W
    for (int i = 0; i < 120; i++) { in.x += 4; step_ios_1ms(&il, &m, &p, &in); }
    if (hard_block_on_edge) usb_block_until = T + 9; // 模擬按 Q 瞬間 USB 塞住 9ms
    in.keys[1] = 0x14; // + Q（進入三指！）
    float travel_before_q = total_look_travel;
    for (int i = 0; i < 900; i++) { in.x += 4; step_ios_1ms(&il, &m, &p, &in); }
    assert(total_look_travel - travel_before_q > 1500.0f);

    // 劇本 2：W+Q+持續滑視角期間，反覆點按與按住左鍵開火（3 指 <-> 4 指來回切換，放開左鍵絕不卡住！）
    for (int shot = 0; shot < 4; shot++) {
        in.buttons = 1; // 按下左鍵（4 真指）
        for (int i = 0; i < 140; i++) { in.x += 3; in.y += 1; step_ios_1ms(&il, &m, &p, &in); }
        float before_rel = total_look_travel;
        in.buttons = 0; // 放開左鍵（退回 W+Q+視角 3 真指！）
        for (int i = 0; i < 140; i++) { in.x += 3; step_ios_1ms(&il, &m, &p, &in); }
        assert(total_look_travel - before_rel > 120.0f);
    }

    // 劇本 3a：W+Q 按住不放，滑鼠微停 150ms（模擬左右折返／慢速壓槍），視角指絕不誤抬手造成頓挫！
    for (int i = 0; i < 150; i++) step_ios_1ms(&il, &m, &p, &in);
    assert(m.touch[1].down || (look_mode == LOOK_RELAY && m.touch[2].down));

    // 劇本 3b：滑鼠真正停手 > 310ms（LOOK_IDLE_MS）後自然抬手，雙墊底維持 4 指，再次滑動立即重落！
    for (int i = 0; i < 200; i++) step_ios_1ms(&il, &m, &p, &in);
    assert(!m.touch[1].down && (!(look_mode == LOOK_RELAY) || !m.touch[2].down));
    float before_resume = total_look_travel;
    for (int i = 0; i < 150; i++) { in.x -= 4; step_ios_1ms(&il, &m, &p, &in); }
    assert(total_look_travel - before_resume > 200.0f);

    in.keys[0] = in.keys[1] = 0;
    in.buttons = 0;
    for (int i = 0; i < 120; i++) step_ios_1ms(&il, &m, &p, &in);

    // 劇本 4：按著左鍵開火 + Q 探頭 + 轉視角（先滑再按左鍵+Q）
    for (int i = 0; i < 80; i++) { in.x += 4; step_ios_1ms(&il, &m, &p, &in); }
    in.buttons = 1; // 左鍵
    for (int i = 0; i < 80; i++) { in.x += 4; step_ios_1ms(&il, &m, &p, &in); }
    in.keys[0] = 0x14; // + Q
    float before_fq = total_look_travel;
    for (int i = 0; i < 400; i++) { in.x += 3; in.y += 2; step_ios_1ms(&il, &m, &p, &in); }
    assert(total_look_travel - before_fq > 450.0f);

    in.keys[0] = 0; in.buttons = 0;
    for (int i = 0; i < 120; i++) step_ios_1ms(&il, &m, &p, &in);

    // 劇本 5：先按住 W+Q（僅隔 2ms 極快開始滑滑鼠，以及同毫秒按下並滑動）
    in.keys[0] = 0x1A; in.keys[1] = 0x14;
    if (hard_block_on_edge) usb_block_until = T + 8;
    step_ios_1ms(&il, &m, &p, &in);
    step_ios_1ms(&il, &m, &p, &in);
    for (int i = 0; i < 250; i++) { in.x += 4; step_ios_1ms(&il, &m, &p, &in); }

    // 劇本 6：四鍵滿載（W + Q + 左鍵 + 右鍵 + 視角）再逐一放開回三指、雙指
    in.buttons = 3;
    for (int i = 0; i < 200; i++) { in.x -= 4; step_ios_1ms(&il, &m, &p, &in); }
    in.buttons = 0;
    for (int i = 0; i < 200; i++) { in.x -= 4; step_ios_1ms(&il, &m, &p, &in); }
    in.keys[0] = in.keys[1] = 0;
    for (int i = 0; i < 120; i++) step_ios_1ms(&il, &m, &p, &in);
}

// 驗證三種模式（特別是單指穩定 LOOK_STEADY）在先滑再按 W+Q / 左鍵+Q 時：
// 從按下第 2 鍵到首筆 USB 視角位移報告送出 <= 28ms（舊版為 ~73ms），且首步分攤平滑、不單幀全噴
static void verify_low_latency_retap(void)
{
    for (int mode = 0; mode <= 2; mode++) {
        flush_all_up(mode);
        profile_t p = make_pubg_ipad_profile(mode);
        mapper_t m;
        init_ios_mapper(&m);
        ios_look_t il = {0};
        kmlink_state_t in = {.session = 1, .flags = KMLINK_F_KEYBOARD | KMLINK_F_MOUSE};
        check_camera_law = true;

        step_ios_1ms(&il, &m, &p, &in);
        in.keys[0] = 0x1A; // W
        for (int i = 0; i < 80; i++) { in.x += 3; step_ios_1ms(&il, &m, &p, &in); }

        uint32_t t_press_q = T + 1;
        last_look_move_ms = 0;
        last_report_look_step = 0;
        in.keys[1] = 0x14; // + Q
        uint32_t first_move_latency = 0;
        float first_step = 0;
        for (int i = 0; i < 60; i++) {
            in.x += 3;
            step_ios_1ms(&il, &m, &p, &in);
            if (!first_move_latency && last_look_move_ms >= t_press_q) {
                first_move_latency = last_look_move_ms - t_press_q;
                first_step = last_report_look_step;
            }
        }
        assert(first_move_latency > 0 && first_move_latency <= 28);
        // 28ms 總輸入位移約 84px (~144 pad 單位)，首筆 8ms 報告只分攤約一半，不會單幀全數瞬移
        assert(first_step > 20.0f && first_step < 115.0f);
    }
}

// 驗證自動抬手期間滑鼠位移 100% 保留（USB 實際收到的總行程與不按鍵單指滑動一致）
static void verify_displacement_preserved(void)
{
    flush_all_up(LOOK_STEADY);
    profile_t p = make_pubg_ipad_profile(LOOK_STEADY);
    mapper_t m1, m2;
    init_ios_mapper(&m1);
    init_ios_mapper(&m2);
    ios_look_t il1 = {0}, il2 = {0};
    kmlink_state_t in = {.session = 1, .flags = KMLINK_F_KEYBOARD | KMLINK_F_MOUSE};

    step_ios_1ms(&il1, &m1, &p, &in);
    total_look_travel = 0;
    for (int i = 0; i < 40; i++) { in.x += 2; step_ios_1ms(&il1, &m1, &p, &in); }
    for (int i = 0; i < 120; i++) {
        if (i < 60) in.x += 3;
        step_ios_1ms(&il1, &m1, &p, &in);
    }
    float travel_plain = total_look_travel;

    flush_all_up(LOOK_STEADY);
    in.x = 0;
    step_ios_1ms(&il2, &m2, &p, &in);
    in.keys[0] = 0x1A; // W
    total_look_travel = 0;
    for (int i = 0; i < 40; i++) { in.x += 2; step_ios_1ms(&il2, &m2, &p, &in); }
    in.keys[1] = 0x14; // 按下 Q 觸發自動抬手，同時滑鼠繼續高速滑 60ms！
    for (int i = 0; i < 120; i++) {
        if (i < 60) in.x += 3;
        step_ios_1ms(&il2, &m2, &p, &in);
    }
    float travel_retap = total_look_travel;
    assert(fabsf(travel_retap - travel_plain) <= 2.0f);
}

// 20 萬次隨機按鍵＋滑鼠＋USB 忙碌壓力測試
static void verify_random_mash(void)
{
    flush_all_up(LOOK_RELAY);
    profile_t p = make_pubg_ipad_profile(LOOK_RELAY);
    mapper_t m;
    init_ios_mapper(&m);
    ios_look_t il = {0};
    kmlink_state_t in = {.session = 1, .flags = KMLINK_F_KEYBOARD | KMLINK_F_MOUSE};

    usb_busy_pct = 30;
    check_camera_law = (cur_retap_ms > 0);
    for (int i = 0; i < 200000; i++) {
        if (rand() % 30 == 0) in.keys[0] = (rand() % 2) ? 0x1A : 0; // W
        if (rand() % 35 == 0) in.keys[1] = (rand() % 2) ? 0x14 : 0; // Q
        if (rand() % 40 == 0) in.keys[2] = (rand() % 2) ? 0x2C : 0; // Space
        if (rand() % 30 == 0) in.buttons ^= (uint8_t)(1u << (rand() % 2)); // LMB / RMB
        if (rand() % 3 != 0) {
            in.x += (int16_t)((rand() % 9) - 4);
            in.y += (int16_t)((rand() % 7) - 3);
        }
        step_ios_1ms(&il, &m, &p, &in);
    }
}

// 照 iOS 驅動的規則（IOHIDEventDriver）：同一介面裡所有滑鼠的按鍵依描述符順序合併，後面的蓋掉前面的。
// 左鍵由相對滑鼠送，所以它必須是最後一個有按鍵的滑鼠，否則會被絕對滑鼠停在 0 的按鍵蓋掉。
static void verify_ios_mouse_order(void)
{
    int page = 0, id = 0, last = 0, seen = 0;
    for (size_t i = 0; i < sizeof ios_desc;) {
        int size = ios_desc[i] & 3, tag = ios_desc[i] & 0xFC;
        if (size == 3) size = 4;
        int v = size ? ios_desc[i + 1] : 0;
        if (tag == 0x04) page = v;
        else if (tag == 0x84) id = v;
        else if (tag == 0x80 && page == 9 && !(v & 1)) { last = id; seen |= 1 << id; }
        i += 1 + size;
    }
    assert(seen == (1 << RID_IOS_MOUSE | 1 << RID_IOS_ABS));
    assert(last == RID_IOS_MOUSE);
}

// 驗證 iOS 游標：
//   1. 呼出（及同位置重複呼出）先送微偏喚醒包，再落定自訂十字座標，之後不再送絕對座標；
//   2. 移動、按下、拖動、放開都走相對滑鼠，總位移 = 滑鼠位移 × 靈敏度，一點不丟；
//   3. 拖動全程左鍵只按下一次、放開一次（USB 忙、邊按 W 走位邊拖也一樣）；
//   4. 按住左鍵時收起游標必補送放開（含 USB 忙碌重試）。
static void verify_ios_custom_cursor(void)
{
    verify_ios_mouse_order();
    flush_all_up(LOOK_RELAY);
    profile_t p = make_pubg_ipad_profile(LOOK_RELAY);
    p.toggle_code = 0x35; // `~` 鍵
    p.cursor_x = (uint16_t)lroundf(0.75f * 65535);
    p.cursor_y = (uint16_t)lroundf(0.35f * 65535);
    p.cursor_sens = 512;  // 2.0x 游標靈敏度

    mapper_t m;
    init_ios_mapper(&m);
    m.cursor_enabled = true;
    ios_look_t il = {0};
    kmlink_state_t in = {.session = 1, .flags = KMLINK_F_KEYBOARD | KMLINK_F_MOUSE};

    usb_busy_pct = 25;
    abs_log_n = 0;
    in.keys[0] = 0x1A; // 先按住 W 邊走位邊開游標舔包
    for (int i = 0; i < 30; i++) step_ios_1ms(&il, &m, &p, &in);
    assert(m.touch[0].down);

    const uint16_t want_x = abs_coord(p.cursor_x / 65535.0f), want_y = abs_coord(p.cursor_y / 65535.0f);
    for (int round = 0; round < 3; round++) {             // 不動滑鼠重複呼出，每次都要重新定位
        abs_log_n = 0;
        rel.n = 0;
        in.keys[1] = 0x35; step_ios_1ms(&il, &m, &p, &in);
        in.keys[1] = 0; for (int i = 0; i < 25; i++) step_ios_1ms(&il, &m, &p, &in);
        assert(m.cursor_active && m.touch[0].down && abs_log_n == 2 && rel.n == 0);
        assert(abs_log[0].x != want_x && abs_log[0].y == want_y);          // 微偏喚醒包
        assert(abs_log[1].x == want_x && abs_log[1].y == want_y);          // 精準落定十字
        if (round == 2) break;
        in.keys[1] = 0x35; step_ios_1ms(&il, &m, &p, &in);
        in.keys[1] = 0; for (int i = 0; i < 25; i++) step_ios_1ms(&il, &m, &p, &in);
        assert(!m.cursor_active && abs_log_n == 2 && rel.n == 0);
    }

    // 拖動：滑鼠每 1 ms 都在動的同時按下，短拖、長拖（5 秒，來回甩到邊界外）、不同靈敏度與 USB 忙碌
    const uint16_t sens[3] = {512, 77, 0};                // 2 倍、0.3 倍（小數要累積）、0 = 1 倍
    for (int k = 0; k < 3; k++) for (int busy = 0; busy <= 60; busy += 30) for (int len = 60; len <= 5000; len += 4940) {
        p.cursor_sens = sens[k];
        const float cs = sens[k] ? sens[k] / 256.f : 1;
        usb_busy_pct = 0;
        for (int i = 0; i < 10; i++) step_ios_1ms(&il, &m, &p, &in);
        abs_log_n = 0;
        memset(&rel, 0, sizeof rel);
        usb_busy_pct = busy;
        long mx = 0, my = 0;
        const uint32_t t0 = T + 1;
        in.buttons = 1;
        for (int i = 0; i < len; i++) {
            int vx = (i / 400 & 1) ? -7 : 5, vy = i % 3 - (i / 900 & 1);
            in.x += vx; in.y += vy; mx += vx; my += vy;
            step_ios_1ms(&il, &m, &p, &in);
        }
        assert(rel.downs == 1 && rel.ups == 0 && rel.btn == 1);            // 全程沒有放開過
        assert(rel.down_ms - t0 <= (busy ? 20u : 1u));                      // 按下不等滑鼠停
        in.buttons = 0;
        const uint32_t t1 = T + 1;
        for (int i = 0; i < 25; i++) { in.x += 3; mx += 3; step_ios_1ms(&il, &m, &p, &in); }
        usb_busy_pct = 0;
        for (int i = 0; i < 10; i++) step_ios_1ms(&il, &m, &p, &in);
        assert(rel.downs == 1 && rel.ups == 1 && rel.btn == 0 && rel.up_ms - t1 <= (busy ? 20u : 1u));
        assert(abs_log_n == 0 && last_mouse_id == RID_IOS_MOUSE);
        // 上一輪留下的小數最多影響 1，長拖的浮點誤差再留 1
        assert(fabsf(rel.x - mx * cs) <= 2.5f && fabsf(rel.y - my * cs) <= 2.5f);
        assert(m.touch[0].down);                                           // W 走位全程不斷觸
    }

    // 很短的點擊也要有按有放
    memset(&rel, 0, sizeof rel);
    in.buttons = 1; for (int i = 0; i < 5; i++) step_ios_1ms(&il, &m, &p, &in);
    in.buttons = 0; for (int i = 0; i < 5; i++) step_ios_1ms(&il, &m, &p, &in);
    assert(rel.downs == 1 && rel.ups == 1 && rel.x == 0 && rel.y == 0);

    // 按著左鍵不放直接收起游標（同時模擬 USB 忙碌）：必在 USB 空出後補送放開
    in.buttons = 1;
    for (int i = 0; i < 5; i++) step_ios_1ms(&il, &m, &p, &in);
    assert(rel.btn == 1);
    usb_busy_pct = 40;
    in.keys[1] = 0x35; step_ios_1ms(&il, &m, &p, &in);
    in.keys[1] = 0;
    for (int i = 0; i < 30; i++) step_ios_1ms(&il, &m, &p, &in);
    assert(!m.cursor_active && rel.btn == 0 && rel.downs == 2 && rel.ups == 2);
    assert(m.touch[0].down); // W 走位全程不斷觸！
}

// 驗證五個預設檔位（0 關閉／12／18／28／45 ms）：
//   1. 僅這五個合法值通過 ios_look_retap_valid，刷入韌體預設為 0ms（關閉，僅用墊底鍵）；
//   2. 0ms（關閉）時完全不抬起視角指（0 停頓），同時 usb.c 雙墊底仍確保 0 次三指報告（含預設雙指接力 LOOK_RELAY）；
//   3. 12 / 18 / 28 / 45 ms 四檔各自的首筆位移延遲嚴格對齊檔位區間，且全部遵守防搶視角鐵律。
static void verify_five_retap_gears(void)
{
    assert(IOS_LOOK_RETAP_DEFAULT == 0);
    const uint8_t gears[5] = {0, 12, 18, 28, 45};
    for (int v = 0; v < 256; v++) {
        bool expect = (v == 0 || v == 12 || v == 18 || v == 28 || v == 45);
        assert(ios_look_retap_valid((uint8_t)v) == expect);
    }

    for (int mode = LOOK_RELAY; mode <= LOOK_STEADY; mode++) {
        for (int g = 0; g < 5; g++) {
            cur_retap_ms = gears[g];
            flush_all_up(mode);
            profile_t p = make_pubg_ipad_profile(mode);
            mapper_t m;
            init_ios_mapper(&m);
            ios_look_t il = {0};
            kmlink_state_t in = {.session = 1, .flags = KMLINK_F_KEYBOARD | KMLINK_F_MOUSE};
            check_camera_law = (cur_retap_ms > 0);

            step_ios_1ms(&il, &m, &p, &in);
            in.keys[0] = 0x1A; // W
            for (int i = 0; i < 60; i++) { in.x += 2; step_ios_1ms(&il, &m, &p, &in); }

            uint32_t t_press_q = T + 1;
            last_look_move_ms = 0;
            in.keys[1] = 0x14; // + Q
            uint32_t first_move = 0;
            bool got_move = false, ever_lifted = false;
            for (int i = 0; i < 90; i++) {
                in.x += 2;
                step_ios_1ms(&il, &m, &p, &in);
                if (!m.touch[1].down && !(mode == LOOK_RELAY && m.touch[2].down)) ever_lifted = true;
                if (!got_move && last_look_move_ms >= t_press_q) {
                    got_move = true;
                    first_move = last_look_move_ms - t_press_q;
                }
            }
            assert(got_move);
            if (cur_retap_ms == 0) {
                assert(!ever_lifted && first_move <= 8);
            } else {
                assert(ever_lifted && first_move >= cur_retap_ms && first_move <= (uint32_t)cur_retap_ms + 11);
            }
        }
    }
    cur_retap_ms = IOS_LOOK_RETAP_DEFAULT;
}

// 回歸測試：單按 1 個方向鍵（W）＋雙指接力連續大幅轉視角（及開啟延遲抬手鬆開 W 期間），絕不半途拍下墊底指搶視角
static void verify_single_dir_relay_no_steal(void)
{
    flush_all_up(LOOK_RELAY);
    profile_t p = make_pubg_ipad_profile(LOOK_RELAY);
    mapper_t m;
    init_ios_mapper(&m);
    m.joy_style = JOY_NATURAL;
    m.joy_tune = joy_preset_tune(JOY_NATURAL);
    m.joy_tune.hold_ms = 260;
    m.joy_tune_custom = true;
    ios_look_t il = {0};
    kmlink_state_t in = {.session = 1, .flags = KMLINK_F_KEYBOARD | KMLINK_F_MOUSE};

    check_camera_law = true;
    total_look_travel = 0;
    // 1) 先不按鍵雙指接力滑動，再於接力中途按下 W 並持續轉視角 1 秒，再鬆開 W（進入 260ms 延遲抬手）繼續轉視角
    for (int t = 0; t < 1500; t++) {
        in.keys[0] = (t >= 140 && t < 1050) ? 0x1A : 0;
        if (t % 4 == 0) in.x += 12;
        step_ios_1ms(&il, &m, &p, &in);
    }
    assert(total_look_travel > 2500.0f);
}

int main(void)
{
    srand(20261218);
    memset(report_hist, 0, sizeof report_hist);

    // 1. 先測刷入韌體預設狀態（IOS_LOOK_RETAP_DEFAULT = 0 關閉三指防卡屏＋僅用墊底鍵＋預設雙指接力）
    cur_retap_ms = IOS_LOOK_RETAP_DEFAULT;
    assert(cur_retap_ms == 0);
    verify_ios_custom_cursor();
    verify_random_mash();

    // 2. 再測開啟《和平精英》三指防卡視角（18ms 檔位）與五檔切換
    cur_retap_ms = 18;
    for (int mode = 0; mode <= 2; mode++) {
        run_combat_scenarios(mode, 0, false);
        run_combat_scenarios(mode, 25, true);
    }
    verify_low_latency_retap();
    verify_displacement_preserved();
    verify_single_dir_relay_no_steal();
    verify_random_mash();
    verify_five_retap_gears();

    assert(report_hist[3] == 0);
    printf("iOS 防三指卡視角與低頓挫測試全部通過（各觸點數報告分佈：1指=%d 2指=%d 3指=%d 4指=%d 5指=%d 6指=%d 7指=%d）\n",
           report_hist[1], report_hist[2], report_hist[3], report_hist[4], report_hist[5], report_hist[6], report_hist[7]);
    return 0;
}
