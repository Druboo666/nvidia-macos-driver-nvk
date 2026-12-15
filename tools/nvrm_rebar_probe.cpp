#include <cassert>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include "nvrm_aspm.h"
#include "nvrm_rebar_facts.h"

using UInt8 = unsigned char;
using UInt32 = unsigned int;
using UInt64 = unsigned long long;
constexpr unsigned NV_GPU_BAR_INDEX_REGS = 0, NV_GPU_BAR_INDEX_FB = 1, NV_GPU_BAR_INDEX_IMEM = 2;
constexpr unsigned NV_GPU_NUM_BARS = 3, kIOReturnSuccess = 0;
[[maybe_unused]] constexpr unsigned kIOMemoryMapperNone = 0;

struct PE_Video { UInt64 v_baseAddr; };
struct Platform {
    int getConsoleInfo(PE_Video *v) { v->v_baseAddr = 0; return 0; }
};
static Platform *getPlatform() { static Platform p; return &p; }
struct IODeviceMemory {
    UInt64 addr, length;
    UInt64 getLength() const { return length; }
    UInt64 getPhysicalAddress() const { return addr; }
    UInt64 getPhysicalSegment(unsigned, void *, unsigned) const { return addr; }
};
struct PCI {
    std::map<unsigned, unsigned> config;
    std::vector<unsigned> reads;
    std::map<std::string, UInt64> numbers;
    std::map<std::string, std::string> strings;
    std::vector<IODeviceMemory> memory;
    bool unstable = false;
    unsigned extendedConfigRead32(unsigned off) {
        bool change = unstable && !reads.empty() && reads.back() == off;
        reads.push_back(off);
        auto found = config.find(off);
        return found == config.end() ? ~0u : found->second ^ (change ? 0x100 : 0);
    }
    unsigned configRead32(unsigned off) {
        if (off == 0x10) return 0x90000000;
        if (off == 0x14) return 0x0000000c;
        if (off == 0x18) return 0x7c;
        if (off == 0x1c) return 0x0000000c;
        if (off == 0x20) return 0x5b;
        return 0;
    }
    unsigned getDeviceMemoryCount() { return static_cast<unsigned>(memory.size()); }
    IODeviceMemory *getDeviceMemoryWithIndex(unsigned i) { return &memory.at(i); }
    void setProperty(const char *key, UInt64 value, unsigned bits) {
        assert(bits == 64);
        numbers[key] = value;
    }
    void setProperty(const char *key, const char *value) { strings[key] = value; }
    void removeProperty(const char *key) { numbers.erase(key); strings.erase(key); }
};
struct nv_state_t {
    struct { UInt8 offset; UInt64 cpu_address, size; } bars[NV_GPU_NUM_BARS];
};
struct NVRM {
    PCI *fPCI;
    nv_state_t fNv = {};
    NvrmRebarFacts fRebar = {};
    UInt64 requested = 0;
    UInt32 observedControl = 0;
    bool smallBar = false;
    bool placeLargeBar1();
    void readBARs();
    void publishBarFacts();
    void setProperty(const char *key, const char *value) {
        assert(!strcmp(key, "nvrm-bars") && strstr(value, "bar0@0x10:"));
    }
};
#define LOG(...) ((void)0)
#define kprintf(...) ((void)0)
#include "bar_production.inc"

using Config = std::map<unsigned, unsigned>;
static Config entry(unsigned exponent, UInt64 mask, unsigned index = 1) {
    return {{0x100,0x22010001},{0x220,0x00010015},{0x224,static_cast<unsigned>(mask << 4)},
            {0x228,static_cast<unsigned>((mask >> 28) << 16) | (exponent << 8) | 0x20u | index}};
}

