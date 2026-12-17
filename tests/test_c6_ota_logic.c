/* Production transfer state machine, with deterministic transport faults. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "c6_ota_logic.h"

static uint8_t image[C6_OTA_MAX_IMAGE];
typedef struct {
    unsigned begins, writes, ends, activates, checks, progress_count;
    unsigned fail_begin, fail_write, fail_end, fail_activate, unsafe_at;
    size_t expected_size, written, largest_chunk;
    c6_ota_phase_t phase;
} scenario_t;

static int begin(void *ctx) {
    scenario_t *s = ctx;
    assert(s->phase == C6_PHASE_BEGIN && s->written == 0);
    return ++s->begins == s->fail_begin ? 71 : 0;
}
static int write_chunk(void *ctx, const uint8_t *data, size_t len) {
    scenario_t *s = ctx;
    assert(s->begins == 1 && !s->ends && !s->activates);
    assert(data == image + s->written && len && len <= C6_OTA_CHUNK);
    assert(s->written + len <= s->expected_size);
    if (len > s->largest_chunk) s->largest_chunk = len;
    if (++s->writes == s->fail_write) return 72;
    s->written += len;
    return 0;
}
static int end(void *ctx) {
    scenario_t *s = ctx;
    assert(s->phase == C6_PHASE_END && s->written == s->expected_size);
    return ++s->ends == s->fail_end ? 73 : 0;
}
static int activate(void *ctx) {
    scenario_t *s = ctx;
    assert(s->phase == C6_PHASE_ACTIVATE && s->ends == 1);
    return ++s->activates == s->fail_activate ? 74 : 0;
}
static bool safe(void *ctx) {
    scenario_t *s = ctx;
    return ++s->checks != s->unsafe_at;
}
static void progress(void *ctx, c6_ota_phase_t phase, size_t done) {
    scenario_t *s = ctx;
    assert(done == s->written);
    s->phase = phase;
    s->progress_count++;
}
static const c6_ota_ops_t ops = {begin, write_chunk, end, activate, safe, progress};
static c6_ota_result_t run(scenario_t *s, size_t size, uint32_t version) {
    s->expected_size = size;
    return c6_ota_transfer(image, size, version, &ops, s);
}
static void untouched(scenario_t *s, c6_ota_result_t r) {
    assert(r.error && !r.contacted && !r.activation_possible);
    assert(!s->begins && !s->writes && !s->ends && !s->activates);
}

int main(void) {
    const uint32_t old = C6_VERSION(2, 3, 0), modern = C6_VERSION(2, 6, 0);
    assert(!c6_ota_source_supported(0));
    assert(!c6_ota_source_supported(C6_VERSION(2, 2, 255)));
    assert(c6_ota_source_supported(old));
    assert(c6_ota_source_supported(C6_VERSION(2, 12, 10)));
    assert(!c6_ota_source_supported(C6_OTA_TARGET));
    assert(!c6_ota_source_supported(C6_VERSION(3, 0, 0)));
    assert(!c6_ota_needs_activate(old));
    assert(!c6_ota_needs_activate(C6_VERSION(2, 5, 255)));
    assert(c6_ota_needs_activate(modern));
    for (size_t size = 1; size <= C6_OTA_CHUNK * 2 + 1; size += 257) {
        for (unsigned mode = 0; mode < 2; mode++) {
            scenario_t s = {0};
            c6_ota_result_t r = run(&s, size, mode ? modern : old);
            assert(!r.error && r.contacted && r.activation_possible);
            assert(s.begins == 1 && s.written == size && s.ends == 1);
            assert(s.activates == mode && s.phase == C6_PHASE_RESTART);
            assert(s.writes == (size + C6_OTA_CHUNK - 1) / C6_OTA_CHUNK);
        }
    }
    scenario_t large = {0};
    c6_ota_result_t r = run(&large, sizeof(image), old);
    assert(!r.error && large.writes == 1536 && large.largest_chunk == 1024);

    scenario_t s = {0};
    untouched(&s, run(&s, 0, old));
    untouched(&s, run(&s, C6_OTA_MAX_IMAGE + 1u, old));
    untouched(&s, run(&s, 123, C6_VERSION(2, 2, 9)));
    untouched(&s, run(&s, 123, C6_OTA_TARGET));
    untouched(&s, c6_ota_transfer(NULL, 123, old, &ops, &s));
    untouched(&s, c6_ota_transfer(image, 123, old, NULL, &s));
    c6_ota_ops_t incomplete = ops;
    incomplete.begin = NULL;
    untouched(&s, c6_ota_transfer(image, 123, old, &incomplete, &s));
    incomplete = ops; incomplete.write = NULL;
    untouched(&s, c6_ota_transfer(image, 123, old, &incomplete, &s));
    incomplete = ops; incomplete.end = NULL;
    untouched(&s, c6_ota_transfer(image, 123, old, &incomplete, &s));
    incomplete = ops; incomplete.safe = NULL;
    untouched(&s, c6_ota_transfer(image, 123, old, &incomplete, &s));
    incomplete = ops; incomplete.progress = NULL;
    untouched(&s, c6_ota_transfer(image, 123, old, &incomplete, &s));
    incomplete = ops; incomplete.activate = NULL;
    untouched(&s, c6_ota_transfer(image, 123, modern, &incomplete, &s));
    s.expected_size = 123;
    r = c6_ota_transfer(image, 123, old, &incomplete, &s);
    assert(!r.error && s.ends == 1 && !s.activates);

    s = (scenario_t){.fail_begin = 1};
    r = run(&s, 2049, old);
    assert(r.error == 71 && r.contacted && !r.activation_possible);
    assert(s.begins == 1 && !s.writes && !s.ends && !s.activates);
    for (unsigned fail = 1; fail <= 3; fail++) {
        s = (scenario_t){.fail_write = fail};
        r = run(&s, 2049, old);
        assert(r.error == 72 && r.contacted && !r.activation_possible);
        assert(s.begins == 1 && s.writes == fail && !s.ends && !s.activates);
    }
    for (unsigned mode = 0; mode < 2; mode++) {
        s = (scenario_t){.fail_end = 1};
        r = run(&s, 123, mode ? modern : old);
        assert(r.error == 73 && r.contacted && r.activation_possible == !mode);
        assert(s.ends == 1 && !s.activates);
    }
    s = (scenario_t){.fail_activate = 1};
    r = run(&s, 123, modern);
    assert(r.error == 74 && r.contacted && r.activation_possible);
    assert(s.activates == 1 && s.ends == 1);

    /* Initial bus loss, after BEGIN, after every chunk, before END/ACTIVATE. */
    for (unsigned mode = 0; mode < 2; mode++) {
        for (unsigned stop = 1; stop <= (mode ? 6 : 5); stop++) {
            s = (scenario_t){.unsafe_at = stop};
            r = run(&s, 2049, mode ? modern : old);
            assert(r.error && s.checks == stop);
            if (stop == 1) untouched(&s, r);
            else assert(r.contacted && !r.activation_possible && s.begins == 1);
            assert(!s.activates);
            assert(s.ends == (stop == 6));
            assert(s.writes == (stop > 4 ? 3 : stop > 1 ? stop - 2 : 0));
        }
    }
    puts("OK: Actual C6 transfer: legacy/current activation, 1024-byte bounds, complete/partial transfer, every RPC failure and bus-loss boundary; no retry/END on partial; uncertain activation flagged");
    return 0;
}
