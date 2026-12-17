idf_component_register(SRCS "kminput.c" "hid_iface.c" "iface_order.c" "kbd_parser.c" "mouse_parser.c" "usb_watch.c" INCLUDE_DIRS "."
                       REQUIRES usb kmlink soc esp_driver_gpio)
# 接在 ESP-IDF 的 USB 主機裡：知道 Hub 上哪次識別失敗、略過擴展塢自帶的非鍵鼠設備並修剪無用輸出端點與 0 間隔。見 kminput.c 的 __wrap_*
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=usbh_dev_set_config_desc" "-Wl,--wrap=ext_hub_port_disable")
