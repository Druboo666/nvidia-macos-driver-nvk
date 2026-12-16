#ifndef NVMTL_SURFIN_LINEAR_H
#define NVMTL_SURFIN_LINEAR_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

static inline int nvmtl_surfin_linear_selected(const char *value, const char *process, int (*active)(void))
{
    if (!value) return 0;
    if (!strcmp(value, "1")) return 1;
    return !strcmp(value, "applevtd") && process && !strcmp(process, "WindowServer") && active && active();
}

static inline size_t nvmtl_surfin_linear_span(size_t available, size_t offset,
                                             size_t pitch, size_t width, size_t height)
{
    if (!width || !height || width > SIZE_MAX / 4 || offset > available ||
        ((offset | pitch) & 3u) || pitch < width * 4 || pitch / 4 > UINT32_MAX) return 0;
    const size_t row = width * 4;
    if (height - 1 > (SIZE_MAX - row) / pitch) return 0;
    const size_t bytes = (height - 1) * pitch + row;
    if (bytes <= (8u << 20) || bytes > (32u << 20) || bytes > available - offset) return 0;
    return bytes;
}

#endif
