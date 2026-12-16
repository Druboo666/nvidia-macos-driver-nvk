#ifndef NVMTL_P010_LINEAR_H
#define NVMTL_P010_LINEAR_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define NVMTL_P010_LINEAR_CAP (32u << 20)

static inline int nvmtl_p010_linear_enabled(const char *setting, const char *process,
                                             int (*vtd_active)(void))
{
    if (!setting) return 0;
    if (!strcmp(setting, "1")) return 1;
    return !strcmp(setting, "applevtd") && process && !strcmp(process, "WindowServer") &&
           vtd_active && vtd_active();
}

static inline size_t nvmtl_p010_linear_bytes(size_t available, uint64_t y, size_t y_bytes,
                                             uint64_t uv, size_t uv_bytes)
{
    if (!y_bytes || !uv_bytes || ((y | uv | y_bytes | uv_bytes) & 3u)) return 0;
    if (y > available || y_bytes > available - y || uv < y + y_bytes ||
        uv > available || uv_bytes > available - uv) return 0;
    if (y_bytes > NVMTL_P010_LINEAR_CAP || uv_bytes > NVMTL_P010_LINEAR_CAP - y_bytes) return 0;
    const size_t bytes = y_bytes + uv_bytes;
    return bytes >= (8u << 20) ? bytes : 0;
}

#endif
