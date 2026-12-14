import os
from pathlib import Path
import shutil
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
source = (root / "kexts/NVRM/NVRM.cpp").read_text(encoding="utf-8")
start = source.index("void NVRM::readBARs()")
end = source.index("\n}", start) + 2
harness = r"""
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
using UInt8 = unsigned char;
using UInt32 = unsigned;
using UInt64 = unsigned long long;
enum { NV_GPU_BAR_INDEX_REGS, NV_GPU_BAR_INDEX_FB, NV_GPU_BAR_INDEX_IMEM, NV_GPU_NUM_BARS };
constexpr unsigned kIOMemoryMapperNone = 0x800;
struct IODeviceMemory {
    UInt64 physical, dma, size;
    UInt64 getPhysicalAddress() { return dma; }
    UInt64 getPhysicalSegment(UInt64 offset, UInt64 *length, unsigned flags) {
        assert(offset == 0);
        if (length) *length = size;
        return flags & kIOMemoryMapperNone ? physical : dma;
    }
    UInt64 getLength() { return size; }
};
struct Device {
    IODeviceMemory memory[4] = {
        {0x81000000ULL, 0x107800000ULL, 0x1000000ULL},
        {0x7c00000000ULL, 0x108800000ULL, 0x200000000ULL},
        {0x7e00000000ULL, 0x308800000ULL, 0x2000000ULL},
        {0x4010000000ULL, 0x101000000ULL, 0x4000000ULL}
    };
    unsigned count = 4;
    UInt32 bar0 = 0x81000000;
    unsigned getDeviceMemoryCount() { return count; }
    IODeviceMemory *getDeviceMemoryWithIndex(unsigned idx) { return memory + idx; }
    UInt32 configRead32(unsigned offset) {
        const UInt32 cfg[] = {bar0, 0x0000000c, 0x7c, 0x0000000c, 0x7e, 0x5001};
        assert(offset >= 0x10 && offset <= 0x24 && !(offset & 3));
        return cfg[(offset - 0x10) / 4];
    }
};
struct nv_state_t {
    struct { unsigned offset; UInt64 cpu_address, size; } bars[NV_GPU_NUM_BARS];
};
struct NVRM {
    nv_state_t fNv;
    Device *fPCI;
    void readBARs();
    void setProperty(const char *key, const char *value) {
        assert(!std::strcmp(key, "nvrm-bars"));
        if (!fNv.bars[0].size && !fNv.bars[1].size && !fNv.bars[2].size) assert(!*value);
    }
};
#define LOG(...) ((void)0)
#define kprintf std::printf
__READ_BARS__
int main() {
    for (bool translated : {false, true}) {
        Device pci;
        if (!translated) for (auto &m : pci.memory) m.dma = m.physical;
        NVRM driver = {{}, &pci};
        driver.readBARs();
        const auto *bars = driver.fNv.bars;
        if (bars[0].cpu_address != 0x81000000 || bars[1].cpu_address != 0x7c00000000ULL ||
            bars[2].cpu_address != 0x7e00000000ULL) {
            std::fprintf(stderr, "BAR address mismatch (translated=%d)\n", translated);
            return 1;
        }
        assert(bars[0].offset == 0x10 && bars[0].size == 0x1000000);
        assert(bars[1].offset == 0x14 && bars[1].size == 0x200000000ULL);
        assert(bars[2].offset == 0x1c && bars[2].size == 0x2000000);
        pci.memory[1] = pci.memory[3];
        if (translated) pci.memory[1].dma = 0x7c00000000ULL;
        driver.readBARs();
        assert(bars[0].size && !bars[1].size && !bars[1].cpu_address && bars[2].size);
        pci.count = 1;
        pci.bar0 = 0;
        pci.memory[0].physical = 0;
        driver.readBARs();
        for (const auto &bar : driver.fNv.bars) assert(!bar.size && !bar.offset && !bar.cpu_address);
    }
}
""".replace("__READ_BARS__", source[start:end])

with tempfile.TemporaryDirectory(prefix="bar-applevtd-") as tmp:
    src = Path(tmp) / "test.cpp"
    exe = Path(tmp) / "test"
    src.write_text(harness, encoding="utf-8")
    cxx = os.environ.get("CXX") or shutil.which("clang++") or "c++"
    subprocess.run([cxx, "-std=c++17", "-Wall", "-Wextra", "-Werror", str(src), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
print("PASS: readBARs matches PCI addresses with identity and translated DMA and rejects stale apertures")
