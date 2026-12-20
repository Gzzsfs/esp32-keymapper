#include "iface_order.h"
#include "s3_hub.h"

int iface_rank(const iface_info_t *w, int n, int i, const iface_info_t *o, int m)
{
    bool opened_boot = false, kbd = false, mouse = false, same_kbd = false, same_mouse = false;
    // 首個 Boot 可能只是廠商介面。略過後改由下一個候選接手，否則剩下兩個以上
    // 會互相視為附帶介面，在通道已用到 6/8 時永遠輪不到真正的鍵鼠。
    int primary = -1;
    for (int k = 0; k < n; k++) {
        if (!w[k].used || !w[k].boot || w[k].addr != w[i].addr) continue;
        if (primary < 0 || w[k].first) primary = k;
        if (w[k].first) break;  // 拔插後較早報到的介面不一定在較前面的空格
    }
    for (int k = 0; k < m; k++) if (o[k].used) {
        kbd |= o[k].real_kbd;
        mouse |= o[k].real_mouse;
        if (o[k].addr != w[i].addr) continue;
        opened_boot |= o[k].boot;
        same_kbd |= o[k].kbd;
        same_mouse |= o[k].mouse;
    }
    if (w[i].boot) {
        // 同一設備已有打開的鍵盤（或鼠標）時，不再重複開第二個同類 Boot 介面（防附帶介面佔通道或搶切協議）
        if ((w[i].kbd && same_kbd) || (w[i].mouse && same_mouse)) return -1;
        return !opened_boot && primary == i ? 0 : 2;
    }
    if (primary < 0 && !opened_boot && !same_kbd && !same_mouse) return 1;
    return kbd && mouse ? -1 : 3;
}

int iface_spare(const iface_info_t *o, int m, unsigned used, bool pressure)
{
    if (!pressure || used <= S3_USB_CHANNELS - 2) return -1;
    for (int k = 0; k < m; k++)
        if (o[k].used && !o[k].seen && !o[k].real_kbd && !o[k].real_mouse) return k;
    return -1;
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
