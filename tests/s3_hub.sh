#!/bin/sh
# 與韌體套用同一份修補，直接跑 IDF 的 enum.c、ext_hub.c 和 ext_port.c。只替換 RTOS、記憶體及 Hub 傳輸。
set -eu
cd "$(dirname "$0")/.."
U="${IDF_PATH:-$PWD/.tools/esp-idf-v5.5.1}/components/usb"
D=$(mktemp -d)
trap 'rm -rf "$D"' EXIT
cp "$U/enum.c" "$U/ext_port.c" "$U/ext_hub.c" "$U/hcd_dwc.c" "$D/"
git -C "$D" apply --no-index "$PWD/input-side/s3-hub.patch"
# 以 SDK 的完整枚舉流程驗證字串回覆，單獨使用真實 usb_private.h、usbh.h 和 usb_helpers.h。
E="$D/enum"
mkdir -p "$E/freertos"
cp "$D/enum.c" "$U/private_include/enum.h" "$U/private_include/usbh.h" "$E/"
for h in esp_err.h esp_assert.h esp_log.h esp_heap_caps.h sdkconfig.h freertos/FreeRTOS.h freertos/task.h hcd.h; do
    touch "$E/$h"
done
cc -std=c11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I"$E" -I"$U/private_include" -I"$U/include" tests/test_hub_enum.c -o "$E/test"
"$E/test"
mkdir "$D/freertos" "$D/usb" "$D/esp_private"
for h in esp_err.h esp_assert.h sdkconfig.h esp_log.h esp_heap_caps.h freertos/FreeRTOS.h freertos/task.h usb_private.h usbh.h hcd.h esp_private/critical_section.h usb/usb_helpers.h; do
    touch "$D/$h"
done
cc -std=c11 -Wall -Wextra -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -I"$D" -I"$U/private_include" -I"$U/include" -Iinput-side/main tests/test_s3_hub.c -o "$D/test"
"$D/test"
sed -n -e '/^#define MAX_IFACES/,/^} iface_t;/p' \
    -e '/^static iface_t ifaces\[/p' -e '/^static uint8_t transfer_errors;/p' \
    -e '/^static volatile bool room;/,/^static void hid_task(/{ /^static void hid_task(/!p; }' \
    -e '/^static bool close_iface(.*)$/,/^}/p' \
    input-side/main/main.c > "$D/hid-recover.inc"
cc -std=c11 -Wall -Wextra -g -fsanitize=address,undefined -I"$D" -Iinput-side/main tests/test_s3_recover.c -o "$D/hid"
"$D/hid"

# 用 IDF 的 pipe、port 型別及分配／回收原碼，保留 USB Host 的真實標頭。
# 放在獨立目錄以免讀到前面 Hub 測試的空白 hcd.h 和 usb_private.h。
P="$D/pipe"
mkdir "$P"
touch "$P/esp_err.h" "$P/esp_assert.h"
# HCD 控制傳輸、實體通道配置和週期表沿用同版 IDF，僅用暫存器替身模擬硬體。
sed -n -e '/^bool usb_dwc_hal_chan_alloc(/,/^}/p' \
    -e '/^void usb_dwc_hal_chan_free(/,/^}/p' \
    -e '/^void usb_dwc_hal_chan_set_ep_char(/,/^}/p' \
    "$U/../hal/usb_dwc_hal.c" > "$P/hal-chan.inc"
sed -n -e '/^#define ALIGN_UP/,/^\/\/ .* Cache sync /p' \
    -e '/^typedef struct pipe_obj pipe_t;/,/^static hcd_obj_t \*s_hcd_obj/p' \
    -e '/^static inline bool _buffer_can_fill(pipe_t \*pipe)$/,/^static inline hcd_pipe_event_t pipe_decode_error_event.*;$/p' \
    -e '/^static .* _internal_pipe_event_.*;$/p' \
    -e '/^static hcd_pipe_event_t _intr_hdlr_chan(.*)$/,/^}/p' \
    -e '/^static inline hcd_pipe_event_t pipe_decode_error_event(.*)$/,$p' \
    "$D/hcd_dwc.c" > "$P/hcd-alloc.inc"
sed -n -e '/^#define MAX_IFACES/,/^} iface_t;/p' \
    -e '/^static iface_t ifaces\[/,/^static uint32_t last_input;/p' \
    -e '/^static uint8_t transfer_errors;/,/^static TickType_t recover_inputs(/{ /^static TickType_t recover_inputs(/!p; }' \
    -e '/^static void set_protocol(/,/^static void device_cb(/{ /^static void device_cb(/!p; }' \
    -e '/^static volatile uint8_t usb_diag/p' -e '/^static volatile bool hide_doubtful/p' \
    -e '/^static void snapshot(/,/^}/p' \
    input-side/main/main.c > "$P/open-ifaces.inc"
cc -std=gnu11 -Wall -Wextra -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I"$P" -I"$U/private_include" -I"$U/include" -Iinput-side/main -Icommon/kmlink tests/test_s3_channels.c \
    input-side/main/iface_order.c input-side/main/hid_iface.c input-side/main/kbd_parser.c input-side/main/mouse_parser.c -o "$P/test"
"$P/test"
