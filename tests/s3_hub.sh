#!/bin/sh
# 與韌體套用同一份修補，直接跑 IDF 的 ext_hub.c 和 ext_port.c。只替換 RTOS、記憶體及 Hub 傳輸。
set -eu
cd "$(dirname "$0")/.."
U="${IDF_PATH:-$PWD/.tools/esp-idf-v5.5.1}/components/usb"
D=$(mktemp -d)
trap 'rm -rf "$D"' EXIT
cp "$U/ext_port.c" "$U/ext_hub.c" "$U/hcd_dwc.c" "$D/"
git -C "$D" apply --no-index "$PWD/input-side/s3-hub.patch"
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
sed -n -e '/^#define ALIGN_UP/,/^\/\/ .* Cache sync /p' \
    -e '/^typedef struct pipe_obj pipe_t;/,/^static hcd_obj_t \*s_hcd_obj/p' \
    -e '/^static dma_buffer_block_t \*buffer_block_alloc(usb_transfer_type_t type)$/,/^\/\/ .* Commands /p' \
    -e '/^static TaskHandle_t s3_aux_task;/,/^esp_err_t hcd_pipe_update_mps(/{ /^esp_err_t hcd_pipe_update_mps(/!p; }' \
    "$D/hcd_dwc.c" > "$P/hcd-alloc.inc"
sed -n -e '/^#define MAX_IFACES/,/^} iface_t;/p' \
    -e '/^static iface_t ifaces\[/,/^static uint32_t last_input;/p' \
    -e '/^static uint8_t transfer_errors;/,/^static TickType_t recover_inputs(/{ /^static TickType_t recover_inputs(/!p; }' \
    -e '/^static void set_protocol(/,/^static void device_cb(/{ /^static void device_cb(/!p; }' \
    input-side/main/main.c > "$P/open-ifaces.inc"
cc -std=gnu11 -Wall -Wextra -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I"$P" -I"$U/private_include" -I"$U/include" -Iinput-side/main tests/test_s3_channels.c \
    input-side/main/iface_order.c input-side/main/hid_iface.c input-side/main/kbd_parser.c input-side/main/mouse_parser.c -o "$P/test"
"$P/test"
