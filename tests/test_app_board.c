// APP 讀寫板子設定（applink.c 的 handle，由 run.sh 抽出來編譯）：USB 識別六個開關、熱點密碼。
// 只存有變的開關；沒變、格式錯、存檔失敗都不能重新開機；沒有熱點的 P4 要拒絕改密碼
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "applink.h"
#include "hand.h"
#include "profile.h"
#include "usbid.h"
#include "usb_pairs.h"
#include "version.h"
#include "web.h"
typedef uint32_t TickType_t;
static TickType_t xTaskGetTickCount(void) { return 0; }
static TickType_t edit_heard;
static bool edit_on;

static unsigned mask, saves, restarts, broken = ID_COUNT;
static uint8_t cmd_out, out[PROFILE_MAX_LEN];
static uint16_t out_len;
static char pass[64];
static void send_frame(uint8_t cmd, const uint8_t *d, uint16_t n) { cmd_out = cmd; out_len = n; memcpy(out, d, n); }
unsigned app_usb_options(void) { return mask; }
bool app_set_usb_option(unsigned i, bool on)
{
    assert(i < ID_COUNT);
    if (i == broken) return false;
    saves++;
    mask = on ? mask | ID_BIT(i) : mask & ~ID_BIT(i);
    return true;
}
void app_request_restart(void) { restarts++; }
#ifndef KM_SINGLE
const char *web_ssid(void) { return "CHY-12AB"; }
bool web_set_pass(const uint8_t *s, uint16_t n) { if (n < 8 || n > 63) return false; memcpy(pass, s, n); pass[n] = 0; return true; }
#endif
uint8_t app_on_set_profile(uint8_t s, const uint8_t *d, uint16_t n) { (void)s; (void)d; (void)n; return 0; }
uint16_t app_on_get_profile(uint8_t *o, uint16_t n) { (void)o; (void)n; return 0; }
uint8_t app_on_set_hand(uint8_t s, const uint8_t *d, uint16_t n) { (void)s; (void)d; (void)n; return 0; }
void app_hand_info(uint8_t o[5]) { memset(o, 0, 5); }
void app_on_edit(uint8_t s, bool on) { (void)s; (void)on; }
void app_profile_rev(uint8_t o[2]) { o[0] = o[1] = 0; }
void app_joy_rev(uint8_t o[2]) { o[0] = o[1] = 0; }
uint8_t app_on_flags(void) { return 0; }
uint8_t app_on_diag(void) { return 5; }
void app_cursor_enable(bool on) { (void)on; }
void app_cursor_rate(uint8_t f) { (void)f; }
void app_on_rotation(uint8_t r) { (void)r; }
void app_on_panel(const uint8_t *d, uint16_t n) { (void)d; (void)n; }
void app_on_probe(const uint8_t *d, uint16_t n) { (void)d; (void)n; }
uint8_t app_set_joy_cfg(uint8_t s, uint8_t st, const uint16_t c[8]) { (void)s; (void)st; (void)c; return 1; }
void app_get_joy_cfg(uint8_t *st, uint16_t c[8]) { *st = 0; memset(c, 0, 16); }
#include "handle.inc"

int main(void)
{
    const uint8_t all = ID_BIT(ID_COUNT) - 1;
    mask = all;
    handle(APP_PING, NULL, 0);
    assert(cmd_out == 0x84 && out_len == 12 && out[8] == 5 && out[11] == 3);
    handle(APP_GET_BOARD, NULL, 0);
    assert(cmd_out == 0x94 && out[0] == all && out[1] == 6 && out[2] == USB_PAIR_COUNT);
#ifdef KM_SINGLE
    assert(out_len == 3);
#else
    assert(out_len == 11 && !memcmp(out + 3, "CHY-12AB", 8));
#endif
    handle(APP_SET_USB_ID, &all, 1);
    assert(cmd_out == 0x95 && out_len == 1 && out[0] == 1 && !saves && !restarts);          // 沒變
    uint8_t v = all & ~ID_BIT(ID_SERIAL) & ~ID_BIT(ID_PAIR);
    handle(APP_SET_USB_ID, &v, 1);
    assert(out[0] == 1 && mask == v && saves == 2 && restarts == 1);
    handle(APP_SET_USB_ID, &all, 1);
    assert(out[0] == 1 && mask == all && saves == 4 && restarts == 2);
    const uint8_t bad[] = {0x40, 0};
    handle(APP_SET_USB_ID, bad, 1); assert(out[0] == 0);
    handle(APP_SET_USB_ID, bad + 1, 0); assert(out[0] == 0);
    handle(APP_SET_USB_ID, bad, 2); assert(out[0] == 0);
    assert(mask == all && saves == 4 && restarts == 2);
    broken = ID_MAKER; v = 0;
    handle(APP_SET_USB_ID, &v, 1); assert(out[0] == 0 && restarts == 2);
    handle(APP_SET_WIFI, (const uint8_t *)"abcd1234", 8);
    assert(cmd_out == 0x96 && out_len == 1);
#ifdef KM_SINGLE
    assert(out[0] == 0 && !pass[0]);
#else
    assert(out[0] == 1 && !strcmp(pass, "abcd1234"));
    handle(APP_SET_WIFI, (const uint8_t *)"short", 5); assert(out[0] == 0 && !strcmp(pass, "abcd1234"));
#endif
    puts("APP board settings: USB id mask, restart rule, Wi-Fi password OK");
    return 0;
}
