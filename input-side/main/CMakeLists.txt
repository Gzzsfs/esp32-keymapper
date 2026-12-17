idf_component_register(SRCS "main.c" "hid_iface.c" "iface_order.c" "mouse_parser.c" "kbd_parser.c" "usb_watch.c" INCLUDE_DIRS "."
                       REQUIRES usb kmlink esp_driver_uart esp_driver_gpio esp_timer)
# 接在 ESP-IDF 的 USB 主機裡：知道 Hub 上哪次識別失敗、略過擴展塢自帶的非鍵鼠設備。見 main.c 的 __wrap_*
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=usbh_dev_set_config_desc" "-Wl,--wrap=ext_hub_port_disable")
