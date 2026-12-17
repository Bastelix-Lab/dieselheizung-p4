idf_component_register(SRCS "heizung.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_http_client
                       PRIV_REQUIRES log json nvs_flash wlan lwip esp_timer)
