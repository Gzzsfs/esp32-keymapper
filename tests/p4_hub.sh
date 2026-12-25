#!/bin/sh
# 和 P4 一般版套用同一份修補，直接編入 IDF 5.5.6 的 enum.c、ext_port.c、ext_hub.c 和低速輪詢排程。
set -eu
cd "$(dirname "$0")/.."
U="${IDF_PATH:-$PWD/.tools/esp-idf-v5.5.6}/components/usb"
D=$(mktemp -d)
trap 'rm -rf "$D"' EXIT
cp "$U/enum.c" "$U/ext_port.c" "$U/ext_hub.c" "$U/hcd_dwc.c" "$D/"
git -C "$D" apply --no-index "$PWD/p4-single/hub/p4-hub.patch"
# 以 SDK 的完整枚舉流程驗證字串回覆，單獨使用真實 usb_private.h、usbh.h 和 usb_helpers.h。
E="$D/enum"
mkdir -p "$E/freertos"
cp "$D/enum.c" "$U/private_include/enum.h" "$U/private_include/usbh.h" "$E/"
for h in esp_err.h esp_assert.h esp_log.h esp_heap_caps.h sdkconfig.h freertos/FreeRTOS.h freertos/task.h hcd.h; do
    touch "$E/$h"
done
cc -std=c11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I"$E" -Ip4-single/hub -I"$U/private_include" -I"$U/include" tests/test_hub_enum.c -o "$E/test"
"$E/test"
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

# 編入實際 HID 開啟與回報，測到 W 和位移，避免只看「就緒」旗標。
sed -n -e '/^#define MAX_IFACES/,/^} event_t;/p' \
    -e '/^static iface_t ifaces\[/,/^static uint8_t transfer_errors;/p' \
    -e '/^#define KBD_TRACE 0/,/^static void device_cb(/{ /^static void device_cb(/!p; }' \
    -e '/^static void look(usb_seen_t \*s)$/,/^}/p' \
    -e '/^void kminput_snapshot(/,/^}/p' \
    "$K/kminput.c" > "$D/open-ifaces.inc"
cc -std=c11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all \
    -DCONFIG_IDF_TARGET_ESP32P4=1 -DKM_P4_HUB=1 -I"$D" -I"$K" -Icommon/kmlink \
    tests/test_p4_hid.c "$K/usb_watch.c" "$K/iface_order.c" "$K/hid_iface.c" \
    "$K/kbd_parser.c" "$K/mouse_parser.c" -o "$D/hid"
"$D/hid"

# 取實際分配路徑與同版 HAL，測高編號通道、混合週期、無空相位與拔插。
sed -n '/^static void p4_stagger_ls(/,/^}/p' "$D/hcd_dwc.c" > "$D/ls-schedule.inc"
sed -n -e '/^void usb_dwc_hal_chan_free(/,/^}/p' \
    -e '/^void usb_dwc_hal_chan_set_ep_char(/,/^}/p' "$U/../hal/usb_dwc_hal.c" > "$D/ls-hal.inc"
sed -n '/^esp_err_t hcd_pipe_alloc(/,/^}/p' "$D/hcd_dwc.c" |
    sed -n -e '/^    p4_stagger_ls(/p' -e '/^    usb_dwc_hal_chan_set_ep_char(/p' > "$D/ls-apply.inc"
cc -std=c11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I"$D" tests/test_p4_poll.c -o "$D/poll"
"$D/poll"

# 編入實際的 husb_fullspeed.c，位元位置取同版 SDK 的 PHY 暫存器定義。
H="$D/husb"
mkdir -p "$H/hal" "$H/soc"
cp "$U/../soc/esp32p4/register/hw_ver3/soc/usb_utmi_struct.h" "$H/soc/"
for h in esp_log.h esp_rom_sys.h hal/usb_dwc_hal.h hal/usb_dwc_ll.h; do touch "$H/$h"; done
cc -std=c11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I"$H" tests/test_p4_husb.c -o "$H/test"
"$H/test"
