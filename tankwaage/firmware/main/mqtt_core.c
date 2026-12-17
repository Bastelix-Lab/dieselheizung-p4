#include "mqtt_core.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

static bool escaped(const char *in, char *out, size_t capacity) {
    size_t n = 0;
    for (const unsigned char *p = (const unsigned char *)in; *p; ++p) {
        if (*p < 32 || *p == 127 || n + 3 > capacity) return false;
        if (*p == '"' || *p == '\\') out[n++] = '\\';
        out[n++] = (char)*p;
    }
    out[n] = 0;
    return true;
}
int tw_mqtt_discovery(char *body, size_t size, char *topic, size_t topic_size,
                      tw_mqtt_entity_t entity, const char *prefix, const char *id,
                      const char *name, const char *version) {
    if (!body || !topic || !prefix || !*prefix || !tw_hex_id(id,12) || !name || !version) return -1;
    char ename[48], ever[64];
    if (!escaped(name,ename,sizeof(ename)) || !escaped(version,ever,sizeof(ever))) return -1;
    const bool weight = entity == TW_MQTT_WEIGHT;
    const char *key = weight ? "gewicht" : "kalibriert";
    const int t = snprintf(topic, topic_size, "%s/%s/bastelix_tankwaage_%s/%s/config", prefix,
                           weight ? "sensor" : "binary_sensor", id, key);
    if (t < 0 || (size_t)t >= topic_size) return -1;
    const int n = snprintf(body, size,
        "{\"name\":\"%s\",\"unique_id\":\"bastelix_tankwaage_%s_%s\","
        "\"state_topic\":\"bastelix/tankwaage/%s/state\",\"expire_after\":35,"
        "\"device\":{\"identifiers\":[\"bastelix_tankwaage_%s\"],\"name\":\"%s\","
        "\"manufacturer\":\"Bastelix-Lab\",\"model\":\"Diesel tank scale ESP8266\",\"sw_version\":\"%s\"},"
        "\"origin\":{\"name\":\"Bastelix-Lab\",\"sw_version\":\"%s\"},",
        weight ? "Bruttogewicht" : "Kalibrierung gueltig", id, key, id, id, ename, ever, ever);
    if (n < 0 || (size_t)n >= size) return -1;
    const int extra = weight ? snprintf(body+n, size-(size_t)n,
        "\"value_template\":\"{{ value_json.gewicht_kg }}\",\"unit_of_measurement\":\"kg\","
        "\"device_class\":\"weight\",\"state_class\":\"measurement\",\"availability_mode\":\"all\","
        "\"availability\":[{\"topic\":\"bastelix/tankwaage/%s/status\"},"
        "{\"topic\":\"bastelix/tankwaage/%s/availability\"}]}", id, id) :
        snprintf(body+n, size-(size_t)n,
        "\"value_template\":\"{{ value_json.kalibriert | lower }}\",\"payload_on\":\"true\",\"payload_off\":\"false\","
        "\"entity_category\":\"diagnostic\",\"icon\":\"mdi:scale-balance\","
        "\"availability_topic\":\"bastelix/tankwaage/%s/status\"}", id);
    return extra < 0 || (size_t)extra >= size-(size_t)n ? -1 : n+extra;
}
int tw_mqtt_payload(char *body, size_t size, const tw_sample_t *sample) {
    if (!body || !sample) return -1;
    char kg[20] = "null", raw[16] = "null";
    const bool valid = sample->valid && sample->calibrated && isfinite(sample->gross_kg) &&
                       sample->gross_kg >= 0 && sample->gross_kg <= TW_WEIGHT_MAX_KG;
    if (valid) {
        const unsigned g = (unsigned)lround(sample->gross_kg * 1000);
        snprintf(kg, sizeof(kg), "%u.%03u", g/1000, g%1000);
    }
    if (sample->raw_ready) snprintf(raw, sizeof(raw), "%ld", (long)sample->raw);
    return snprintf(body, size, "{\"gewicht_kg\":%s,\"gueltig\":%s,\"kalibriert\":%s,\"raw\":%s}",
        kg, valid ? "true" : "false", sample->calibrated ? "true" : "false", raw);
}
