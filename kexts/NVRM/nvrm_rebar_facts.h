#ifndef NVRM_REBAR_FACTS_H
#define NVRM_REBAR_FACTS_H

struct NvrmRebarFacts {
    enum Status { Unreadable, Absent, Present } status;
    unsigned long long firmwareBytes;
    unsigned long long maximumMiB;
};

static inline NvrmRebarFacts nvrmRebarEntry(unsigned control, unsigned capability)
{
    if ((control & 7u) != 1 || capability == 0xffffffffu) return {};
    const unsigned current = (control >> 8) & 0x3fu;
    const unsigned long long sizes = (capability >> 4) |
        (static_cast<unsigned long long>(control >> 16) << 28);
    if (current >= 44 || !(sizes & (1ULL << current))) return {};
    const unsigned highest = 63u - static_cast<unsigned>(__builtin_clzll(sizes));
    return { NvrmRebarFacts::Present, 1ULL << (20 + current), 1ULL << highest };
}

#endif
