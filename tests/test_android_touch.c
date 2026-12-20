// Android 韌體端到端測試：實際 mapper_step、直屏旋轉、usb_send_touch，僅 TinyUSB 端點是模擬的。
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "mapper.h"

enum { ITF_TOUCH, ios = 0, net = 0 };
static uint32_t stat_busy, stat_downs, stat_gap;
static bool online, ready, reject;
static bool linked(void) { return online; }
static bool tud_hid_n_ready(int itf) { assert(itf == ITF_TOUCH); return ready; }
static bool tud_hid_n_report(int itf, int id, const void *report, size_t size);
static bool send_pad(const touch_t *t, uint32_t now, uint8_t min_ms)
{ (void)t; (void)now; (void)min_ms; assert(0); return false; }
#include "android.inc"

static touch_report_t wire;
static unsigned packets, active, lifts;
static uint16_t last_x[MAPPER_SLOTS], last_y[MAPPER_SLOTS];
static bool tud_hid_n_report(int itf, int id, const void *report, size_t size)
{
    assert(ready && itf == ITF_TOUCH && id == RID_TOUCH && size == sizeof wire && size == 49);
    if (reject) return false;
    memcpy(&wire, report, sizeof wire);
    assert(wire.count && wire.count <= MAPPER_SLOTS);
    unsigned seen = 0, next = 0;
    for (unsigned i = 0; i < wire.count; i++) {
        unsigned s = wire.c[i].id;
        assert(s < MAPPER_SLOTS && !(seen & (1u << s)));
        assert(wire.c[i].tip <= 1 && wire.c[i].x <= 32767 && wire.c[i].y <= 32767);
        seen |= 1u << s;
        if (wire.c[i].tip) {
            next |= 1u << s;
            last_x[s] = wire.c[i].x;
            last_y[s] = wire.c[i].y;
        } else {
            assert(active & (1u << s));
            assert(last_x[s] == wire.c[i].x && last_y[s] == wire.c[i].y);
            if (!s) lifts++;
        }
    }
    assert(!(active & ~seen));                  // 每根舊手指都有明確的按住或抬起
    active = next;
    packets++;
    return true;
}

static void disconnect(void)
{
    online = false;
    touch_t t[MAPPER_SLOTS] = {0};
    assert(usb_send_touch(t, 0, 0));
    assert(!usb_android_diag().mask);
    online = ready = true;
    reject = false;
    packets = active = lifts = 0;
    memset(&wire, 0, sizeof wire);
    stat_busy = stat_gap = stat_downs = 0;
}

static void test_busy(void)
{
    disconnect();
    usb_android_diag_t start = usb_android_diag();
    touch_t t[MAPPER_SLOTS] = {0};
    t[0] = (touch_t){true, .72f, .18f};
    ready = false;
    assert(!usb_send_touch(t, 100, 8));
    t[0].x -= .02f;
    ready = true;
    assert(usb_send_touch(t, 102, 8) && last_x[0] == coord(.72f));  // 起點
    assert(usb_send_touch(t, 104, 8) && packets == 1);
    reject = true;                                                 // ready 之後提交也可能失敗
    assert(!usb_send_touch(t, 110, 8));
    t[0].down = false;
    assert(!usb_send_touch(t, 111, 8));
    t[0] = (touch_t){true, .33f, .15f};
    reject = false;
    assert(usb_send_touch(t, 112, 8) && !active && lifts == 1);
    t[0].x += .04f;
    assert(usb_send_touch(t, 113, 8) && active == 1 && last_x[0] == coord(.33f));
    assert(usb_send_touch(t, 115, 8) && packets == 3);
    t[0].down = false;
    assert(usb_send_touch(t, 116, 8) && !active && lifts == 2);
    assert(stat_busy == 3 && stat_downs == 2);
    assert(usb_android_diag().joy_up - start.joy_up == 2 && usb_android_diag().all_up - start.all_up == 2);
    t[1] = (touch_t){true, .85f, .3f};
    ready = false;
    assert(!usb_send_touch(t, 117, 0));
    disconnect();
    t[1].down = false;
    assert(usb_send_touch(t, 120, 0) && !packets);                   // 不補送斷線前的觸點
}

#define F(v) ((uint16_t)((v) * 65535))
static profile_t p;
static mapper_t m;
static kmlink_state_t k;
static uint32_t now;
static float peak;
static int fingers;

