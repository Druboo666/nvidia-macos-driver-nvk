#ifndef NVMTL_WS_GAP_H
#define NVMTL_WS_GAP_H
#include <stdint.h>
enum nvmtl_ws_gap_event {
    NVG_BIND = 1, NVG_IMPORT, NVG_IMPORTED, NVG_PASS, NVG_PREPARED, NVG_END, NVG_ENDED,
    NVG_COMMIT, NVG_COMMITTED, NVG_WAIT, NVG_SCHEDULED, NVG_UPLOAD, NVG_CREATE, NVG_CREATED
};
typedef struct {
    uint64_t end, span, cpu, peak, peakCpu, offset;
    unsigned from, to, events;
} nvmtl_ws_gap_record;
typedef struct {
    uint64_t bound, cpu, last, lastCpu;
    uint32_t sid, seed;
    unsigned phase, stable, counted;
    nvmtl_ws_gap_record record;
} nvmtl_ws_gap_state;
static inline void nvmtl_ws_gap_note(nvmtl_ws_gap_state *s, uint64_t now, uint64_t cpu, unsigned phase) {
    if (!s->bound) return;
    if (now < s->last || cpu < s->lastCpu || now - s->bound > 250000000 || cpu == UINT64_MAX) {
        *s = (nvmtl_ws_gap_state){0};
        return;
    }
    if (now - s->last > s->record.peak) {
        s->record.peak = now - s->last;
        s->record.peakCpu = cpu - s->lastCpu;
        s->record.offset = s->last - s->bound;
        s->record.from = s->phase;
        s->record.to = phase;
    }
    ++s->record.events;
    s->last = now;
    s->lastCpu = cpu;
    s->phase = phase;
}
static inline int nvmtl_ws_gap_observe(nvmtl_ws_gap_state *s, uint64_t now, uint64_t cpu,
                                       uint32_t sid, uint32_t seed, nvmtl_ws_gap_record *out) {
    if (!now || !sid || cpu == UINT64_MAX) {
        *s = (nvmtl_ws_gap_state){0};
        return 0;
    }
    nvmtl_ws_gap_note(s, now, cpu, NVG_BIND);
    if (s->bound && s->sid == sid && s->seed == seed) return 0;
    int emit = 0;
    if (s->bound) {
        const uint64_t span = now - s->bound;
        if (s->stable >= 3 && span <= 150000000 &&
            (span >= 24000000 || s->record.peak >= 13000000 || !(s->counted++ & 511u))) {
            *out = s->record;
            out->end = now;
            out->span = span;
            out->cpu = cpu - s->cpu;
            emit = 1;
        }
        if (span >= 10000000 && span <= 23000000) {
            if (s->stable < 3) ++s->stable;
        } else s->stable = 0;
    }
    s->record = (nvmtl_ws_gap_record){0};
    s->bound = s->last = now;
    s->cpu = s->lastCpu = cpu;
    s->phase = NVG_BIND;
    s->sid = sid;
    s->seed = seed;
    return emit;
}
#endif
