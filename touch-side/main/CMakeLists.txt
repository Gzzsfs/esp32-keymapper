idf_component_register(SRCS "main.c" "usb.c" "applink.c" "web.c" INCLUDE_DIRS "."
                       REQUIRES kmlink mapper esp_driver_uart esp_timer nvs_flash esp_wifi esp_netif esp_event esp_http_server esp_driver_gpio esp_driver_rmt
                       EMBED_TXTFILES "../web/CHY.html" "../web/profile.js"
                       EMBED_FILES "../../android-app/res/drawable-nodpi/wallpaper.jpg")   # 和 APP 用同一張背景
