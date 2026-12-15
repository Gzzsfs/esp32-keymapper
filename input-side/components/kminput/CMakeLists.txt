idf_component_register(SRCS "kminput.c" "hid_iface.c" "kbd_parser.c" "mouse_parser.c" "usb_watch.c" INCLUDE_DIRS "."
                       REQUIRES usb kmlink soc esp_driver_gpio)
