// 更換 VID/PID 時，APP 端要同步改這兩處，並與韌體一起更新，否則 APP 找不到 S3-B：
//   android-app/res/xml/usb_devices.xml                  vendor-id / product-id（十進位）
//   android-app/src/com/diy/keymapper/UsbLink.java       VID / PID 常量
#include "usb.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "esp_mac.h"
#include "tinyusb.h"
#include "class/hid/hid_device.h"

#define USB_VID 0x303A          // Espressif
#define USB_PID 0x4010          // 開發用，等專屬 PID 下來再換

#define RID_TOUCH    1
#define RID_MAXCOUNT 2
#define RID_MOUSE    1          // 介面 1 內的編號，和觸控介面互不相干
#define RID_KEYBOARD 2
#define KEEPALIVE_MS 20

enum { ITF_TOUCH, ITF_MOUSE, ITF_APP, ITF_COUNT };

#define FINGER \
    0x05, 0x0D, 0x09, 0x22, 0xA1, 0x02,            /* Digitizer / Finger / Logical */ \
    0x09, 0x42, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x01, 0x81, 0x02,   /* Tip Switch */ \
    0x95, 0x07, 0x81, 0x03,                                                   /* 填充 */ \
    0x09, 0x51, 0x25, MAPPER_SLOTS - 1, 0x75, 0x08, 0x95, 0x01, 0x81, 0x02,   /* Contact ID */ \
    0x05, 0x01, 0x26, 0xFF, 0x7F, 0x75, 0x10, 0x09, 0x30, 0x81, 0x02, 0x09, 0x31, 0x81, 0x02,   /* X Y */ \
    0xC0

// 與 touch-test 相同，已在手機上實測
static const uint8_t touch_desc[] = {
    0x05, 0x0D, 0x09, 0x04, 0xA1, 0x01, 0x85, RID_TOUCH,
    FINGER, FINGER, FINGER, FINGER, FINGER, FINGER, FINGER, FINGER,
    0x05, 0x0D, 0x09, 0x54, 0x15, 0x00, 0x25, MAPPER_SLOTS, 0x75, 0x08, 0x95, 0x01, 0x81, 0x02,
    0x85, RID_MAXCOUNT, 0x09, 0x55, 0x25, MAPPER_SLOTS, 0x75, 0x08, 0x95, 0x01, 0xB1, 0x02,
    0xC0,
};
_Static_assert(MAPPER_SLOTS == 8, "touch_desc 寫死 8 根手指");

static const uint8_t mouse_desc[] = {
    0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, 0x85, RID_MOUSE, 0x09, 0x01, 0xA1, 0x00,
    0x05, 0x09, 0x19, 0x01, 0x29, 0x05, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x05, 0x81, 0x02,
    0x75, 0x03, 0x95, 0x01, 0x81, 0x03,
    0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x16, 0x01, 0x80, 0x26, 0xFF, 0x7F, 0x75, 0x10, 0x95, 0x02, 0x81, 0x06,
    0x09, 0x38, 0x15, 0x81, 0x25, 0x7F, 0x75, 0x08, 0x95, 0x01, 0x81, 0x06,
    0xC0, 0xC0,
    0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x85, RID_KEYBOARD,
    0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02,   /* 修飾鍵 */
    0x75, 0x08, 0x95, 0x01, 0x81, 0x03,                                                               /* 保留 */
    0x19, 0x00, 0x2A, 0xFF, 0x00, 0x15, 0x00, 0x26, 0xFF, 0x00, 0x75, 0x08, 0x95, 0x06, 0x81, 0x00,   /* 6 鍵 */
    0xC0,
};

typedef struct __attribute__((packed)) {
    struct __attribute__((packed)) { uint8_t tip, id; uint16_t x, y; } c[MAPPER_SLOTS];
    uint8_t count;
} touch_report_t;

typedef struct __attribute__((packed)) { uint8_t buttons; int16_t x, y; int8_t wheel; } mouse_report_out_t;

_Static_assert(sizeof(touch_report_t) + 1 <= CFG_TUD_HID_EP_BUFSIZE, "HID buffer too small");

static const tusb_desc_device_t device_desc = {
    .bLength = sizeof(tusb_desc_device_t), .bDescriptorType = TUSB_DESC_DEVICE, .bcdUSB = 0x0200,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = USB_VID, .idProduct = USB_PID, .bcdDevice = 0x0110,
    .iManufacturer = 1, .iProduct = 2, .iSerialNumber = 3, .bNumConfigurations = 1,
};
static char serial[13];         // 晶片 MAC，12 位大寫十六進位，usb_init 開頭填入
static const char *strings[] = {(const char[]){0x09, 0x04}, "CHY Lab", "Input Bridge", serial, "Config"};

#define CFG_LEN (TUD_CONFIG_DESC_LEN + 2 * TUD_HID_DESC_LEN + TUD_VENDOR_DESC_LEN)
static const uint8_t config_desc[] = {
    TUD_CONFIG_DESCRIPTOR(1, ITF_COUNT, 0, CFG_LEN, 0, 250),
    TUD_HID_DESCRIPTOR(ITF_TOUCH, 0, HID_ITF_PROTOCOL_NONE, sizeof(touch_desc), 0x81, 64, 1),
    TUD_HID_DESCRIPTOR(ITF_MOUSE, 0, HID_ITF_PROTOCOL_NONE, sizeof(mouse_desc), 0x82, 16, 1),
    TUD_VENDOR_DESCRIPTOR(ITF_APP, 4, 0x03, 0x83, 64),
};

