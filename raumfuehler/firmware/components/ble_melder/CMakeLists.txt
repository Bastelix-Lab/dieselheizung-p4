idf_component_register(SRCS "ble_melder.c" "ble_hci.c"
                       INCLUDE_DIRS "include"
                       REQUIRES bthome
                       PRIV_REQUIRES bt nvs_flash esp_timer log esp_hw_support)
