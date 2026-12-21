idf_component_register(SRCS "main.c" "controller.c" "betriebslogik.c" "automatik.c" "sanftregelung.c" "verbrauch.c" "zeitplan_logik.c" "heater_state.c"
                            "wifi.c" "ble_empfang.c" "ble_link.c" "webserver.c" "c6_update.c" "c6_ota_logic.c" "c6_waechter.c" "captive.c" "ui.c" "settings.c" "language.c" "tankstand.c"
                            "zeit.c" "zeitplan.c" "raumtemp.c" "mqtt.c" "boot_video.c" "logbuch.c"
                            "fonts/font_de_14.c" "fonts/font_de_20.c"
                            "fonts/font_de_28.c" "fonts/font_de_64.c"
                            "images/logo_bastelix.c"
                       INCLUDE_DIRS "." "../../c6-wlan"
                       REQUIRES bluewire display board_i2c ds3231 sht_sensor driver nvs_flash
                                esp_hw_support esp_app_format
                                app_update esp_partition esp_hosted mbedtls bt bthome fuehlerfunk
                                esp_wifi_remote esp_wifi esp_netif esp_event
                                esp_http_server esp_timer lwip json mqtt esp_driver_jpeg esp_lcd
                       EMBED_TXTFILES "web/index.html")

# Pruefstand-Build fuer ein Displayboard ohne Heizung (siehe controller.h):
#   idf.py -B build-pruefstand -DPRUEFSTAND_OHNE_HEIZUNG=1 build
# Nie auf ein Geraet an einer Heizung spielen; die Version endet auf -pruef.
if(PRUEFSTAND_OHNE_HEIZUNG)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE PRUEFSTAND_OHNE_HEIZUNG=1)
endif()
