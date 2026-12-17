#pragma once
#include "scale_core.h"
typedef enum { TW_MQTT_WEIGHT, TW_MQTT_CALIBRATION } tw_mqtt_entity_t;
int tw_mqtt_discovery(char *body, size_t size, char *topic, size_t topic_size,
                      tw_mqtt_entity_t entity, const char *prefix, const char *id,
                      const char *name, const char *version);
int tw_mqtt_payload(char *body, size_t size, const tw_sample_t *sample);
