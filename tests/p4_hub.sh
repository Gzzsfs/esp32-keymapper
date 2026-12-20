#!/bin/sh
# 和 P4 一般版套用同一份修補，直接編入 IDF 5.5.6 的 ext_port.c 與 ext_hub.c。
set -eu
cd "$(dirname "$0")/.."
U="${IDF_PATH:-$PWD/.tools/esp-idf-v5.5.6}/components/usb"
D=$(mktemp -d)
trap 'rm -rf "$D"' EXIT
cp "$U/ext_port.c" "$U/ext_hub.c" "$D/"
git -C "$D" apply --no-index "$PWD/p4-single/hub/p4-hub.patch"
mkdir "$D/freertos" "$D/usb" "$D/esp_private"
for h in esp_err.h esp_assert.h sdkconfig.h esp_log.h esp_heap_caps.h freertos/FreeRTOS.h freertos/task.h usb_private.h usbh.h hcd.h esp_private/critical_section.h usb/usb_helpers.h; do
    touch "$D/$h"
done
cc -std=c11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all \
    -DCONFIG_IDF_TARGET_ESP32P4=1 -I"$D" -I"$U/private_include" -I"$U/include" -Ip4-single/hub \
    tests/test_p4_hub.c -o "$D/test"
"$D/test"
K=input-side/components/kminput
cc -std=c11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all \
    -DCONFIG_IDF_TARGET_ESP32P4=1 -DKM_P4_HUB=1 -I"$K" -Icommon/kmlink \
    tests/test_p4_hub_watch.c "$K/usb_watch.c" -o "$D/watch"
"$D/watch"
