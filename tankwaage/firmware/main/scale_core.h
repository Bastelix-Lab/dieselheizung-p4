#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TW_WINDOW 9
#define TW_WEIGHT_MAX_KG 200.0
#define TW_SAMPLE_MAX_AGE_US INT64_C(1500000)

typedef struct {
    bool known;
    int32_t zero_raw;
    double counts_per_kg;
} tw_calibration_t;
typedef struct {
    int32_t values[TW_WINDOW];
    uint8_t count, next, discard;
    int64_t last_us;
    bool fault;
} tw_filter_t;
typedef struct {
    bool raw_ready, stable, valid, calibrated;
    int32_t raw, spread;
    double gross_kg;
    uint32_t age_ms;
} tw_sample_t;
typedef struct {
    bool ok, selected, accepted;
    char p4_id[7];
    unsigned interval_s;
} tw_ack_t;

int32_t tw_decode24(uint32_t bits);
bool tw_calibration_valid(const tw_calibration_t *cal);
bool tw_calibrate(int32_t empty_raw, int32_t reference_raw, double reference_kg, tw_calibration_t *out);
void tw_filter_init(tw_filter_t *filter);
bool tw_filter_push(tw_filter_t *filter, int32_t raw, int64_t now_us);
void tw_filter_fault(tw_filter_t *filter);
tw_sample_t tw_filter_sample(const tw_filter_t *filter, const tw_calibration_t *cal, int64_t now_us);
bool tw_hex_id(const char *text, size_t digits);
bool tw_host_valid(const char *host);
bool tw_ack_parse(const char *json, size_t length, tw_ack_t *out);
int tw_payload(char *buffer, size_t length, const char *id, const char *name, bool valid, double gross_kg);