static void setup(uint8_t style, uint8_t mode)
{
    disconnect();
    p = (profile_t){.rotation = 1, .toggle_code = 0x35, .screen_w = 2400, .screen_h = 1080,
        .joy_up = 0x1A, .joy_left = 0x04, .joy_down = 0x16, .joy_right = 0x07, .joy_x = F(.18), .joy_y = F(.72), .joy_r = F(.14),
        .look_x = F(.45), .look_y = F(.15), .look_w = F(.35), .look_h = F(.6), .sens_x = 256, .sens_y = 256, .look_mode = mode,
        .cursor_x = F(.5), .cursor_y = F(.5), .sprint_angle = 45, .node_count = 2,
        .nodes = {{.type = NODE_HOLD, .code = CODE_MOUSE_LEFT, .x = F(.88), .y = F(.62)},
                  {.type = NODE_HOLD, .code = 0x2c, .x = F(.92), .y = F(.8)}}};
    mapper_init(&m);
    m.android_touch = true;
    mapper_set_joy(&m, style, joy_preset_tune(style));
    k = (kmlink_state_t){0};
    now = UINT32_MAX - 350;
    mapper_step(&m, &p, &k, now);
}

static void tick(unsigned dt)
{
    touch_t old = m.touch[0], panel[MAPPER_SLOTS] = {0};
    now += dt;
    m.joy_wait = usb_android_joy_wait();
    mapper_step(&m, &p, &k, now);
    fingers = 0;
    for (int i = 0; i < MAPPER_SLOTS; i++) {
        touch_t t = m.touch[i];
        if (!t.down) continue;
        assert(t.x >= 0 && t.x <= 1 && t.y >= 0 && t.y <= 1);
        panel[i].down = true;
        mapper_to_panel(p.rotation, t.x, t.y, &panel[i].x, &panel[i].y);
        fingers++;
    }
    touch_t joy = m.touch[0];
    if (joy.down) {
        assert(joy.x >= .02799f && joy.x <= .48001f && joy.y >= .02999f && joy.y <= .96201f);
        if (old.down) {
            float dist = hypotf((joy.x - old.x) * p.screen_w, (joy.y - old.y) * p.screen_h);
            assert(dist <= (fingers >= 2 ? 2.5f : 3.1f) * (dt > 4 ? 4 : dt) + .001f);
            if (dt == 1 && fingers >= 3) peak = fmaxf(peak, dist);
        }
    }
    bool ok = usb_send_touch(panel, now, p.touch_ms);
    if (!ok) assert(!ready || reject);
    assert(active == usb_android_diag().mask);
}

static void steps(int n) { while (n--) tick(1); }

// 直接看成功送到 USB 的觸點，避免只在映射器內變快、實際送出仍慢一拍。
static void test_look_start(void)
{
    for (int mode = LOOK_SINGLE; mode <= LOOK_STEADY; mode++) {
        setup(JOY_DEEP, mode);
        p.sens_x = 44;
        p.sens_y = 43;
        k.keys[0] = p.joy_up;
        k.buttons = 1;
        steps(400);
        k.y += 16;                              // 壓槍只拉一下，接著完全停手
        tick(1);
        assert((active & 3) == 3);
        int y0 = last_x[1];                     // 旋轉 1，直屏 X = 1 - 橫屏 Y
        tick(1);
        assert(last_x[1] == y0);
        if (mode == LOOK_STEADY) {
            steps(16);
            assert(last_x[1] == y0);            // 保留穩定模式的 18 ms 按下時間
            steps(20);
        } else {
            tick(1);
            assert(last_x[1] < y0);
            steps(3);
        }
        int y1 = last_x[1];
        assert(fabsf((y0 - y1) * 1080.f / 32767 - 16 * 43.f / 256) < .05f);
        steps(20);
        assert(last_x[1] == y1 && !lifts);
        k.y -= 16;
        tick(1);
        assert(last_x[1] == y0);                // 穩定移動時反向不用重新等待
    }

    // 單指越界後，抬起期間累積的位移保留較長的補償窗口。
    setup(JOY_DEEP, LOOK_SINGLE);
    for (int i = 0; i < 80 && !m.look_lifting; i++) { k.x += 20; tick(1); }
    assert(m.look_lifting);
    for (int i = 0; i < 20 && m.look_lifting; i++) { k.x += 5; tick(1); }
    assert(!m.look_lifting && m.touch[1].down && m.catchup_steps == 12);
}

