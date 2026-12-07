idf_component_register(SRCS "main.c" "mouse_parser.c" INCLUDE_DIRS "."
                       REQUIRES usb kmlink esp_driver_uart esp_driver_gpio esp_timer)
