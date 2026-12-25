#include "ota.h"
#include <stdio.h>
#include <stdlib.h>
#include "esp_app_desc.h"
#include "esp_app_format.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "ota_image.h"
#include "web.h"

#ifndef CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE
#error "sdkconfig 是舊的，沒有打開失敗退回。刪掉 sdkconfig 重新產生（以 sdkconfig.defaults 為準）"
#endif

#define CHUNK      4096
#define CONFIRM_MS 10000                    // 網頁打開後再撐 10 秒才算成功
#define DRAIN_MAX  (4 << 20)
#define TIMEOUTS   6                        // 每次逾時 5 秒，手機 30 秒沒送東西就放棄

static const char *TAG = "ota";

static bool confirmed;

bool ota_pending(void)
{
    static int8_t pending = -1;
    if (pending < 0) {
        esp_ota_img_states_t st;
        const esp_partition_t *p = esp_ota_get_running_partition();
        // 啟動程式會把 NEW 改成 PENDING_VERIFY 才開機；還看到 NEW 也當成沒確認，多確認一次沒有壞處
        pending = p && esp_ota_get_state_partition(p, &st) == ESP_OK && (st == ESP_OTA_IMG_PENDING_VERIFY || st == ESP_OTA_IMG_NEW);
    }
    return pending;
}

void ota_confirm(bool web_up, bool failed)
{
    static int64_t since;
    if (confirmed || !ota_pending()) return;
    if (failed) {
        ESP_LOGE(TAG, "新固件的網頁打不開，退回舊版");
        esp_ota_mark_app_invalid_rollback_and_reboot();     // 成功就不會返回
        esp_restart();                                      // 記錄裡找不到舊版：沒確認就重啟，啟動程式會自己退回另一區
    }
    if (!web_up && !since) return;                          // 開過一次就算，中途按 BOOT 關掉繼續計時
    if (!since) since = esp_timer_get_time();
    if (esp_timer_get_time() - since < CONFIRM_MS * 1000LL) return;
    ota_accept();
}

void ota_accept(void)
{
    if (confirmed || !ota_pending()) return;
    esp_err_t err = esp_ota_mark_app_valid_cancel_rollback();
    confirmed = err == ESP_OK;
    if (confirmed) ESP_LOGI(TAG, "新固件確認可用（" OTA_MARK "），%s", ota_slot());      // 會確認自己的固件才帶這個記號
    else ESP_LOGE(TAG, "確認失敗：%s", esp_err_to_name(err));
}

const char *ota_slot(void)
{
    const esp_partition_t *p = esp_ota_get_running_partition();
    return p ? p->label : "";
}

uint32_t ota_slot_size(void)
{
    // 舊分區只有 factory，沒有第二份可寫
    const esp_partition_t *p = esp_ota_get_next_update_partition(NULL);
    return p && p != esp_ota_get_running_partition() ? p->size : 0;
}

static esp_err_t reply(httpd_req_t *r, const char *err, bool close)
{
    char out[48];
    snprintf(out, sizeof out, "{\"ok\":%d,\"e\":\"%s\"}", !err, err ? err : "");
    if (err) ESP_LOGE(TAG, "更新沒有完成：%s", err);
    httpd_resp_set_type(r, "application/json");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    if (close) httpd_resp_set_hdr(r, "Connection", "close");
    esp_err_t e = httpd_resp_sendstr(r, out);
    return close ? ESP_FAIL : e;                            // 沒收完的內容不能當成下一個請求，關掉這條連線
}

static int receive(httpd_req_t *r, uint8_t *buf, size_t want)
{
    size_t got = 0;
    for (int timeouts = 0; got < want;) {
        int n = httpd_req_recv(r, (char *)buf + got, want - got);
        if (n == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < TIMEOUTS) continue;
        if (n <= 0) return -1;
        timeouts = 0;
        got += n;
        web_keep_alive();                                   // 慢慢傳也不要被「5 分鐘沒人用」關掉熱點
    }
    return got;
}

// left：還沒收的 byte 數
static const char *update(httpd_req_t *r, uint8_t *buf, size_t *left)
{
    static const char *const why[] = {[OTA_NOT_APP] = "file", [OTA_CHIP] = "board", [OTA_BOARD] = "board"};
    const uint32_t room = ota_slot_size();
    if (!room) return "table";
    if (ota_pending() && !confirmed) return "wait";         // 這時寫進去會蓋掉還可能要退回的舊版
    if (r->content_len < CHUNK) return "file";
    if (r->content_len > room) return "size";

    int n = receive(r, buf, CHUNK);
    if (n < 0) return "net";
    *left -= n;
    ota_check_t c = ota_check_head(buf, CONFIG_IDF_FIRMWARE_CHIP_ID, esp_app_get_description()->project_name);
    if (c != OTA_OK) return why[c];

    const esp_partition_t *to = esp_ota_get_next_update_partition(NULL);
    esp_ota_handle_t h;
    // 邊寫邊擦：一次擦完整區要十幾秒，手機會以為斷線
    esp_err_t err = esp_ota_begin(to, OTA_WITH_SEQUENTIAL_WRITES, &h);
    if (err == ESP_ERR_OTA_ROLLBACK_INVALID_STATE) return "wait";
    if (err != ESP_OK) return "flash";
    ESP_LOGI(TAG, "寫入 %s，%u byte", to->label, (unsigned)r->content_len);

    ota_scan_t mark = {0};
    ota_walk_t walk;
    ota_walk_start(&walk, buf, r->content_len);
    while (true) {
        ota_scan(&mark, buf, n);
        ota_walk(&walk, buf, n);
        if (walk.bad) { esp_ota_abort(h); return "bad"; }
        if (esp_ota_write(h, buf, n) != ESP_OK) { esp_ota_abort(h); return "flash"; }
        if (!*left) break;
        n = receive(r, buf, *left < CHUNK ? *left : CHUNK);
        if (n < 0) { esp_ota_abort(h); return "net"; }
        *left -= n;
    }
    if (!ota_walk_ok(&walk)) { esp_ota_abort(h); return "bad"; }
    if (!mark.found) { esp_ota_abort(h); return "old"; }
    if (esp_ota_end(h) != ESP_OK) return "bad";             // 這裡會核對整份的 SHA-256
    if (esp_ota_set_boot_partition(to) != ESP_OK) return "flash";
    return NULL;
}

esp_err_t ota_post(httpd_req_t *r)
{
    // 別的網站也能叫手機的瀏覽器送 POST 到 192.168.4.1；帶自訂標頭的跨站請求會先被瀏覽器擋下
    if (!httpd_req_get_hdr_value_len(r, "X-CHY-OTA")) return reply(r, "from", true);
    uint8_t *buf = malloc(CHUNK);
    if (!buf) return reply(r, "flash", true);
    size_t left = r->content_len;
    const char *err = update(r, buf, &left);
    // 提早拒絕時先把剩下的收完丟掉再回覆，否則瀏覽器還在送就被斷線，只看得到「斷線」看不到原因
    const bool drain = left <= DRAIN_MAX && !(err && !strcmp(err, "net"));
    while (drain && left) {
        int n = receive(r, buf, left < CHUNK ? left : CHUNK);
        if (n < 0) break;
        left -= n;
    }
    free(buf);
    esp_err_t e = reply(r, err, left > 0);
    if (!err) web_reboot();                                 // 回覆送出後重開，網頁會自動連回來
    return e;
}
