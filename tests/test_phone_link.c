// 手機連線看門狗（touch-side/main/phone_link.h）
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "phone_link.h"

static phone_link_t p;
static uint32_t now;
static int cuts, joins;
static void run(uint32_t ms, bool linked, bool asleep, bool waiting, bool flow)
{
    static uint32_t sent;
    for (uint32_t i = 0; i < ms; i++, now++) {
        if (flow) sent++;
        phone_act_t a = phone_link_step(&p, now, linked, asleep, waiting, sent);
        cuts += a == PHONE_CUT;
        joins += a == PHONE_JOIN;
    }
}
static void reset(uint32_t at) { memset(&p, 0, sizeof p); now = at; cuts = joins = 0; }

int main(void)
{
    for (int k = 0; k < 2; k++) {
        const uint32_t t0 = k ? 0xFFFFF000u : 1000;                 // 第二輪跨過毫秒計數歸零
        reset(t0); run(14000, false, false, false, false); assert(!cuts);          // 15 秒內不動：留時間點「允許」
        run(1500, false, false, false, false); assert(cuts == 1 && joins == 1);
        run(29000, false, false, false, false); assert(cuts == 1);
        run(2000, false, false, false, false); assert(cuts == 2);
        run(600000, false, false, false, false); assert(cuts >= 11 && cuts <= 12 && cuts - joins <= 1);   // 之後約一分鐘一次
        run(400, false, false, false, false);
        int c = cuts;
        run(600000, true, false, false, false); assert(cuts == c);                // 連上、沒按鍵：永遠不斷
        run(600000, true, false, true, true); assert(cuts == c);                  // 一直忙但手機有在收：不斷
        run(600000, true, true, true, false); assert(cuts == c);                  // 手機睡著：不斷

        reset(t0); run(1000, true, false, false, true);
        run(2900, true, false, true, false); assert(!cuts);                       // 短暫卡住不動
        run(5, true, false, false, false); run(2900, true, false, true, false); assert(!cuts);
        run(200, true, false, true, false); assert(cuts == 1);                    // 滿 3 秒才重接
        run(3000, false, false, false, false); run(100, true, false, true, true); // 重接後恢復
        run(600000, true, false, false, false); assert(cuts == 1 && joins == 1);
        run(600000, true, false, true, false); assert(cuts == 4);                 // 沒救：再試 3 次就停
        run(10, true, false, true, true); run(3100, true, false, true, false); assert(cuts == 5);   // 收到過一筆後重新計算

        reset(t0); run(14999, false, false, false, false); run(5, true, false, false, false);
        run(14000, false, false, false, false); assert(!cuts);                    // 拔掉後重新算 15 秒
    }
    puts("手機連線看門狗測試通過");
    return 0;
}
