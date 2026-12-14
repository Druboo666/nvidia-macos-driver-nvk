#ifndef NVMTL_WS_HOST_STREAM_H
#define NVMTL_WS_HOST_STREAM_H

#include <stdlib.h>
#include <stdint.h>
#include <string.h>

#if defined(__x86_64__)
#include <immintrin.h>
__attribute__((target("avx2")))
static inline void nvmtl_stream_host_bytes(unsigned char *destination, const unsigned char *source, size_t size)
{
    size_t pos = 0;
    for (; size - pos >= 128; pos += 128) {
        const __m256i a = _mm256_loadu_si256((const __m256i *)(source + pos));
        const __m256i b = _mm256_loadu_si256((const __m256i *)(source + pos + 32));
        const __m256i c = _mm256_loadu_si256((const __m256i *)(source + pos + 64));
        const __m256i d = _mm256_loadu_si256((const __m256i *)(source + pos + 96));
        _mm256_stream_si256((__m256i *)(destination + pos), a);
        _mm256_stream_si256((__m256i *)(destination + pos + 32), b);
        _mm256_stream_si256((__m256i *)(destination + pos + 64), c);
        _mm256_stream_si256((__m256i *)(destination + pos + 96), d);
    }
    for (; size - pos >= 32; pos += 32)
        _mm256_stream_si256((__m256i *)(destination + pos), _mm256_loadu_si256((const __m256i *)(source + pos)));
    _mm_sfence();
    if (pos < size) memcpy(destination + pos, source + pos, size - pos);
}
#endif

static inline int nvmtl_stream_host_input(void *destination, size_t capacity, const void *source, size_t size)
{
#if defined(__x86_64__)
    const uintptr_t d = (uintptr_t)destination, s = (uintptr_t)source;
    if (size < (1u << 20) || size > capacity || !s || !d || (d & 31) ||
        d > UINTPTR_MAX - size || s > UINTPTR_MAX - size || (d < s + size && s < d + size)) return 0;
    static int enabled = -1;
    int on = __atomic_load_n(&enabled, __ATOMIC_ACQUIRE);
    if (on < 0) {
        const char *selected = getenv("NVMTL_WS_STREAM_INPUT");
        const char *process = getprogname();
        on = selected && *selected && process && !strcmp(selected, process) && __builtin_cpu_supports("avx2");
        __atomic_store_n(&enabled, on, __ATOMIC_RELEASE);
    }
    if (!on) return 0;
    nvmtl_stream_host_bytes((unsigned char *)destination, (const unsigned char *)source, size);
    return 1;
#else
    (void)destination; (void)capacity; (void)source; (void)size;
    return 0;
#endif
}
#endif
