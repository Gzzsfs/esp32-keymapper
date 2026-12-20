idf_component_register(SRCS "kminput.c" "hid_iface.c" "iface_order.c" "kbd_parser.c" "mouse_parser.c" "usb_watch.c" INCLUDE_DIRS "."
                       REQUIRES usb kmlink soc esp_driver_gpio)
# 略過非鍵鼠、修剪無用輸出端點與 0 間隔。P4 一般版由各下游埠自行追蹤失敗和回收。
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=usbh_dev_set_config_desc")
if(NOT CONFIG_IDF_TARGET_ESP32P4 OR KM_8K)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=ext_hub_port_disable")
endif()
