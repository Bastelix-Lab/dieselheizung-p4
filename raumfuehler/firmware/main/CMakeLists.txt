idf_component_register(SRCS "main.c"
                       INCLUDE_DIRS "."
                       REQUIRES sht_sensor wlan heizung epaper anzeige ble_melder bthome meldetakt driver
                                nvs_flash)
