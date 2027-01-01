#!/bin/sh
set -e
cd "$(dirname "$0")/.."; O=$(mktemp -d)
F="-std=c11 -Wall -Wextra -g -fsanitize=address,undefined -Icommon/kmlink -Icommon/mapper"
K=input-side/components/kminput
cc $F tests/test_host.c common/kmlink/kmlink.c $K/mouse_parser.c $K/kbd_parser.c $K/hid_iface.c $K/iface_order.c $K/usb_watch.c -o "$O/a" && "$O/a"
cc $F -DCONFIG_IDF_TARGET_ESP32P4=1 -fsyntax-only $K/usb_watch.c
sh tests/p4_hub.sh
cc $F tests/test_mapper.c common/mapper/mapper.c common/mapper/profile.c common/mapper/hand.c -lm -o "$O/b" && "$O/b"
python3 tests/android_touch_extract.py touch-side/main/usb.c > "$O/android.inc"
cc $F -I"$O" -Itouch-side/main tests/test_android_touch.c common/mapper/mapper.c common/mapper/profile.c common/mapper/hand.c -lm -o "$O/android"
"$O/android"
python3 tests/ios_pad_extract.py touch-side/main/usb.c > "$O/pad.inc"
cc $F -I"$O" tests/test_ios_pad.c common/mapper/mapper.c common/mapper/profile.c common/mapper/hand.c -lm -o "$O/i" && "$O/i"
python3 tests/p4_session.py
cc $F -Itouch-side/main tests/test_phone_link.c -o "$O/l" && "$O/l"
cc $F -Itouch-side/main tests/test_map_schedule.c -o "$O/schedule"
"$O/schedule"
cc $F -Itouch-side/main tests/test_usbid.c touch-side/main/usbid.c -o "$O/u" && "$O/u"
sed -n '/^static void handle(uint8_t cmd/,/^}/p' touch-side/main/applink.c > "$O/handle.inc"
cc $F -DKM_SINGLE=1 -I"$O" -Itouch-side/main tests/test_app_board.c common/mapper/profile.c -lm -o "$O/board" && "$O/board"
J=.tools/android/jdk/Contents/Home/bin
$J/javac -encoding UTF-8 -d "$O/j" android-app/src/com/diy/keymapper/Profile.java android-app/src/com/diy/keymapper/Keys.java android-app/src/com/diy/keymapper/Hand.java android-app/src/com/diy/keymapper/Panel.java tests/java/com/diy/keymapper/Dump.java tests/java/com/diy/keymapper/PanelCheck.java android-app/src/com/diy/keymapper/Signed.java android-app/src/com/diy/keymapper/Fetch.java tests/java/com/diy/keymapper/UpdateCheck.java android-app/src/com/diy/keymapper/BoardId.java android-app/src/com/diy/keymapper/UsbPairs.java tests/java/com/diy/keymapper/BoardIdCheck.java tests/java/com/diy/keymapper/P4UsbCheck.java
$J/java -cp "$O/j" com.diy.keymapper.BoardIdCheck
cc $F -Itouch-side/main tests/test_p4_usb.c touch-side/main/usbid.c -o "$O/p4usb"
"$O/p4usb" > "$O/p4usb.tsv"
$J/java -cp "$O/j" com.diy.keymapper.P4UsbCheck < "$O/p4usb.tsv"
$J/javac -encoding UTF-8 -d "$O/j" android-app/src/com/diy/keymapper/EspRom.java tests/java/com/diy/keymapper/EspRomCheck.java tests/java/com/diy/keymapper/FlashTty.java
$J/java -cp "$O/j" com.diy.keymapper.EspRomCheck
$J/java -cp "$O/j" com.diy.keymapper.PanelCheck
$J/java -cp "$O/j" com.diy.keymapper.Dump "$O/p1" "$O/p2" "$O/p3" "$O/p4" "$O/p5" "$O/h1" "$O/p6" "$O/p7" "$O/p8"
$J/javac -encoding UTF-8 -cp .tools/android/platform/android-34/android.jar -d "$O/j" android-app/src/com/diy/keymapper/Spring.java tests/java/com/diy/keymapper/SpringCheck.java
$J/java -cp "$O/j:.tools/android/platform/android-34/android.jar" com.diy.keymapper.SpringCheck
python3 p4-single/web_p4.py touch-side/web/CHY.html "$O/CHY.html"
node tests/p4_usb_web.js "$O/CHY.html"
node tests/web_hand.js "$O/h1" "$O/h2"
cc $F tests/test_profile.c common/mapper/profile.c common/mapper/hand.c -o "$O/c" && "$O/c" "$O/p1" "$O/p2" "$O/p3" "$O/p4" "$O/p5" "$O/h1" "$O/h2" "$O/p6" "$O/p7" "$O/p8"
sed -n '/^static uint32_t core_sum/,/^uint8_t app_on_set_profile/p' touch-side/main/main.c | sed '$d' > "$O/store.inc"
cc $F -I"$O" tests/test_profile_store.c common/mapper/profile.c -lm -o "$O/store" && "$O/store" "$O/p6" && "$O/store" "$O/p7" && "$O/store" "$O/p8"
node tests/web_profile.js "$O/p1" "$O/p2" "$O/p3" "$O/p4" "$O/p5" "$O/p6" "$O/p7" "$O/p8"
cc $F -Itouch-side/main tests/test_ota.c -o "$O/ota" && "$O/ota"
node tests/web_ota.js "$O/CHY.html" P4
node tests/web_load.js "$O/CHY.html"
python3 tests/flash_size.py
