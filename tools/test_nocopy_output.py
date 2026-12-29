from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
contract = (root / "plugin/NVMTLDevice_contract.m").read_text()
objects = (root / "plugin/NVMTLObjects.m").read_text()


def extract(source, name):
    i = source.index("static size_t " + name + "(")
    return source[i:source.index("\n}", i) + 2]


# A VRAM working copy stores the GPU's bytes straight into the caller's pages (nvmtl_shared_wc.h), without looking at their
# protection, so it may only be given to a range that is readable and writable from end to end.
working = contract.index("b->_hostPtr = a0; b->_hostLen = (size_t)a1; b->_swc = s;")
gate = contract.rindex("if (sm == MTLStorageModeManaged", 0, working)
assert "readable == (size_t)a1 && !writeRanges) {" in contract[gate:contract.index("\n", gate)]
assert contract.count("b->_swc = s;") == 1 and "_hostPtr = " not in objects
assert objects.count("nvmtl_host_copy_back(b, b->_b.map, b->_b.size)") == 1
assert "memcpy(b->_hostPtr, b->_" not in objects
program = r'''
#import <Foundation/Foundation.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <sys/mman.h>
#include <unistd.h>
#include <assert.h>
#include <string.h>
@interface NVMTLBuffer : NSObject {
@public
    void *_hostPtr;
    size_t _hostLen;
    NSData *_hostWriteRanges;
}
@end
@implementation NVMTLBuffer @end
''' + extract(contract, "nvmtl_readable_extent") + "\n" + extract(objects, "nvmtl_host_copy_back") + r'''
int main(void) { @autoreleasepool {
    const size_t pg = getpagesize();
    unsigned cases = 0;
    uint8_t *mem = mmap(NULL, pg * 6, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    assert(mem != MAP_FAILED);
    uint8_t *src = malloc(pg * 6);
    assert(src);
    memset(src, 0x99, pg * 6);
    for (unsigned mask = 0; mask < 32; ++mask) for (unsigned cut = 0; cut <= 5; ++cut)
    for (unsigned offset = 0; offset < 2; ++offset) for (unsigned shortCopy = 0; shortCopy < 2; ++shortCopy)
    @autoreleasepool {
        assert(!mprotect(mem, pg * 6, PROT_READ | PROT_WRITE));
        memset(mem, 0x38, pg * 6);
        for (unsigned i = 0; i < 5; ++i)
            if (!(mask & (1u << i))) assert(!mprotect(mem + i * pg, pg, PROT_READ));
        assert(!mprotect(mem + cut * pg, pg, PROT_NONE));
        const size_t begin = offset ? pg - 17 : 0;
        const size_t length = 5 * pg - begin - (offset ? 5 : 0);
        const size_t stop = cut * pg;
        size_t available = shortCopy ? (pg + 51) : length;
        NSData *ranges = nil;
        const size_t extent = nvmtl_readable_extent(mem + begin, length, &ranges);
        assert(extent == (!cut ? 0 : MIN(length, stop - begin)));
        NVMTLBuffer *b = [NVMTLBuffer new];
        b->_hostPtr = mem + begin;
        b->_hostLen = extent;
        b->_hostWriteRanges = ranges;
        size_t count = nvmtl_host_copy_back(b, src, available);
        assert(!mprotect(mem, pg * 6, PROT_READ | PROT_WRITE));
        size_t expected = 0;
        for (size_t k = 0; k < pg * 6; ++k) {
            const BOOL writable = (mask & (1u << (k / pg))) && k >= begin && k < begin + MIN(available,extent);
            assert(mem[k] == (writable ? 0x99 : 0x38));
            expected += writable;
        }
        assert(count == expected);
        if (extent && (mask & ((1u << cut) - 1)) == ((1u << cut) - 1)) assert(!ranges);
        if (extent && !(mask & ((1u << cut) - 1))) assert(ranges && !ranges.length && count == 0);
        ++cases;
    }
    assert(!munmap(mem, pg * 6));
    free(src);
    printf("PASS %u host protection combinations, holes, partial ranges and exact byte counts\n", cases);
} }
'''
with tempfile.TemporaryDirectory() as tmp:
    d = Path(tmp)
    p = d / "host.m"
    p.write_text(program)
    subprocess.run(["clang", "-fobjc-arc", "-O2", "-Wall", "-Wextra", "-Werror", "-framework", "Foundation",
                    "-fsanitize=address,undefined", "-fno-sanitize-recover=all", str(p), "-o", str(d / "test")], check=True)
    subprocess.run([str(d / "test")], check=True, timeout=20)