uint8_t const *tud_hid_descriptor_report_cb(uint8_t itf) { return itf == ITF_TOUCH ? touch_desc : mouse_desc; }

uint16_t tud_hid_get_report_cb(uint8_t itf, uint8_t id, hid_report_type_t type, uint8_t *buf, uint16_t len)
{
    if (itf == ITF_TOUCH && type == HID_REPORT_TYPE_FEATURE && id == RID_MAXCOUNT && len >= 1) {
        buf[0] = MAPPER_SLOTS;
        return 1;
    }
    return 0;
}
void tud_hid_set_report_cb(uint8_t itf, uint8_t id, hid_report_type_t type, uint8_t const *buf, uint16_t len) {}

static volatile uint32_t touch_reports;
void tud_hid_report_complete_cb(uint8_t itf, uint8_t const *report, uint16_t len)
{
    if (itf == ITF_TOUCH) touch_reports++;
}
uint32_t usb_touch_reports(void) { return touch_reports; }

// 診斷：手指按著時 USB 沒空送出的次數、兩次送出的最長間隔、新按下的手指數；讀取後歸零
static volatile uint32_t stat_busy, stat_gap, stat_downs;

void usb_touch_stats(uint32_t *busy, uint32_t *max_gap, uint32_t *downs)
{
    *busy = stat_busy; *max_gap = stat_gap; *downs = stat_downs;
    stat_busy = stat_gap = stat_downs = 0;
}

void usb_init(void)
{
    // 必須在 TinyUSB 啟動前填好，手機列舉時才讀得到
    uint8_t mac[6];
    ESP_ERROR_CHECK(esp_efuse_mac_get_default(mac));
    snprintf(serial, sizeof serial, "%02X%02X%02X%02X%02X%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

    const tinyusb_config_t cfg = {
        .device_descriptor = &device_desc,
        .string_descriptor = strings,
        .string_descriptor_count = sizeof(strings) / sizeof(strings[0]),
        .configuration_descriptor = config_desc,
    };
    ESP_ERROR_CHECK(tinyusb_driver_install(&cfg));
}

bool usb_mounted(void) { return tud_mounted(); }

static uint16_t coord(float v) { return (uint16_t)lroundf((v < 0 ? 0 : v > 1 ? 1 : v) * 32767); }

bool usb_send_touch(const touch_t t[MAPPER_SLOTS], uint32_t now, uint8_t min_ms)
{
    static bool reported[MAPPER_SLOTS];
    static touch_report_t prev;
    static uint32_t prev_ms;
    if (!tud_mounted()) {                       // 重新插線後手機端沒有任何觸點
        memset(reported, 0, sizeof reported);
        memset(&prev, 0, sizeof prev);
        return true;
    }
    touch_report_t r = {0};
    bool any_down = false, tips = false, was_down = false;
    for (int i = 0; i < MAPPER_SLOTS; i++) {
        tips |= t[i].down != reported[i];
        was_down |= reported[i];
        if (!t[i].down && !reported[i]) continue;
        r.c[r.count].tip = t[i].down;           // 剛抬起的手指明確送一次 tip=0
        r.c[r.count].id = i;
        r.c[r.count].x = coord(t[i].x);
        r.c[r.count].y = coord(t[i].y);
        r.count++;
        any_down |= t[i].down;
    }
    if (r.count == 0) { prev = r; return true; }
    if (any_down && !memcmp(&r, &prev, sizeof r) && now - prev_ms < KEEPALIVE_MS) return true;
    if (!tips && now - prev_ms < min_ms) return true;            // 限制回報率：只移動時等到間隔到了再送最新位置
    if (!tud_hid_n_ready(ITF_TOUCH) || !tud_hid_n_report(ITF_TOUCH, RID_TOUCH, &r, sizeof r)) {
        if (any_down) stat_busy++;
        return false;
    }
    if (was_down && now - prev_ms > stat_gap) stat_gap = now - prev_ms;
    for (int i = 0; i < MAPPER_SLOTS; i++) {
        if (t[i].down && !reported[i]) stat_downs++;
        reported[i] = t[i].down;
    }
    prev = r;
    prev_ms = now;
    return true;
}

static int32_t clamp(int32_t v, int32_t m) { return v < -m ? -m : v > m ? m : v; }

bool usb_send_mouse(uint8_t buttons, int32_t dx, int32_t dy, int32_t wheel)
{
    static uint8_t prev;
    if (buttons == prev && !dx && !dy && !wheel) return true;
    const mouse_report_out_t r = {buttons, clamp(dx, 32767), clamp(dy, 32767), clamp(wheel, 127)};
    if (!tud_hid_n_ready(ITF_MOUSE) || !tud_hid_n_report(ITF_MOUSE, RID_MOUSE, &r, sizeof r)) return false;
    prev = buttons;
    return true;
}

void usb_send_keyboard(const uint8_t report[8])
{
    static uint8_t prev[8];
    if (!tud_mounted()) { memset(prev, 0, sizeof prev); return; }      // 重新插線後手機端沒有按鍵按著
    if (!memcmp(prev, report, sizeof prev)) return;
    if (!tud_hid_n_ready(ITF_MOUSE) || !tud_hid_n_report(ITF_MOUSE, RID_KEYBOARD, report, sizeof prev)) return;
    memcpy(prev, report, sizeof prev);
}