// 接力時，遊戲可能繼續跟原指，也可能立刻改跟新指。兩種都要算，不能把兩指位移相加。
static void test_look_relay(void)
{
    for (int moving = 0; moving <= 1; moving++)
    for (int vertical = 0; vertical <= 1; vertical++)
    for (int poll = 1; poll <= 4; poll *= 2)
    for (int phase = 0; phase < poll; phase++) {
        setup(JOY_DEEP, LOOK_RELAY);
        p.look_w = F(.434);
        p.look_h = F(.46);
        p.sens_x = 44;
        p.sens_y = 43;
        k.keys[0] = p.joy_up;
        k.buttons = 1;
        steps(600);
        assert(m.joy_quiet);
        int old = 0, recent = 0, transfers = 0, pause = 0, worst = 0, guarded = 0;
        float got_old = 0, got_new = 0;
        for (int i = 0; i < 1240; i++) {
            if (moving) k.keys[1] = i % 100 < 50 ? p.joy_left : p.joy_right;
            if (i < 1200) {
                if (vertical) k.y += 9;
                else k.x += 72;
            }
            ready = (i + phase) % poll == 0;
            unsigned prev = active;
            uint16_t *pos = vertical ? last_x : last_y;
            int was[3] = {0, pos[1], pos[2]};
            tick(1);
            assert((active & 1) && !lifts);
            if (m.relay && m.relay_guarded) {
                guarded++;
                assert(!m.relay_moving && m.relay_hold == m.relay_min);
            }
            if (!old && !(active & 6)) continue;
            assert(active & 6);
            for (int s = 1; s <= 2; s++) {
                if ((active & (1u << s)) && !(prev & (1u << s))) {
                    recent = s;
                    transfers++;
                }
            }
            if (!old || !(active & (1u << old))) old = recent;
            assert(old && recent && (active & (1u << recent)));
            int d = prev & (1u << recent) ? pos[recent] - was[recent] : 0;
            if (prev & (1u << old)) got_old += pos[old] - was[old];
            got_new += d;
            if (i >= 30 && i < 1200) {
                pause = d ? 0 : pause + 1;
                if (pause > worst) worst = pause;
            }
        }
        float target = 1200 * (vertical ? 9 * 43.f : 72 * 44.f) / 256;
        float scale = (vertical ? -1080.f : 2400.f) / 32767 / target;
        assert(transfers >= 4 && !m.relay && (guarded > 0) == moving);
        if (moving) {
            // 輪盤換向時不增加第三根滑動中的指頭，重疊只保留 4 ms。
            assert(worst <= m.relay_min + poll - 1);
            assert(fabsf(got_old * scale - 1) < .03f);
            assert(got_new * scale > .91f && got_new * scale < 1.01f);
        } else {
            assert(worst <= 2 * poll);
            assert(fabsf(got_old * scale - 1) < .01f);
            assert(got_new * scale > .97f && got_new * scale < 1.01f);
        }
        ready = true;
        k.buttons = k.keys[0] = k.keys[1] = 0;
        steps(500);
        assert(!active && lifts == 1);
    }
}

// 慢端點只看到一次交接就換指時，不能在抬起舊指時再把已經轉過的距離算一次。
static void test_slow_relay(void)
{
    for (int scenario = 0; scenario < 3; scenario++)
    for (int phase = 0; phase < 8; phase++) {
        setup(JOY_DEEP, LOOK_RELAY);
        p.look_w = F(.434);
        p.sens_x = 44;
        p.touch_ms = scenario == 1 ? 20 : 0;
        int speed = scenario == 2 ? 150 : 72;
        int first = 0, switches = 0;
        float moved = 0;
        for (int i = 0; i < 1240; i++) {
            if (i < 1200) k.x += speed;
            unsigned prev = active;
            int y1 = last_y[1], y2 = last_y[2];
            ready = (i + phase) % 8 == 0;
            tick(1);
            if (!(active & 6)) { assert(!first); continue; }
            if (!first || !(active & (1u << first))) {
                first = active & 2 ? 1 : 2;
                switches++;
            }
            if (prev & (1u << first)) moved += last_y[first] - (first == 1 ? y1 : y2);
        }
        float target = 1200 * speed * 44.f / 256;
        float fraction = moved * 2400.f / 32767 / target;
        assert(switches >= 10 && fraction <= 1.01f);
        assert(fraction > (scenario == 0 ? .99f : .80f));
        ready = true;
        steps(400);
        assert(!active);
    }
}

