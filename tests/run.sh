#!/bin/sh
set -e
cd "$(dirname "$0")/.."; O=$(mktemp -d)
F="-std=c11 -Wall -Wextra -g -fsanitize=address,undefined -Icommon/kmlink -Icommon/mapper"
cc $F tests/test_host.c common/kmlink/kmlink.c input-side/components/kminput/mouse_parser.c -o "$O/a" && "$O/a"
cc $F tests/test_mapper.c common/mapper/mapper.c common/mapper/profile.c common/mapper/hand.c -lm -o "$O/b" && "$O/b"
J=.tools/android/jdk/Contents/Home/bin
$J/javac -encoding UTF-8 -d "$O/j" android-app/src/com/diy/keymapper/Profile.java android-app/src/com/diy/keymapper/Keys.java android-app/src/com/diy/keymapper/Hand.java android-app/src/com/diy/keymapper/Panel.java tests/java/com/diy/keymapper/Dump.java tests/java/com/diy/keymapper/PanelCheck.java
$J/java -cp "$O/j" com.diy.keymapper.PanelCheck
$J/java -cp "$O/j" com.diy.keymapper.Dump "$O/p1" "$O/p2" "$O/p3" "$O/p4" "$O/p5" "$O/h1"
$J/javac -encoding UTF-8 -cp .tools/android/platform/android-34/android.jar -d "$O/j" android-app/src/com/diy/keymapper/Spring.java tests/java/com/diy/keymapper/SpringCheck.java
$J/java -cp "$O/j:.tools/android/platform/android-34/android.jar" com.diy.keymapper.SpringCheck
node tests/web_hand.js "$O/h1" "$O/h2"
cc $F tests/test_profile.c common/mapper/profile.c common/mapper/hand.c -o "$O/c" && "$O/c" "$O/p1" "$O/p2" "$O/p3" "$O/p4" "$O/p5" "$O/h1" "$O/h2"
node tests/web_profile.js "$O/p1" "$O/p2" "$O/p3" "$O/p4" "$O/p5"
