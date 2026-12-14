import pathlib
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[1] / 'kexts/NVRM'
src = (root / 'os-xnu2.cpp').read_text()
header = (root / 'nv-xnu.h').read_text()
def extract(text, begin, end):
    start = text.index(begin)
    return text[start:text.index(end, start)]

for token in ('r->a.pinMD = p->md;', 'kIOMemoryHostPhysicallyContiguous',
              'pte_array[i] = phys;', 'kIOMemoryMapperNone'):
    assert token in src, token
preamble = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <vector>
using NvU64 = unsigned long long;
using UInt64 = NvU64;
using UInt32 = unsigned;
using UInt8 = unsigned char;
using NvU8 = UInt8;
using NvU32 = UInt32;
using SInt32 = int;
using NvBool = bool;
using NV_STATUS = int;
using IOReturn = int;
using nv_dma_device_t = struct nv_dma_device;
#define NV_API_CALL
#define TRC ((void)0)
#define kprintf(...) ((void)0)
enum { NV_FALSE=0, NV_TRUE=1, NV_OK=0, NV_ERR_NO_MEMORY=1, NV_ERR_INVALID_ARGUMENT=2,
       NV_ERR_INVALID_STATE=3, NV_ERR_INVALID_ADDRESS=4, kIOReturnSuccess=0,
       PAGE_SHIFT=12, PAGE_SIZE=4096, PAGE_MASK=4095, kIODirectionOut=1 };