static void test_modes(void)
{
    for (int s = JOY_CLASSIC; s <= JOY_DEEP; s++) {
        for (int look = LOOK_SINGLE; look <= LOOK_STEADY; look++) {
            setup(s, look);
            k.keys[0] = p.joy_up;
            steps(400);
            assert(m.touch[0].y < .66f);                           // 不能在推出前就定住
            unsigned n = packets;
            uint16_t x = last_x[0], y = last_y[0];
            steps(1000);
            assert(packets - n == 1000 / KEEPALIVE_MS && x == last_x[0] && y == last_y[0]);
            int overlap = 0;
            for (int i = 0; i < 1000; i++) {
                k.x += 14;
                tick(1);
                assert(active & 1);
                assert(x == last_x[0] && y == last_y[0]);
                if (fingers >= 3) overlap++;
            }
            assert(look == LOOK_RELAY ? overlap > 0 : !overlap);
            k.keys[1] = 0x2c;
            k.buttons = 1;
            steps(400);
            n = packets;
            steps(1000);
            assert(fingers == 3 && packets - n == 1000 / KEEPALIVE_MS);
            assert(!lifts && x == last_x[0] && y == last_y[0]);
            k.keys[0] = 0;
            tick(1);
            assert(lifts == 1 && !(active & 1) && fingers == 2);

            // 接力剛開始、結束的當幀連續換向。W/S 重疊時仍有實體方向鍵按住。
            setup(s, look);
            k.keys[0] = p.joy_up;
            for (int i = 0; i < 1600; i++) {
                k.keys[1] = i % 100 == 50 ? p.joy_down : i % 100 < 40 ? p.joy_left : p.joy_right;
                k.x += 14;
                tick(1);
                assert(m.touch[0].down && (active & 1) && !lifts);
            }
            // 單指收尾尚未結束即重按；多指或延遲抬手時不得另起一根手指。
            setup(s, look);
            k.keys[0] = p.joy_up;
            steps(300);
            if (s != JOY_CLASSIC) {
                k.keys[0] = 0;
                steps(5);
                assert(m.joy_phase == JOY_TAIL && !lifts);
                k.keys[0] = p.joy_right;
                steps(200);
                assert(!lifts && m.touch[0].x > .20f);
            }
            p.sprint_percent = 280;
            k.keys[0] = p.joy_up;
            k.mods = 2;
            k.buttons = 1;
            k.keys[1] = 0x2c;
            steps(450);
            assert(m.touch[0].y < .46f);
            k.keys[0] = 0;
            int dwell = 0;
            for (int i = 0; i < 400 && m.touch[0].down; i++) {
                tick(1);
                if (m.touch[0].down && hypotf((m.touch[0].x - m.joy_cx - m.joy_dx) * p.screen_w,
                                              (m.touch[0].y - m.joy_cy - m.joy_dy) * p.screen_h) < .1f) dwell++;
            }
            assert(lifts == 1 && dwell >= 20);
        }
    }
}

static float hid_dist(int x, int y)
{
    float w = p.rotation & 1 ? p.screen_h : p.screen_w;
    float h = p.rotation & 1 ? p.screen_w : p.screen_h;
    return hypotf((last_x[0] - x) * w, (last_y[0] - y) * h) / 32767.f;
}

static void test_stall(void)
{
    for (int s = JOY_CLASSIC; s <= JOY_DEEP; s++)
    for (int rot = 0; rot < 4; rot++) {
        setup(s, LOOK_RELAY);
        p.rotation = rot;
        k.keys[0] = p.joy_up;
        k.keys[1] = 0x2c;
        k.buttons = 1;
        ready = false;
        steps(100);
        assert(!active);
        ready = true;
        tick(1);
        int x = last_x[0], y = last_y[0];
        tick(1);
        assert(hid_dist(x, y) <= 2.6f);                 // USB 座標量化誤差小於 0.1 px
        steps(400);
        assert(m.touch[0].y < .66f);
        x = last_x[0]; y = last_y[0];
        k.keys[0] = p.joy_down;
        reject = true;
        steps(100);
        reject = false;
        tick(1);
        assert(hid_dist(x, y) <= 10.1f);               // 持續忙碌時最多累積 4 ms
        steps(400);
        assert(m.touch[0].y > .78f && !lifts && (active & 1));
    }
}

static void test_style_changes(void)
{
    for (int first = JOY_CLASSIC; first <= JOY_DEEP; first++)
    for (int next = JOY_CLASSIC; next <= JOY_DEEP; next++) {
        setup(first, LOOK_RELAY);
        k.keys[0] = p.joy_up;
        steps(400);
        assert(m.touch[0].y < .66f);
        joy_tune_t tune = joy_preset_tune(next);
        tune.hold_ms = 160;
        mapper_set_joy(&m, next, tune);
        steps(400);
        assert((active & 1) && !lifts && m.touch[0].y < .66f);
        k.keys[0] = 0;
        steps(80);
        assert(m.joy_phase == JOY_HOLD && !lifts);
        tune.curve_algo = CURVE_SPIRAL;
        mapper_set_joy(&m, first, tune);
        steps(80);
        assert((active & 1) && !lifts);
        tick(1);
        assert(!active && lifts == 1);
    }
}

