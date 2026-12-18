#ifndef NVMTL_P010_SUBMIT_TRACE_H
#define NVMTL_P010_SUBMIT_TRACE_H

#include <stdbool.h>
#include <stdint.h>

static inline bool nvmtl_p010_trace_record(uint64_t *state, uint64_t bound)
{
    if (!bound || bound == UINT64_MAX) return false;
    uint64_t expected = __atomic_load_n(state, __ATOMIC_RELAXED);
    while (expected != UINT64_MAX && (!expected || bound < expected)) {
        if (__atomic_compare_exchange_n(state, &expected, bound, false,
                                        __ATOMIC_RELAXED, __ATOMIC_RELAXED)) return true;
    }
    return false;
}

static inline bool nvmtl_p010_trace_has_bind(const uint64_t *state)
{
    const uint64_t bound = __atomic_load_n(state, __ATOMIC_RELAXED);
    return bound && bound != UINT64_MAX;
}

static inline uint64_t nvmtl_p010_trace_consume(uint64_t *state, uint64_t entry)
{
    const uint64_t bound = __atomic_exchange_n(state, UINT64_MAX, __ATOMIC_RELAXED);
    return bound != UINT64_MAX && bound <= entry ? bound : 0;
}
#endif
