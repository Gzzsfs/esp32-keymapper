#include "iface_order.h"

bool iface_second_kbd(const iface_info_t *o, int m, uint8_t addr)
{
    int n = 0;
    bool quiet = false;
    for (int k = 0; k < m; k++) if (o[k].used && o[k].addr == addr && o[k].kbd) {
        n++;
        quiet = o[k].real_kbd && !o[k].typed;
    }
    return n == 1 && quiet;
}

// o[k] 是同一把鍵盤後來加開的那個鍵盤介面。要讓位時排在假鼠標後面，但在主介面前面
static bool extra_kbd(const iface_info_t *o, int m, int k)
{
    if (!o[k].kbd || o[k].real_kbd) return false;
    for (int j = 0; j < m; j++) if (j != k && o[j].used && o[j].addr == o[k].addr && o[j].real_kbd) return true;
    return false;
}

static bool other_mouse(const iface_info_t *o, int m, uint8_t addr)
{
    for (int k = 0; k < m; k++) if (o[k].used && o[k].addr != addr && o[k].real_mouse) return true;
    return false;
}

int iface_rank(const iface_info_t *w, int n, int i, const iface_info_t *o, int m)
{
    bool boot = false, kbd = false, mouse = false, same_kbd = false, same_mouse = false;
    for (int k = 0; k < n; k++) if (k != i) boot |= w[k].used && w[k].boot && w[k].addr == w[i].addr;
    for (int k = 0; k < m; k++) if (o[k].used) {
#ifdef KM_P4_HUB
        // 另一口可能只宣告這一類，完全不送資料。不可用它擋住本機的非 Boot 介面。
        if (o[k].addr != w[i].addr) continue;
#endif
        boot |= o[k].boot && o[k].addr == w[i].addr;
        kbd |= o[k].real_kbd;
        mouse |= o[k].real_mouse;
        if (o[k].addr == w[i].addr) { same_kbd |= o[k].kbd; same_mouse |= o[k].mouse; }
    }
    if (w[i].boot) {
        // 同一設備已有打開的鍵盤（或鼠標）時，不再重複開第二個同類 Boot 介面（防附帶介面佔通道或搶切協議）
        if ((w[i].kbd && same_kbd) || (w[i].mouse && same_mouse))
            return w[i].kbd && iface_second_kbd(o, m, w[i].addr) ? IFACE_SECOND_KBD : -1;
        return w[i].first || !boot ? 0 : 2;
    }
    if (!boot) return 1;
    if (same_kbd && (same_mouse || other_mouse(o, m, w[i].addr)) && iface_second_kbd(o, m, w[i].addr)) return IFACE_SECOND_KBD;
    return kbd && mouse ? -1 : 3;
}

void iface_have(const iface_info_t *w, const iface_info_t *o, int m, bool *kbd, bool *mouse)
{
    bool any = false, rk = false, rm = false;
    *kbd = *mouse = false;
    for (int k = 0; k < m; k++) if (o[k].used) {
#ifdef KM_P4_HUB
        // 另一口可能只宣告這一類，完全不送資料。不可用它擋住本機的非 Boot 介面。
        if (o[k].addr != w->addr) continue;
#endif
        rk |= o[k].real_kbd;
        rm |= o[k].real_mouse;
        if (o[k].addr != w->addr) continue;
        any = true;
        *kbd |= o[k].kbd;
        *mouse |= o[k].mouse;
    }
    if (any) { *kbd |= rk; *mouse |= rm; }       // 這個設備已經有一個能用了，其他設備有的就不用再佔通道；一個都還沒有的一定要看
}

int iface_victim(const iface_info_t *w, int rank, const iface_info_t *o, int m)
{
    if (rank == IFACE_SECOND_KBD) return -1;               // 只是多一重保險，不為它關掉別的
    bool kbd = false, mouse = false;
    for (int k = 0; k < m; k++) if (o[k].used) { kbd |= o[k].real_kbd; mouse |= o[k].real_mouse; }
    const bool need_mouse = !mouse && (w->mouse || !w->boot), need_kbd = !kbd && (w->kbd || !w->boot);
    bool own_kbd = false;
    for (int k = 0; k < m; k++) own_kbd |= o[k].used && o[k].addr == w->addr && o[k].kbd;
    for (int pass = 0; pass < 2; pass++) for (int k = 0; k < m; k++) {
        if (!o[k].used || o[k].seen) continue;
        const bool extra = extra_kbd(o, m, k);
        if (rank < 2) {
            if (extra == (pass == 1) && !o[k].real_kbd && !o[k].real_mouse) return k;
            continue;
        }
        if (extra != (pass == 0)) continue;                // 補鼠標時先關加開的鍵盤，再考慮主鍵盤
        // 還缺鼠標（或 w 是另一個設備的第一個鍵盤）時，加開的鍵盤先讓
        if (extra && (need_mouse || need_kbd) && (o[k].addr != w->addr || !w->boot)) return k;
        if (extra && o[k].addr != w->addr && w->boot && w->kbd && !own_kbd) return k;
        if (o[k].addr != w->addr) continue;
        for (int j = 0; j < m; j++) {
            if (!o[j].used || !o[j].seen || o[j].addr == w->addr) continue;
            if ((need_mouse && o[k].kbd && !o[k].mouse && o[j].kbd) || (need_kbd && o[k].mouse && !o[k].kbd && o[j].mouse)) return k;
        }
    }
    return -1;
}
