#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <IOKit/IOKitLib.h>
#import <objc/message.h>
#include <dlfcn.h>
#include <assert.h>
#include <stdatomic.h>
#include <sys/mman.h>
#include <unistd.h>

static void finish(id<MTLCommandBuffer> command)
{
    [command commit];
    [command waitUntilCompleted];
    assert(command.status == MTLCommandBufferStatusCompleted && !command.error);
}

static void check(id<MTLDevice> device, id<MTLCommandQueue> queue, NSUInteger options,
                  unsigned mask, unsigned readable, unsigned unaligned)
{
    const size_t page = getpagesize(), bytes = page * 4, start = unaligned ? 17 : 0;
    const size_t length = bytes - start - (unaligned ? 7 : 0);
    uint8_t *base = mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    assert(base != MAP_FAILED);
    memset(base, 0x26, bytes);
    for (unsigned i = 0; i < readable; ++i)
        if (!(mask & (1u << i))) assert(!mprotect(base + page * i, page, PROT_READ));
    if (readable < 4) assert(!mprotect(base + page * readable, page * (4 - readable), PROT_NONE));
    __block atomic_uint released = 0;
    dispatch_semaphore_t dropped = dispatch_semaphore_create(0);
    @autoreleasepool {
        id<MTLBuffer> input = [device newBufferWithBytesNoCopy:base + start length:length
            options:options deallocator:^(void *p, NSUInteger n) {
                assert(p == base + start && n == length);
                assert(atomic_fetch_add(&released, 1) == 0);
                dispatch_semaphore_signal(dropped);
            }];
        id<MTLBuffer> output = [device newBufferWithLength:bytes options:MTLResourceStorageModeShared];
        assert(input && output && input.length == length && input.contents == base + start);
        const size_t extent = MIN(length, readable * page - start);
        for (unsigned turn = 0; turn < 2; ++turn) @autoreleasepool {
            uint8_t value = (uint8_t)(61 + turn);
            for (unsigned j = 0; j < readable; ++j) {
                if (!(mask & (1u << j))) continue;
                memset(base + page * j, value, page);
            }
            if (options == MTLResourceStorageModeManaged)
                [input didModifyRange:NSMakeRange(0, extent)];
            id<MTLCommandBuffer> command = [queue commandBuffer];
            id<MTLBlitCommandEncoder> copy = [command blitCommandEncoder];
            assert(command && copy);
            [copy copyFromBuffer:input sourceOffset:0 toBuffer:output destinationOffset:0 size:length];
            [copy endEncoding];
            finish(command);
            const uint8_t *seen = output.contents;
            assert(seen && !atomic_load(&released));
            for (size_t n = 0; n < length; ++n) {
                uint8_t expected = n >= extent ? 0 : mask & (1u << ((start + n) / page)) ? value : 0x26;
                assert(seen[n] == expected);
            }
        }
        id<MTLCommandBuffer> writer = [queue commandBuffer];
        id<MTLBlitCommandEncoder> fill = [writer blitCommandEncoder];
        assert(writer && fill);
        for (unsigned i = 0; i < readable; ++i) {
            if (!(mask & (1u << i))) continue;
            const size_t offset = i * page + 256;
            [fill fillBuffer:input range:NSMakeRange(offset, 256) value:0x72];
        }
        if (options == MTLResourceStorageModeManaged) [fill synchronizeResource:input];
        [fill endEncoding];
        finish(writer);
        for (size_t n = start; n < start + extent; ++n) {
            const unsigned writable = mask & (1u << (n / page));
            const uint8_t expected = !writable ? 0x26 : (n % page >= 256 + start && n % page < 512 + start) ? 0x72 : 62;
            if (base[n] != expected) fprintf(stderr,"storage=%lu mask=%u readable=%u offset=%u byte=%zu actual=%u expected=%u\n",
                (unsigned long)options, mask, readable, unaligned, n, base[n], expected);
            assert(base[n] == expected);
        }
    }
    assert(!dispatch_semaphore_wait(dropped,dispatch_time(DISPATCH_TIME_NOW,2 * NSEC_PER_SEC)));
    assert(atomic_load(&released) == 1);
    assert(!munmap(base,bytes));
}

int main(int argc, char **argv) { @autoreleasepool {
    assert(argc == 2 && argv[1][0] == '/');
    assert(dlopen(argv[1],RTLD_LOCAL | RTLD_NOW));
    io_service_t port = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("NVAccel"));
    if (!port) return 77;
    Class cls = NSClassFromString(@"NVMTLDevice");
    id<MTLDevice> device = ((id(*)(id,SEL,mach_port_t))objc_msgSend)([cls alloc], NSSelectorFromString(@"initWithAcceleratorPort:"), port);
    IOObjectRelease(port);
    assert(device);
    id<MTLCommandQueue> queue = [device newCommandQueue];
    assert(queue);
    unsigned count = 0;
    for (unsigned storage = 0; storage < 2; ++storage)
        for (unsigned bits = 0; bits < 16; ++bits)
            for (unsigned pages = 3; pages <= 4; ++pages)
                for (unsigned offset = 0; offset < 2; ++offset) {
                    check(device, queue, storage ? MTLResourceStorageModeManaged : MTLResourceStorageModeShared,
                          bits, pages, offset);
                    count++;
                }
    printf("PASS %u NoCopy cases on %s, two input generations, zero tail, bounded output and one release each\n",
           count, device.name.UTF8String);
    return 0;
} }
