#ifndef NVMTL_VTD_DEFAULTS_H
#define NVMTL_VTD_DEFAULTS_H
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    unsigned available;
    unsigned configured;
    unsigned supplied;
} nvmtl_vtd_defaults;

static inline nvmtl_vtd_defaults nvmtl_vtd_automatic(const char *name, int readable, int service)
{
    static const char *const keys[] = {
        "NVMTL_P010_LINEAR_VRAM", "NVMTL_SURFIN_LINEAR_VRAM", "NVMTL_WS_AHEAD_THREAD",
        "NVMTL_WS_FOLLOWUP_SUBMIT", "NVMTL_WS_READY_BATCH", "NVMTL_WS_PEER_SCHEDULED",
        "NVMTL_WS_RESERVED_TAIL", "NVRM_EVENT_FENCE_SLEEP"
    };
    const unsigned count = sizeof keys / sizeof keys[0];
    const char suffix[] = "=applevtd";
    nvmtl_vtd_defaults policy = {0};
    if (!name || strcmp(name, "WindowServer") || !readable) return policy;
    policy.available = service == 1;
    for (unsigned i = 0; i < count; ++i)
        if (getenv(keys[i])) policy.configured |= 1u << i;
    if (!policy.available || policy.configured == (1u << count) - 1u) return policy;

    char record[3072];
    const char *existing = getenv("NVMTL_CONF_SET");
    size_t length = existing ? strnlen(existing, sizeof record) : 0;
    if (length >= sizeof record) return policy;
    if (length) memcpy(record, existing, length);
    size_t required = length;
    for (unsigned i = 0; i < count; ++i) {
        if (policy.configured & (1u << i)) continue;
        required += (required != 0) + strlen(keys[i]) + sizeof suffix - 1;
    }
    if (required >= sizeof record) return policy;
    for (unsigned i = 0; i < count; ++i) {
        if (policy.configured & (1u << i)) continue;
        if (setenv(keys[i], "applevtd", 0) != 0) continue;
        policy.supplied |= 1u << i;
        if (length) record[length++] = ';';
        size_t k = strlen(keys[i]);
        memcpy(record + length, keys[i], k);
        length += k;
        memcpy(record + length, suffix, sizeof suffix);
        length += sizeof suffix - 1;
    }
    if (policy.supplied && setenv("NVMTL_CONF_SET", record, 1) != 0) {
        for (unsigned i = 0; i < count; ++i)
            if (policy.supplied & (1u << i)) unsetenv(keys[i]);
        policy.supplied = 0;
    }
    return policy;
}
#endif
