#include "hid_iface.h"
#include <string.h>

#define KEY_ROLLOVER 0x01

static const mouse_layout_t BOOT_MOUSE = {.buttons = {0, 3}, .x = {8, 8}, .y = {16, 8}};

static void clear_mouse(hid_iface_t *f)
{
    f->layout = (mouse_layout_t){0};
    memset(f->extra, 0, sizeof f->extra);
    f->extras = 0;
}

static bool parse_mouse(hid_iface_t *f, const uint8_t *desc, size_t len)
{
    mouse_layout_t all[HID_MICE] = {0};
    const int n = mouse_parse_all(desc, len, all, HID_MICE);
    clear_mouse(f);
    if (!n) return false;
    f->layout = all[0];
    for (int k = 1; k < n && f->layout.report_id; k++)          // 不帶 ID 的報告只可能有一種
        if (all[k].report_id) f->extra[f->extras++] = all[k];
    return true;
}

#ifdef KM_P4_HUB
static bool mouse_id(const hid_iface_t *f, uint8_t id)
{
    if (id == f->layout.report_id) return true;
    for (int k = 0; k < f->extras; k++) if (id == f->extra[k].report_id) return true;
    return false;
}
#endif

// 描述符裡有沒有提到鍵盤按鍵頁（Usage Page 0x07）
static bool has_key_page(const uint8_t *d, size_t len)
{
    for (size_t i = 0; i < len;) {
        if (d[i] == 0xFE) { if (i + 1 >= len) break; i += 3 + d[i + 1]; continue; }       // 長項目
        const size_t n = (d[i] & 3) == 3 ? 4 : d[i] & 3;
        if (i + n >= len) break;
        if ((d[i] & 0xFC) == 0x04 && n && d[i + 1] == 0x07 && (n < 2 || !d[i + 2])) return true;
        i += 1 + n;
    }
    return false;
}

bool hid_iface_boot_keyboard(hid_iface_t *f, const uint8_t *desc, size_t len)
{
    *f = (hid_iface_t){0};
    if (!desc || !len) {                                    // 讀不到描述符時，退回標準 8 byte Boot 鍵盤
        f->kbd = f->fixed = true;
        return true;
    }
    f->parsed = kbd_parse_descriptor(desc, len, &f->keymap);
    if (!f->parsed) {
        // 標稱 Boot 鍵盤但描述符裡完全沒有鍵盤按鍵（常見於雙介面鍵盤的多媒體／燈效／廠商附帶介面）：
        // 若其實是鼠標就照鼠標讀，否則不當成鍵盤，避免把 Report ID (0x01) 誤讀成左 Ctrl 常按
        f->keymap = (kbd_layout_t){0};
        f->mouse = parse_mouse(f, desc, len);
        // 明明有鍵盤按鍵、只是排法看不懂：切 Boot 照標準 8 byte 讀，不然整把鍵盤沒反應
        if (!f->mouse && has_key_page(desc, len)) return f->kbd = f->fixed = true;
        return false;
    }
    f->kbd = true;
    // 帶 Report ID：照描述符讀，不切 Boot（見 hid_iface.h 的 2、3）；同一個介面有鼠標也一起用
    if (f->keymap.has_id) {
        f->mouse = parse_mouse(f, desc, len) && f->layout.report_id;
        if (!f->mouse) clear_mouse(f);
        return false;
    }
    // 一般鍵盤：Boot 和報告格式一樣，切 Boot 最保險
    f->fixed = true;
    return true;
}

bool hid_iface_boot_mouse(hid_iface_t *f, const uint8_t *desc, size_t len)
{
    *f = (hid_iface_t){.mouse = true};
    if (desc && parse_mouse(f, desc, len)) return false;
    f->guess = true;
    f->layout = BOOT_MOUSE;                                // 看不懂描述符，改用 Boot 格式（側鍵不可用）
    return true;
}

#ifdef KM_P4_HUB
void hid_iface_hub_mouse_keys(hid_iface_t *f, const uint8_t *desc, size_t len)
{
    if (!f->mouse || f->kbd || !f->layout.report_id || !desc) return;
    f->parsed = false;
    if (!kbd_parse_descriptor(desc, len, &f->keymap) || !f->keymap.has_id) return;
    for (unsigned i = 0; i < f->keymap.n; i++) {
        const uint8_t id = f->keymap.f[i].id;
        if (!id || mouse_id(f, id)) return;
    }
    f->parsed = true;  // kbd 仍為 false，不能擋住同一接收器的獨立鍵盤
}

// 鍵盤報告可能分成修飾鍵、按鍵兩個 ID。一次只檢查本 ID，短包不能鬆開原先按住的鍵。
static bool complete_keys(const kbd_layout_t *m, const uint8_t *d, size_t len)
{
    if (len < 2) return false;
    bool found = false;
    for (unsigned i = 0; i < m->n; i++) {
        const kbd_field_t *p = &m->f[i];
        if (p->id != d[0]) continue;
        const unsigned bits = p->bit + p->count * (p->array ? 8u * p->array : 1u);
        if ((bits + 7) / 8 > len - 1) return false;
        found = true;
    }
    return found;
}

#endif
bool hid_iface_other(hid_iface_t *f, const uint8_t *desc, size_t len, bool have_kbd, bool have_mouse)
{
    *f = (hid_iface_t){0};
    if (!desc) return false;
    f->kbd = !have_kbd && kbd_parse_descriptor(desc, len, &f->keymap);
    f->parsed = f->kbd;
    f->mouse = !have_mouse && parse_mouse(f, desc, len);
    if (!f->kbd) f->keymap = (kbd_layout_t){0};
    return f->kbd || f->mouse;
}

bool hid_iface_input(hid_iface_t *f, const uint8_t *d, size_t len, hid_state_t *s)
{
    if (f->kbd) {
        if (f->fixed && len == 8) {
            s->mods = d[0];
            if (d[2] != KEY_ROLLOVER) memcpy(s->keys, &d[2], 6);       // 按太多鍵時保留上一次狀態
        } else if (f->parsed) {
            kbd_decode(&f->keymap, d, len, &s->mods, s->keys);
        }
    }
#ifdef KM_P4_HUB
    if (!f->kbd && f->parsed && len && !mouse_id(f, d[0])) {
        if (complete_keys(&f->keymap, d, len)) kbd_decode(&f->keymap, d, len, &s->mods, s->keys);
        return false;
    }
#endif
    mouse_report_t r;
    if (!f->mouse) return false;
    if (f->guess) {
        // 首 byte 可能是 Report ID：1、2、3 會變成左鍵、右鍵、兩鍵一直按著（自動開火）。
        // ID 不會是 0，所以先等一份首 byte 為 0（沒按鍵）的報告，之後只收同樣長度的
        if (!f->guess_len && len >= 3 && len <= 64 && !d[0]) f->guess_len = (uint8_t)len;
        if (!f->guess_len || len != f->guess_len) return false;
    }
    const mouse_layout_t *m = mouse_decode(&f->layout, d, len, &r) ? &f->layout : NULL;
    for (int k = 0; k < f->extras && !m; k++) if (mouse_decode(&f->extra[k], d, len, &r)) m = &f->extra[k];
    if (!m) return false;
    // 有好幾種報告時，沒有按鍵欄位的那種只帶位移，不能把另一種報告按住的鍵放開
    if (m->buttons.size || !f->extras) s->buttons = r.buttons;
    s->dx += r.dx;
    s->dy += r.dy;
    s->wheel += r.wheel;
    return true;
}
