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
[[maybe_unused]] constexpr unsigned kIOMemoryMapperNone = 4;

struct PE_Video { UInt64 v_baseAddr; };
struct Platform {
    int getConsoleInfo(PE_Video *v) { v->v_baseAddr = 0; return 0; }
};
static Platform *getPlatform() { static Platform p; return &p; }
struct IODeviceMemory {
    UInt64 addr, length;
    UInt64 translated = 0;
    UInt64 getLength() const { return length; }
    UInt64 getPhysicalAddress() const { return translated ? translated : addr; }
    UInt64 getPhysicalSegment(unsigned, void *, unsigned flags) const { assert(flags == kIOMemoryMapperNone); return addr; }
};
struct OSObject {};
#define OSDynamicCast(type, value) static_cast<type *>(value)
struct PCI : OSObject {
    bool inactive = false;
    bool nullMemory = false;
    bool isInactive() const { return inactive; }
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
    IODeviceMemory *getDeviceMemoryWithIndex(unsigned i) { return nullMemory ? nullptr : &memory.at(i); }
    void setProperty(const char *key, UInt64 value, unsigned bits) {
        assert(bits == 64);
        numbers[key] = value;
    }
    void setProperty(const char *key, const char *value) { strings[key] = value; }
    void removeProperty(const char *key) { numbers.erase(key); strings.erase(key); }
};
using IOPCIDevice = PCI;
struct OSDictionary {
    int refs = 0;
    void release() { assert(refs == 1); --refs; }
};
struct OSIterator : OSDictionary {
    std::vector<PCI *> items;
    unsigned cursor = 0;
    bool valid = true;
    bool isValid() const { return valid; }
    OSObject *getNextObject() { return cursor < items.size() ? items[cursor++] : nullptr; }
};
static OSDictionary match;
static OSIterator devices;
static unsigned queries, failure;
struct IOService {
    static OSDictionary *serviceMatching(const char *name) {
        assert(!strcmp(name, "IOPCIDevice"));
        ++queries;
        if (failure == 1) return nullptr;
        ++match.refs;
        return &match;
    }
    static OSIterator *getMatchingServices(OSDictionary *m) {
        assert(m == &match && m->refs == 1);
        if (failure == 2) return nullptr;
        ++devices.refs;
        devices.cursor = 0;
        return &devices;
    }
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
        assert(pci.strings.at("nvrm-above-4g") == "yes");
        assert(pci.numbers.count("nvrm-bar1-addr") == !!actual);
        if (actual) assert(pci.numbers.at("nvrm-bar1-addr") == 0x7c00000000ULL);
        assert(!queries);
        if (state) {
            assert(pci.numbers.size() == 3u + !!actual && pci.strings.size() == 2);
            assert(pci.numbers.at("nvrm-bar1-firmware-mb") == original);
            assert(pci.numbers.at("nvrm-rebar-max-mb") == largest);
            assert(pci.strings.at("nvrm-rebar") == state);
        } else assert(pci.numbers.size() == 1u + !!actual && pci.strings.size() == 1);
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
    PCI other;
    gpu.fRebar = {};
    gpu.fNv = {};
    const UInt64 edge = 1ULL << 32;
    unsigned routes = 0;
    auto route = [&](UInt64 base, UInt64 bytes, const char *expected, bool address, bool scan) {
        gpu.fNv.bars[1] = {0x14,base,bytes};
        pci.numbers["nvrm-bar1-addr"] = 99;
        pci.strings["nvrm-above-4g"] = "old";
        const unsigned previous = queries;
        gpu.publishBarFacts();
        assert(queries == previous + scan && !devices.refs && !match.refs);
        if (expected) assert(pci.strings.at("nvrm-above-4g") == expected);
        else assert(!pci.strings.count("nvrm-above-4g"));
        assert(pci.numbers.count("nvrm-bar1-addr") == address);
        if (address) assert(pci.numbers.at("nvrm-bar1-addr") == base);
        assert(!pci.strings.count("nvrm-rebar"));
        assert(other.numbers.empty() && other.strings.empty());
        ++routes;
    };
    route(edge,0x1000,"yes",true,false);
    route(edge - 0x1000,0x1000,"no",true,true);
    route(0,0,nullptr,false,true);
    route(~0ULL,4096,nullptr,false,true);
    route(~0ULL - 31,64,nullptr,false,true);
    route(edge,0,nullptr,false,true);
    gpu.fNv.bars[2] = {0x1c,edge,0x4000};
    route(0,0,"yes",false,false);
    gpu.fNv.bars[2] = {};
    devices.items = {&other};
    other.memory = {{0x80000000,0x4000,edge}};
    route(0x90000000,0x10000000,"no",true,true);
    other.memory = {{edge,0x4000,0x80000000}};
    route(0x90000000,0x10000000,"yes",true,true);
    other.inactive = true;
    route(0x90000000,0x10000000,"no",true,true);
    other.inactive = false;
    other.nullMemory = true;
    route(0x90000000,0x10000000,nullptr,true,true);
    other.nullMemory = false;
    other.memory = {{0,4096}};
    route(0x90000000,0x10000000,nullptr,true,true);
    other.memory.push_back({edge,4096});
    route(0x90000000,0x10000000,"yes",true,true);
    other.memory.clear();
    devices.valid = false;
    route(0x90000000,0x10000000,nullptr,true,true);
    devices.valid = true;
    failure = 1;
    route(0x90000000,0x10000000,nullptr,true,true);
    failure = 2;
    route(0x90000000,0x10000000,nullptr,true,true);
    std::printf("PASS %u address and Above 4G observations, translated addresses and cleanup\n",routes);
    std::printf("PASS %u BAR1 observations, property presence, values and 64-bit widths\n",cases);
}