int main() {
    PCI pci;
    NVRM gpu{&pci};
    unsigned cases = 0;
    auto check = [&](const Config &data, UInt64 actual, UInt64 original, UInt64 largest,
                     const char *state, bool small = false, bool unstable = false) {
        pci.config = data;
        pci.reads.clear();
        pci.unstable = unstable;
        pci.numbers["nvrm-bar1-firmware-mb"] = 555;
        pci.numbers["nvrm-rebar-max-mb"] = 555;
        pci.strings["nvrm-rebar"] = "stale";
        pci.memory = {{0x5b00000000ULL,32ULL << 20},{0x90000000,16ULL << 20}};
        if (actual) pci.memory.push_back({0x7c00000000ULL,actual << 20});
        gpu.requested = 0;
        gpu.smallBar = small;
        gpu.placeLargeBar1();
        if (data.count(0x228) && ((data.at(0x228) >> 5) & 7) == 1 && (data.at(0x228) & 7) == 1)
            assert((pci.reads == std::vector<unsigned>{0x100,0x220,0x228,0x228,0x224}));
        auto observations = pci.reads;
        pci.config.clear();
        gpu.readBARs();
        gpu.publishBarFacts();
        assert(observations == pci.reads);
        assert(pci.numbers.at("nvrm-bar1-mb") == actual);
        if (state) {
            assert(pci.numbers.size() == 3 && pci.strings.size() == 1);
            assert(pci.numbers.at("nvrm-bar1-firmware-mb") == original);
            assert(pci.numbers.at("nvrm-rebar-max-mb") == largest);
            assert(pci.strings.at("nvrm-rebar") == state);
        } else assert(pci.numbers.size() == 1 && pci.strings.empty());
        ++cases;
    };
    check({{0x100,0xbb010001},{0xbb0,0x10015},{0xbb4,0x7fc00},{0xbb8,0x621}},8192,64,16384,"off");
    assert((pci.reads == std::vector<unsigned>{0x100,0xbb0,0xbb8,0xbb8,0xbb4}));
    check(entry(6,0x7fc0),8192,64,16384,"off");
    assert(gpu.requested == (8192ULL << 20));
    assert(gpu.observedControl == 0x621);
    check(entry(6,0x7fc0),64,64,16384,"off");
    assert(gpu.requested == (8192ULL << 20));
    check(entry(6,0x7fc0),0,64,16384,"off");
    check(entry(8,0x1c0),256,256,256,"off");
    check(entry(6,0x1c0),256,64,256,"off");
    check(entry(8,0x7fc0),8192,256,16384,"off");
    check(entry(9,0x3c0),512,512,512,"on");
    check(entry(13,0x7fc0),8192,8192,16384,"on");
    check(entry(14,0x7fc0),256,16384,16384,"on",true);
    assert(gpu.requested == (256ULL << 20));
    check(entry(6,(1ULL << 14) | (1ULL << 6)),64,64,16384,"off");
    check({{0x100,0x00010001}},256,0,0,"none");
    check({{0x100,0}},256,0,0,"none");
    check(entry(8,0x100,3),256,0,0,"none");
    check({{0x100,0x00010015},{0x108,0x00000840},{0x10c,0x7fc00},{0x110,0x601}},8192,64,16384,"off");
    check({},256,0,0,nullptr);
    check({{0x100,0x18010001},{0x180,0}},256,0,0,nullptr);
    check({{0x100,0x10010001}},256,0,0,nullptr);
    assert(pci.reads.size()==64);
    check({{0x100,0x00010015},{0x108,0}},256,0,0,nullptr);
    check({{0x100,0x00010015},{0x108,~0u}},256,0,0,nullptr);
    check({{0x100,0x00010015},{0x108,0x821},{0x104,~0u}},256,0,0,nullptr);
    check({{0x100,0x00010015},{0x108,0x841},{0x104,0x1000},{0x110,0x801},{0x10c,0x1000}},256,0,0,nullptr);
    check({{0x100,0x10015},{0x108,0x840},{0x110,0x800}},256,0,0,nullptr);
    check({{0x100,0x00010015},{0x108,0x8e1},{0x104,0x1000}},256,0,0,nullptr);
    check({{0x100,0xff810001},{0xff8,0x10015},{0x1000,0x821},{0xffc,0x1000}},256,0,0,nullptr);
    check({{0x100,0x10110001},{0x101,0x10001}},256,0,0,nullptr);
    check(entry(8,0),256,0,0,nullptr);
    check(entry(8,0x40),256,0,0,nullptr);
    check(entry(44,0x100),256,0,0,nullptr);
    check(entry(63,0x100),256,0,0,nullptr);
    check(entry(8,(1ULL << 35) | 0x100),256,256,1ULL << 35,"off");
    check(entry(8,0xfffffffu),256,256,1ULL << 27,"off");
    check(entry(8,0x7fc0),256,0,0,nullptr,false,true);
    for (unsigned k=0; k<44; k++) {
        const UInt64 maximum=1ULL << k;
        check(entry(k,maximum),64,maximum,maximum,k>8?"on":"off");
    }
    std::printf("PASS %u BAR1 observations, property presence, values and 64-bit widths\n",cases);
}
