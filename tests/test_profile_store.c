// 鍵位在 NVS 分兩筆存（main.c 的 save_view、load_view，由 run.sh 抽出來編譯）：重開後完整還原；
// 退回舊固件時只看 profile 那筆；舊固件改過再升上來，舊的編輯資料不能套到新鍵位
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "profile.h"
typedef int nvs_handle_t, esp_err_t;
enum { ESP_OK, ESP_FAIL, ESP_ERR_NVS_NOT_FOUND };
static uint8_t view[4096];
static size_t view_len;                                 // 0 = 沒有這筆
static esp_err_t nvs_erase_key(nvs_handle_t h, const char *k) { (void)h; assert(!strcmp(k, "view")); if (!view_len) return ESP_ERR_NVS_NOT_FOUND; view_len = 0; return ESP_OK; }
static esp_err_t nvs_set_blob(nvs_handle_t h, const char *k, const void *d, size_t n) { (void)h; assert(!strcmp(k, "view") && n <= sizeof view); memcpy(view, d, n); view_len = n; return ESP_OK; }
static esp_err_t nvs_get_blob(nvs_handle_t h, const char *k, void *d, size_t *n)
{
    (void)h; assert(!strcmp(k, "view"));
    if (!view_len) return ESP_ERR_NVS_NOT_FOUND;
    if (*n < view_len) return ESP_FAIL;
    memcpy(d, view, *n = view_len);
    return ESP_OK;
}
#include "store.inc"
int main(int c, char **v)
{
    static uint8_t d[4096], b[PROFILE_MAX_LEN];
    FILE *f = fopen(v[c - 1], "rb"); assert(f);
    size_t n = fread(d, 1, sizeof d, f), core = profile_core_len(d, n);
    fclose(f);
    assert(core && core < n);
    assert(save_view(0, d, core, n) == ESP_OK);
    memcpy(b, d, core); assert(load_view(0, b, core) == n && !memcmp(b, d, n));
    memcpy(b, d, core); b[20] ^= 1; assert(load_view(0, b, core) == core);              // 舊固件改過鍵位
    view[4] ^= 1; memcpy(b, d, core); assert(load_view(0, b, core) == core); view[4] ^= 1;   // 內容壞了
    view_len--; memcpy(b, d, core); assert(load_view(0, b, core) == core); view_len++;
    assert(save_view(0, d, core, core) == ESP_OK && !view_len);                          // 舊 APP 寫入：清掉
    assert(save_view(0, d, core, core) == ESP_OK);
    memcpy(b, d, core); assert(load_view(0, b, core) == core);
    // 最多 40 個按鍵也放得下
    static uint8_t m[PROFILE_MAX_LEN];
    memcpy(m, d, PROFILE_HEADER_LEN); m[2] = 3; m[5] = PROFILE_MAX_NODES;
    for (int i = 0; i < PROFILE_MAX_NODES; i++) m[PROFILE_HEADER_LEN + i * PROFILE_NODE_LEN] = NODE_HOLD;
    memcpy(m + PROFILE_CORE_MAX, "KX\1\50", 4);
    assert(profile_core_len(m, sizeof m) == PROFILE_CORE_MAX && save_view(0, m, PROFILE_CORE_MAX, sizeof m) == ESP_OK);
    memcpy(b, m, PROFILE_CORE_MAX); assert(load_view(0, b, PROFILE_CORE_MAX) == sizeof m && !memcmp(b, m, sizeof m));
    puts("鍵位存檔：完整還原、舊固件相容、對不上不套用");
}
