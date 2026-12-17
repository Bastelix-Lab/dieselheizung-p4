idf_component_register(SRCS "epaper.c" "zeichnen.c"
                       INCLUDE_DIRS "include"
                       REQUIRES driver esp_timer
                       PRIV_REQUIRES log)

# Die Pinbelegung liegt in main/ — der Treiber liest sie mit, damit sie
# an genau einer Stelle steht und nicht zweimal gepflegt werden muss.
target_include_directories(${COMPONENT_LIB} PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../../main")
