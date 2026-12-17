idf_component_register(SRCS "wlan.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_wifi esp_netif nvs_flash
                       PRIV_REQUIRES log esp_event esp_timer esp_driver_usb_serial_jtag)
