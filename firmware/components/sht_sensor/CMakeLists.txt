idf_component_register(SRCS "sht_sensor.c"
                       INCLUDE_DIRS "include"
                       REQUIRES driver
                       PRIV_REQUIRES log)
