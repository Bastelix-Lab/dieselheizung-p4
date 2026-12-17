#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define C6_VERSION(major, minor, patch) (((major) << 16) | ((minor) << 8) | (patch))
#define C6_OTA_TARGET C6_VERSION(2, 12, 11)
// Fits the original 2.3.0 C6 OTA slots, including its appended image hash.
#define C6_OTA_MAX_IMAGE (1536u * 1024u)
#define C6_OTA_CHUNK 1024u

typedef enum {
    C6_PHASE_IDLE, C6_PHASE_UPLOAD, C6_PHASE_CHECK, C6_PHASE_BEGIN,
    C6_PHASE_WRITE, C6_PHASE_END, C6_PHASE_ACTIVATE, C6_PHASE_RESTART,
    C6_PHASE_FAILED
} c6_ota_phase_t;

typedef struct {
    int (*begin)(void *ctx);
    int (*write)(void *ctx, const uint8_t *data, size_t len);
    int (*end)(void *ctx);
    int (*activate)(void *ctx);
    bool (*safe)(void *ctx);
    void (*progress)(void *ctx, c6_ota_phase_t phase, size_t done);
} c6_ota_ops_t;

typedef struct {
    int error;
    bool contacted;  // Even a failed RPC may have executed: reset before retry.
    bool activation_possible; // END on old firmware, ACTIVATE on new firmware.
} c6_ota_result_t;

bool c6_ota_source_supported(uint32_t version);
bool c6_ota_needs_activate(uint32_t version);
// The caller must first verify the entire image against the pinned manifest.
c6_ota_result_t c6_ota_transfer(const uint8_t *data, size_t size,
                              uint32_t source, const c6_ota_ops_t *ops, void *ctx);
