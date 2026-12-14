#ifndef NVMTL_SURFIN_COPY_H
#define NVMTL_SURFIN_COPY_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#if defined(__x86_64__)
#include <immintrin.h>

__attribute__((target("avx2")))
static inline void nvmtl_surfin_stream_rows_avx2(void *destination, const void *source,
                                                  size_t pitch, size_t tight, size_t rows)
{
    _mm_mfence();
    for (size_t row = 0; row < rows; ++row) {
        uint8_t *dst = (uint8_t *)destination + row * tight;
        const uint8_t *src = (const uint8_t *)source + row * pitch;
        size_t offset = 0;
        for (; tight - offset >= 32; offset += 32) {
            const __m256i value = _mm256_stream_load_si256((const __m256i *)(src + offset));
            _mm256_stream_si256((__m256i *)(dst + offset), value);
        }
        if (offset < tight) memcpy(dst + offset, src + offset, tight - offset);
    }
    _mm_mfence();
}
#endif

static inline int nvmtl_surfin_stream_rows(void *destination, const void *source,
                                            size_t pitch, size_t tight, size_t rows)
{
    if (!destination || !source || !pitch || !tight || !rows || tight > pitch) return 0;
    if (tight > SIZE_MAX / rows || rows - 1 > (SIZE_MAX - tight) / pitch) return 0;

    const size_t dst_bytes = tight * rows;
    const size_t src_bytes = (rows - 1) * pitch + tight;
    const uintptr_t dst_address = (uintptr_t)destination;
    const uintptr_t src_address = (uintptr_t)source;
    if (dst_bytes < 256u * 1024u || dst_address > UINTPTR_MAX - dst_bytes ||
        src_address > UINTPTR_MAX - src_bytes || (dst_address & 31u) || (src_address & 31u)) return 0;
    if (rows > 1 && ((tight & 31u) || (pitch & 31u))) return 0;

#if defined(__x86_64__)
    if (!__builtin_cpu_supports("avx2")) return 0;
    nvmtl_surfin_stream_rows_avx2(destination, source, pitch, tight, rows);
    return 1;
#else
    return 0;
#endif
}

#endif
