#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <IOKit/IOKitLib.h>
#import <objc/message.h>
#include <assert.h>
#include <dlfcn.h>
#include <pthread/qos.h>
#include <stdatomic.h>
#include <sys/resource.h>
#include <time.h>

@protocol Submitted <MTLCommandBuffer>
- (BOOL)commitAndWaitUntilSubmitted;
@end

static uint64_t now(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }

static uint64_t cpu(void) {
    struct rusage u;
    assert(!getrusage(RUSAGE_SELF, &u));
    return (u.ru_utime.tv_sec + u.ru_stime.tv_sec) * UINT64_C(1000000) +
           u.ru_utime.tv_usec + u.ru_stime.tv_usec;
}

static id<Submitted> fill(id<MTLCommandQueue> queue, id<MTLBuffer> buffer, size_t start, uint8_t value) {
    id<MTLCommandBuffer> cb = [queue commandBuffer];
    id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
    [blit fillBuffer:buffer range:NSMakeRange(start, buffer.length - start) value:value];
    [blit endEncoding];
    return (id<Submitted>)cb;
}

static void validate(id<MTLBuffer> buf, uint8_t first, uint8_t second) {
    const uint8_t *bytes = buf.contents;
    assert(bytes);
    for (size_t i = 0; i < buf.length; ++i)
        assert(bytes[i] == (i < buf.length / 2 ? first : second));
}

int main(int argc, char **argv) { @autoreleasepool {
    if (argc != 3 || argv[1][0] != '/') return 2;
    const unsigned n = (unsigned)strtoul(argv[2], NULL, 10);
    if (n < 10 || n > 5000) return 2;
    assert(!pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0));
    if (!dlopen(argv[1], RTLD_NOW | RTLD_LOCAL)) { fprintf(stderr, "%s\n", dlerror()); return 2; }
    io_service_t svc = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("NVAccel"));
    if (!svc) return 77;
    Class cls = NSClassFromString(@"NVMTLDevice");
    id<MTLDevice> d = ((id(*)(id,SEL,mach_port_t))objc_msgSend)(
        [cls alloc], NSSelectorFromString(@"initWithAcceleratorPort:"), svc);
    IOObjectRelease(svc);
    if (!d) return 77;
    fprintf(stderr, "GPU %s\n", d.name.UTF8String);
    id<MTLCommandQueue> qa = [d newCommandQueue], qb = [d newCommandQueue];
    id<MTLBuffer> a = [d newBufferWithLength:65536 options:MTLResourceStorageModeShared];
    id<MTLBuffer> b = [d newBufferWithLength:65536 options:MTLResourceStorageModeShared];
    assert(a && b && qa && qb);
    puts("i,first_ns,queued_ns,tail_ns,drain_ns");
    uint64_t t0 = 0, c0 = 0;
    for (unsigned i = 0; i < n + 32; ++i) @autoreleasepool {
        if (i == 32) { c0 = cpu(); t0 = now(); }
        uint8_t v = (uint8_t)(i * 41);
        id<Submitted> one = fill(qa, a, 0, v);
        id<Submitted> two = fill(qb, b, 0, v + 11);
        id<Submitted> three = fill(qb, b, b.length / 2, v + 22);
        id<Submitted> four = fill(qa, a, a.length / 2, v + 33);
        __block atomic_uint mask = 0;
        [three addScheduledHandler:^(id<MTLCommandBuffer> cb) { atomic_fetch_or(&mask, 1u); }];
        [four addScheduledHandler:^(id<MTLCommandBuffer> cb) { atomic_fetch_or(&mask, 2u); }];
        const uint64_t begin = now();
        assert([one commitAndWaitUntilSubmitted]);
        [two commit];
        const uint64_t pair = now();
        assert([three commitAndWaitUntilSubmitted]);
        const uint64_t tail = now();
        assert(atomic_load(&mask) & 1u);
        assert([four commitAndWaitUntilSubmitted]);
        const uint64_t end = now();
        assert(atomic_load(&mask) == 3u);
        for (id<MTLCommandBuffer> cb in @[one, two, three, four]) {
            [cb waitUntilCompleted];
            assert(!cb.error && cb.status == MTLCommandBufferStatusCompleted);
        }
        const uint64_t finish = now();
        validate(a, v, v + 33);
        validate(b, v + 11, v + 22);
        if (i >= 32) printf("%u,%llu,%llu,%llu,%llu\n", i - 32,
            pair - begin, tail - pair, end - tail, finish - end);
    }
    fprintf(stderr, "PASS batches=%u buffers=%u cpu_us=%llu elapsed_us=%llu\n",
            n, 4 * n, cpu() - c0, (now() - t0) / 1000);
    return 0;
} }
