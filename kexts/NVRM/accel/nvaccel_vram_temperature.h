#pragma once

static constexpr unsigned kNvGA102MemoryTemperature = 0xe2a8;

static inline bool nvGA102MemorySupported(unsigned vendor, unsigned device)
{
    return vendor == 0x10de && device == 0x2206;
}

static inline unsigned nvGA102MemoryCelsius(unsigned raw)
{
    if (raw == ~0u || (raw & 0xfff00000u) == 0xbad00000u) return 0;
    const unsigned celsius = (raw & 0xfffu) >> 5;
    return celsius >= 1 && celsius <= 125 ? celsius : 0;
}

template <typename Read>
static inline unsigned nvReadMemoryTemperature(bool supported, bool active, unsigned long long length, Read read)
{
    if (!supported || !active || length < kNvGA102MemoryTemperature + sizeof(unsigned)) return 0;
    return nvGA102MemoryCelsius(read(kNvGA102MemoryTemperature));
}