struct IOPCIDevice {
    bool parent;
    const void *getProperty(const char *) { return parent ? this : nullptr; }
};
using IOService = IOPCIDevice;
struct IOMapper {
    static IOMapper *gSystem, *device;
    static void checkForSystemMapper() {}
    int refs = 0;
    static IOMapper *copyMapperForDevice(IOPCIDevice *) { if (device) ++device->refs; return device; }
    void release() { assert(--refs == 0); }
};
IOMapper *IOMapper::gSystem, *IOMapper::device;
struct nv_state_t { void *handle; nv_dma_device_t *dma_dev; };
struct IOMemoryDescriptor {
    UInt64 size = 0x3000;
    int getDirection() { return 3; }
    UInt64 getLength() { return size; }
};
using IOBufferMemoryDescriptor = IOMemoryDescriptor;
static int commands, active, views, fault;
static IOMapper *used;
struct IOSubMemoryDescriptor: IOMemoryDescriptor {
    static IOSubMemoryDescriptor *withSubRange(IOMemoryDescriptor *md, UInt64 offset, UInt64 bytes, int dir) {
        assert(!offset && bytes <= md->size && (dir == 1 || dir == 3));
        if (fault == 5) return nullptr;
        auto *view = new IOSubMemoryDescriptor;
        ++views; view->size = bytes;
        return view;
    }
    void release() { --views; delete this; }
};
struct IODMACommand {
    struct Segment64 { UInt64 fIOVMAddr, fLength; };
    enum { OutputHost64, kMapped };
    static std::vector<Segment64> segments;
    size_t cursor = 0;
    bool live = false;
    static IODMACommand *withSpecification(int, UInt8 bits, UInt64 bytes, int, UInt64 max,
                                           UInt32 align, IOMapper *mapper, void *) {
        assert(bits && align == PAGE_SIZE && bytes == max && mapper);
        if (fault == 1) return nullptr;
        used = mapper; ++commands; return new IODMACommand;
    }
    int setMemoryDescriptor(IOMemoryDescriptor *md, bool prep) {
        assert(md && prep);
        if (fault == 2) return -1;
        ++active; live = true; return 0;
    }
    int gen64IOVMSegments(UInt64 *offset, Segment64 *seg, UInt32 *n) {
        assert(live && *n == 1);
        if (fault == 3 || cursor == segments.size()) return -1;
        *seg = segments[cursor++];
        if (fault != 4) *offset += seg->fLength;
        return 0;
    }
    int clearMemoryDescriptor(bool complete) {
        assert(complete);
        if (live) { --active; live = false; }
        return 0;
    }
    void release() { assert(!live); --commands; delete this; }
};
std::vector<IODMACommand::Segment64> IODMACommand::segments;
'''
body = extract(header, 'struct nv_dma_device {', 'extern "C" {')
body += extract(src, 'NvBool NV_API_CALL nv_requires_dma_remap', 'static nv_xnu_alloc *nv_xnu_live')
body += extract(src, 'static bool nv_dma_segments', '// What we shipped')
cases = r'''
int main() {
    IOMapper system, device;
    IOPCIDevice pci{false};
    nv_xnu_pci_slot slot{&pci,0,1,0,0,{&pci,64}};
    nv_state_t nv{&slot,nullptr};
    assert(!nv_requires_dma_remap(&nv) && !nv.dma_dev);
    IOMapper::gSystem = &system;
    assert(nv_requires_dma_remap(&nv) && nv.dma_dev);
    nv_set_dma_address_size(&nv, 47);
    assert(nv.dma_dev->bits == 47);
    IOMemoryDescriptor md;
    nv_xnu_alloc a{};
    a.md = &md; a.bytes = 3 * PAGE_SIZE;
    NvU64 cpu[] = {0x11000,0x12000,0x13000};
    a.ptes = cpu;
    auto run = [&](bool contig, bool ok, int fail = 0, bool ro = false) {
        fault = fail;
        void *priv = &a;
        NvU64 pages[4] = {cpu[0],cpu[1],cpu[2],0xbeef};
        int rc = nv_dma_map_alloc(nv.dma_dev,3,pages,contig,ro,&priv);
        assert((rc == NV_OK) == ok);
        assert(cpu[0] == 0x11000 && cpu[1] == 0x12000 && cpu[2] == 0x13000);
        assert(pages[3] == 0xbeef);
        if (ok) {
            assert(used == (pci.parent ? &device : &system));
            assert(pages[0] == 0x107800000ULL);
            assert(pages[1] == (contig ? cpu[1] : 0x107801000ULL));
            assert(pages[2] == (contig ? cpu[2] : 0x308800000ULL));
            assert(priv && priv != &a && active == 1 && commands == 1);
            assert(nv_dma_unmap_alloc(nv.dma_dev,3,pages,&priv) == NV_OK && !priv);
            assert(nv_dma_unmap_alloc(nv.dma_dev,3,pages,&priv) != NV_OK);
        } else { assert(priv == &a); }
        assert(!commands && !views && !active && !device.refs);
    };
    auto &s = IODMACommand::segments;
    s = {{0x107800000ULL,0x3000}};
    run(true,true);
    for (int i = 1; i <= 5; ++i) run(true,false,i,true);
    s = {{0x107800000ULL,0x1000},{0x107801000ULL,0x2000}};
    run(true,true);
    s = {{0x107800000ULL,0x2000},{0x308800000ULL,0x1000}};
    run(true,false);
    run(false,true);
    a.md = nullptr; a.pinMD = &md;
    pci.parent = true; IOMapper::device = &device;
    assert(nv_requires_dma_remap(&nv));
    run(false,true,0,true);
    IOMapper::gSystem = nullptr;
    assert(nv_requires_dma_remap(&nv));
    run(false,true);
    IOMapper::device = nullptr;
    run(false,false);
    pci.parent = false; IOMapper::gSystem = &system;
    for (auto seg : std::vector<IODMACommand::Segment64>{{0,0x3000},{0x1234,0x3000},{0x2000,0},
         {0x2000,0x4000},{0x2000,0x2fff},{(1ULL << 47)-4096,0x3000},{1ULL << 47,0x3000}}) {
        s = {seg}; run(true,false);
    }
    s = {{0x107800000ULL,0x3000}};
    a.bytes = 4096; run(true,false);
    a.bytes = 3 * PAGE_SIZE; a.pinMD = nullptr; run(true,false);
    puts("PASS system/device mapper, identity, DMA pages, pins, widths, failure cleanup and lifetime");
}
'''
with tempfile.TemporaryDirectory() as td:
    exe = pathlib.Path(td) / 'test'
    subprocess.run(['clang++', '-std=c++17', '-x', 'c++', '-', '-o', str(exe)],
                   input=preamble+body+cases, text=True, check=True)
    subprocess.run([str(exe)], check=True)
