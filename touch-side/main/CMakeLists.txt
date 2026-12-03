idf_component_register(SRCS "main.c" "usb.c" "applink.c" INCLUDE_DIRS "."
                       REQUIRES kmlink mapper esp_driver_uart esp_timer nvs_flash)
