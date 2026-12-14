# P4 單板：一塊 ESP32-P4 取代 S3-A＋S3-B。高速 USB 口（板上 HUSB）當主機讀鍵鼠，全速口（FUSB）當觸控屏接手機。
# 晶片 v3.2，要用 ESP-IDF 5.5.6（本工作樹的 .tools/esp-idf-v5.5.6），主項目的 5.5.1 編不了。
# 程式直接沿用 touch-side/main（映射、手機 USB、APP 通訊）和 input-side/components/kminput（讀鍵鼠）。
cmake_minimum_required(VERSION 3.16)
set(EXTRA_COMPONENT_DIRS "../common" "../input-side/components")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(p4_single)
