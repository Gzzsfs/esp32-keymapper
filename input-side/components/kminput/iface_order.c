#include "iface_order.h"

int iface_rank(const iface_info_t *w, int n, int i, const iface_info_t *o, int m)
{
    if (w[i].boot) return w[i].first ? 0 : 2;
    bool boot = false, kbd = false, mouse = false;
    for (int k = 0; k < n; k++) boot |= w[k].used && w[k].boot && w[k].addr == w[i].addr;
    for (int k = 0; k < m; k++) if (o[k].used) {
        boot |= o[k].boot && o[k].addr == w[i].addr;
        kbd |= o[k].real_kbd;
        mouse |= o[k].real_mouse;
    }
    if (!boot) return 1;
    return kbd && mouse ? -1 : 3;
}

void iface_have(const iface_info_t *w, const iface_info_t *o, int m, bool *kbd, bool *mouse)
{
    bool any = false, rk = false, rm = false;
    *kbd = *mouse = false;
    for (int k = 0; k < m; k++) if (o[k].used) {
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
    bool kbd = false, mouse = false;
    for (int k = 0; k < m; k++) if (o[k].used) { kbd |= o[k].real_kbd; mouse |= o[k].real_mouse; }
    const bool need_mouse = !mouse && (w->mouse || !w->boot), need_kbd = !kbd && (w->kbd || !w->boot);
    for (int k = 0; k < m; k++) {
        if (!o[k].used || o[k].seen) continue;
        if (rank < 2) {
            if (!o[k].real_kbd && !o[k].real_mouse) return k;
            continue;
        }
        if (o[k].addr != w->addr) continue;
        for (int j = 0; j < m; j++) {
            if (!o[j].used || !o[j].seen || o[j].addr == w->addr) continue;
            if ((need_mouse && o[k].kbd && !o[k].mouse && o[j].kbd) || (need_kbd && o[k].mouse && !o[k].kbd && o[j].mouse)) return k;
        }
    }
    return -1;
}
