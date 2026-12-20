#!/bin/sh
# 與韌體套用同一份修補，直接跑 IDF 的 ext_port.c。只替換 RTOS、記憶體及 Hub 傳輸。
set -eu
cd "$(dirname "$0")/.."
U="${IDF_PATH:-$PWD/.tools/esp-idf-v5.5.1}/components/usb"
D=$(mktemp -d)
trap 'rm -rf "$D"' EXIT
cp "$U/ext_port.c" "$U/ext_hub.c" "$U/hcd_dwc.c" "$D/"
git -C "$D" apply --no-index "$PWD/input-side/s3-hub.patch"
# 同一份驅動處理中斷位圖的函式，包含 Hub/Port 共用一筆中斷回報的情況。
sed -n -e '/^#define EXT_HUB_.*STATUS/p' \
    -e '/^static void device_has_changed(.*)$/,/^}/p' \
    -e '/^static void device_status_change_handle(.*)$/,/^}/p' "$D/ext_hub.c" > "$D/bitmap.inc"
mkdir "$D/freertos" "$D/usb"
for h in esp_err.h esp_assert.h sdkconfig.h esp_log.h esp_heap_caps.h freertos/FreeRTOS.h freertos/task.h usb_private.h usbh.h usb/usb_helpers.h; do
    touch "$D/$h"
done
cc -std=c11 -Wall -Wextra -g -fsanitize=address,undefined -I"$D" -I"$U/private_include" -I"$U/include" -Iinput-side/main tests/test_s3_hub.c -o "$D/test"
"$D/test"
sed -n -e '/^#define MAX_IFACES/,/^} iface_t;/p' \
    -e '/^static iface_t ifaces\[/p' -e '/^static uint8_t transfer_errors;/p' \
    -e '/^static volatile bool room;/,/^static void hid_task(/{ /^static void hid_task(/!p; }' \
    -e '/^static bool close_iface(.*)$/,/^}/p' \
    input-side/main/main.c > "$D/hid-recover.inc"
cc -std=c11 -Wall -Wextra -g -fsanitize=address,undefined -I"$D" -Iinput-side/main tests/test_s3_recover.c -o "$D/hid"
"$D/hid"
