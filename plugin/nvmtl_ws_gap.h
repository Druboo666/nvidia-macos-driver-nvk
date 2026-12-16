#ifndef NVMTL_WS_GAP_H
#define NVMTL_WS_GAP_H
#include <stdint.h>
enum nvmtl_ws_gap_event {
    NVG_BIND = 1, NVG_IMPORT, NVG_IMPORTED, NVG_PASS, NVG_PREPARED, NVG_END, NVG_ENDED,
    NVG_COMMIT, NVG_COMMITTED, NVG_WAIT, NVG_SCHEDULED, NVG_UPLOAD, NVG_CREATE, NVG_CREATED,
    NVG_LOCKING, NVG_LOCKED, NVG_READ, NVG_PLANES, NVG_GENERATION, NVG_ROWS,
    NVG_MARKER, NVG_MAP, NVG_WARM, NVG_COLD, NVG_LEASE, NVG_SOURCE, NVG_SNAPSHOT,
    NVG_STAGE, NVG_BEGIN, NVG_RECORD, NVG_TRACK, NVG_MUTEX, NVG_SUBMIT,
    NVG_QUEUE, NVG_ACCEPTED, NVG_RELEASED, NVG_PUBLISH, NVG_NOTIFIED
};
typedef struct {
    uint64_t start, cpuStart, peak, peakCpu, offset;
    unsigned from, to, path;
} nvmtl_ws_upload_gap;
typedef struct {
    uint64_t start, startCPU, peak, peakCPU, offset;
    unsigned depth;
} nvmtl_ws_call_gap;

static inline void nvmtl_ws_gap_enter(nvmtl_ws_call_gap *c, uint64_t now, uint64_t cpu) {
    if (!c->depth++) {
        c->start = now;
        c->startCPU = cpu;
    }
}

static inline void nvmtl_ws_gap_exit(nvmtl_ws_call_gap *c, uint64_t now, uint64_t cpu, uint64_t origin) {
    if (!c->depth || --c->depth || c->start < origin || c->start > now || c->startCPU > cpu) return;
    if (now - c->start > c->peak) {
        c->peak = now - c->start;
        c->peakCPU = cpu - c->startCPU;
        c->offset = c->start - origin;
    }
}
typedef struct {
    uint64_t end, span, cpu, peak, peakCpu, offset;
    unsigned from, to, events;
    nvmtl_ws_upload_gap upload;
    nvmtl_ws_call_gap commit, schedule;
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
    switch (phase) {
    case NVG_COMMIT: nvmtl_ws_gap_enter(&s->record.commit, now, cpu); break;
    case NVG_COMMITTED: nvmtl_ws_gap_exit(&s->record.commit, now, cpu, s->bound); break;
    case NVG_WAIT: nvmtl_ws_gap_enter(&s->record.schedule, now, cpu); break;
    case NVG_SCHEDULED: nvmtl_ws_gap_exit(&s->record.schedule, now, cpu, s->bound); break;
    default: break;
    }
    nvmtl_ws_upload_gap *u = &s->record.upload;
    if (phase == NVG_UPLOAD) {
        *u = (nvmtl_ws_upload_gap){ .start = now, .cpuStart = cpu };
    } else if (u->start) {
        if (phase != NVG_BIND && (phase < NVG_LOCKING || phase > NVG_NOTIFIED)) {
            *u = (nvmtl_ws_upload_gap){0};
        } else {
            if (phase == NVG_WARM) u->path |= 1u;
            if (phase == NVG_COLD) u->path |= 2u;
            if (phase == NVG_SOURCE) u->path |= 4u;
            if (phase == NVG_SNAPSHOT) u->path |= 8u;
            if (now - s->last > u->peak) {
                u->peak = now - s->last;
                u->peakCpu = cpu - s->lastCpu;
                u->offset = s->last - u->start;
                u->from = s->phase;
                u->to = phase;
            }
        }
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
    if (s->bound && s->sid == sid && s->seed == seed) {
        s->record.upload = (nvmtl_ws_upload_gap){0};
        return 0;
    }
    int emit = 0;
    if (s->bound) {
        const uint64_t span = now - s->bound;
        if (s->stable >= 3 && span <= 150000000 &&
            (span >= 24000000 || s->record.peak >= 13000000 ||
             s->record.commit.peak >= 4000000 || s->record.schedule.peak >= 4000000 ||
             (s->record.upload.start && now - s->record.upload.start >= 1500000) ||
             !(s->counted++ & 511u))) {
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