static uint32_t rng = 12345678;
static unsigned roll(unsigned n) { rng = rng * 1664525u + 1013904223u; return (rng >> 8) % n; }

static void stress(void)
{
    unsigned total = 0;
    for (int s = JOY_CLASSIC; s <= JOY_DEEP; s++)
    for (int a = CURVE_SPRING; a <= CURVE_MIX; a++)
    for (int l = LOOK_SINGLE; l <= LOOK_STEADY; l++)
    for (int edge = 0; edge < 3; edge++) {
        setup(s, l);
        m.cursor_enabled = true;
        m.offset_seed = rng;
        m.joy_tune.curve_algo = a;
        m.joy_tune.hold_ms = 180;
        m.joy_tune.sprint_jitter = 30;
        m.joy_tune.arc_pct = m.joy_tune.roam_pct = m.joy_tune.speed_var = 100;
        m.joy_tune.speed_pct = roll(2) ? 100 : 10;
        p.rotation = roll(4);
        p.touch_ms = (uint8_t[]){0, 2, 4, 8, 20}[roll(5)];
        p.sprint_percent = 280;
        p.sprint_toggle = roll(2);
        if (edge == 1) { p.joy_x = F(.002); p.joy_y = F(.999); p.joy_r = F(.35); }
        if (edge == 2) { p.joy_x = F(.455); p.joy_y = F(.003); p.screen_w = 1080; p.screen_h = 2400; }
        p.nodes[0].flags = NF_HOLD_FIRST | NF_REPEAT;
        p.nodes[0].hold_ms = 20;
        p.nodes[0].repeat_ms = 60;
        p.nodes[1].flags = NF_TAP_RELEASE;
        p.nodes[p.node_count++] = (profile_node_t){.type = NODE_HOLD, .code = CODE_WHEEL_UP, .x = F(.5), .y = F(.4)};
        p.nodes[p.node_count++] = (profile_node_t){.type = NODE_SWIPE, .code = 0x14, .x = F(.7), .y = F(.7), .x2 = F(.6), .y2 = F(.6)};
        p.nodes[p.node_count++] = (profile_node_t){.type = NODE_BAG, .code = 0x15, .x = F(.4), .y = F(.5)};
        k.keys[0] = p.joy_up;
        steps(40);
        for (int i = 0; i < 2400; i++, total++) {
            if (i % 41 == 0) {
                k.keys[0] = (uint8_t[]){p.joy_up, p.joy_down, p.joy_left, p.joy_right}[roll(4)];
                k.keys[1] = (uint8_t[]){p.joy_right, p.joy_left, p.joy_down, 0}[roll(4)];
                k.mods = roll(2) ? 2 : 0;
                k.buttons = roll(2);
                k.keys[2] = roll(2) ? 0x2c : 0;
                k.keys[3] = roll(2) ? 0x14 : 0;
                k.keys[4] = roll(6) ? 0 : 0x15;
                k.keys[5] = roll(12) ? 0 : p.toggle_code;
                k.wheel++;
            }
            if (i % 41 == 33 && !m.cursor_active) k.keys[0] = k.keys[1] = 0;
            k.x += (int)roll(67) - 33;
            k.y += (int)roll(19) - 9;
            ready = roll(10) != 0;
            reject = roll(17) == 0;
            tick(roll(50) ? 1 : roll(9));
            if (k.keys[0]) assert(m.touch[0].down);
            if (!m.cursor_active && !k.keys[5]) assert(m.touch[0].down);
        }
        reject = false;
        ready = true;
        mapper_release(&m);
        assert(m.android_touch && !m.joy_quiet && !m.touch[0].down && m.joy_phase == JOY_TRACK);
        assert(usb_send_touch(m.touch, ++now, p.touch_ms) && !active);
        m.has_base = false;                       // 與 map_task 失去輸入連線時相同，重取累計位移基準
        memset(&k, 0, sizeof k);
        steps(10);
        assert(!active);
    }
    printf("Android 觸控通過，%u 幀壓測，三指以上 1 ms 最大輪盤位移 %.2f px\n", total, peak);
}

int main(void)
{
    test_busy();
    test_look_start();
    test_look_relay();
    test_slow_relay();
    test_modes();
    test_style_changes();
    test_stall();
    stress();
    return 0;
}
