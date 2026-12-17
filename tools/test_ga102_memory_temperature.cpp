#include "../kexts/NVRM/accel/nvaccel_vram_temperature.h"
#include <cassert>
#include <cstdio>

int main()
{
    static_assert(sizeof(unsigned) == 4, "32-bit register");
    for (unsigned id = 0; id < 65536; ++id) {
        assert(nvGA102MemorySupported(0x10de, id) == (id == 0x2206));
        assert(!nvGA102MemorySupported(0x1002, id));
    }
    for (unsigned v = 0; v < 4096; ++v) {
        const unsigned c = v / 32;
        const unsigned expected = c && c <= 125 ? c : 0;
        assert(nvGA102MemoryCelsius(v) == expected);
        assert(nvGA102MemoryCelsius(v | 0x800f0000) == expected);
    }
    assert(!nvGA102MemoryCelsius(0xffffffff));
    assert(!nvGA102MemoryCelsius(0xbadf0800));
    unsigned reads = 0;
    auto read = [&](unsigned offset) {
        assert(offset == 0xe2a8);
        ++reads;
        return 0x10000000u | (72u << 5);
    };
    for (unsigned len = 0; len < 0xe2ac; ++len)
        assert(!nvReadMemoryTemperature(true, true, len, read));
    assert(!nvReadMemoryTemperature(true, false, 1u << 24, read));
    assert(!nvReadMemoryTemperature(false, true, 1u << 24, read));
    assert(reads == 0);
    assert(nvReadMemoryTemperature(true, true, 0xe2ac, read) == 72);
    assert(nvReadMemoryTemperature(true, true, 1u << 24, read) == 72);
    assert(reads == 2);
    puts("PASS GA102 allowlist, 4096 field values, invalid bus replies, BAR0 bounds and access count");
}
