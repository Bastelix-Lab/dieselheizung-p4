#include "c6_ota_logic.h"

bool c6_ota_source_supported(uint32_t v) {
    return v >= C6_VERSION(2, 3, 0) && v < C6_OTA_TARGET;
}

bool c6_ota_needs_activate(uint32_t v) {
    return v >= C6_VERSION(2, 6, 0);
}

c6_ota_result_t c6_ota_transfer(const uint8_t *data, size_t size,
                              uint32_t source, const c6_ota_ops_t *ops, void *ctx) {
    c6_ota_result_t r = { .error = -1 };
    if (!data || !size || size > C6_OTA_MAX_IMAGE || !c6_ota_source_supported(source) ||
        !ops || !ops->safe || !ops->progress || !ops->begin || !ops->write ||
        !ops->end || (c6_ota_needs_activate(source) && !ops->activate) || !ops->safe(ctx))
        return r;

    ops->progress(ctx, C6_PHASE_BEGIN, 0);
    r.contacted = true;
    if ((r.error = ops->begin(ctx)) != 0) return r;
    for (size_t done = 0; done < size;) {
        if (!ops->safe(ctx)) { r.error = -1; return r; }
        const size_t len = size - done < C6_OTA_CHUNK ? size - done : C6_OTA_CHUNK;
        if ((r.error = ops->write(ctx, data + done, len)) != 0) return r;
        done += len;
        ops->progress(ctx, C6_PHASE_WRITE, done);
    }
    if (!ops->safe(ctx)) { r.error = -1; return r; }
    ops->progress(ctx, C6_PHASE_END, size);
    r.activation_possible = !c6_ota_needs_activate(source);
    if ((r.error = ops->end(ctx)) != 0) return r;
    if (c6_ota_needs_activate(source)) {
        if (!ops->safe(ctx)) { r.error = -1; return r; }
        ops->progress(ctx, C6_PHASE_ACTIVATE, size);
        r.activation_possible = true;
        if ((r.error = ops->activate(ctx)) != 0) return r;
    }
    ops->progress(ctx, C6_PHASE_RESTART, size);
    return r;
}
