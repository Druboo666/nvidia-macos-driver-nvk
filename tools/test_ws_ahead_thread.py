from pathlib import Path
import os
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
events = (root / 'plugin/NVMTLEventSync.m').read_text()
first = events.index('static atomic_int nvmtl_ahead_state;')
last = events.index('static void nvmtl_pump_buffers(void) {', first)
worker = events[first:last]
test = r'''
#import <Foundation/Foundation.h>
#include <stdatomic.h>
#include <assert.h>
#include <pthread.h>
#include <pthread/qos.h>
#include <unistd.h>

@interface NVMTLCommandBuffer : NSObject @end
@implementation NVMTLCommandBuffer @end
static BOOL nvmtl_pumping = YES;
static BOOL nvmtl_compositor_wait_trace_enabled(void) { return NO; }
static dispatch_queue_t original_queue;
static dispatch_queue_t intercept(const char *label, dispatch_queue_attr_t attr) {
    original_queue = dispatch_queue_create(label, attr);
    return original_queue;
}
#define dispatch_queue_create intercept
static int visible_service, server, fail_start, calls, opt;
static atomic_int generation, done, active, passes;
static dispatch_semaphore_t entered, release, pending;
static int nvmtl_process_env_on(void) { return opt; }
static int nvmtl_ws_is_windowserver(void) { return server; }
typedef unsigned io_service_t;
#define IOServiceMatching(key) ((CFMutableDictionaryRef)(uintptr_t)1)
#define kIOMainPortDefault 0
#define IOServiceGetMatchingService(port,match) (visible_service)
#define IOObjectRelease(port) ((void)(port))
#define nvlog(...) ((void)0)
#define os_log_with_type(...) ((void)0)
static int spawn(pthread_t *thread, pthread_attr_t *attr, void *(*fn)(void *), void *arg) {
    ++calls;
    return fail_start ? EAGAIN : pthread_create(thread, attr, fn, arg);
}
#define pthread_create spawn
static void wait_for(dispatch_semaphore_t event) {
    assert(!dispatch_semaphore_wait(event, dispatch_time(DISPATCH_TIME_NOW, 3 * NSEC_PER_SEC)));
}
static void nvmtl_gsub_ahead_pass(void) {
    assert(atomic_fetch_add(&active, 1) == 0);
    const int current = atomic_load(&generation);
    if (atomic_fetch_add(&passes, 1) == 0) {
        dispatch_semaphore_signal(entered);
        wait_for(release);
    }
    atomic_store(&done, current);
    assert(atomic_fetch_sub(&active, 1) == 1);
    dispatch_semaphore_signal(pending);
}
''' + ('static BOOL nvmtl_idle_submitting;\n' if 'nvmtl_idle_submitting' in worker else '') + worker + r'''
static void quiet(void) {
    for (unsigned i = 0; i < 20000 && atomic_load(&nvmtl_ahead_state); ++i) usleep(50);
    assert(!atomic_load(&nvmtl_ahead_state) && !atomic_load(&active));
}
int main(int argc, char **argv) { @autoreleasepool {
    assert(argc == 2);
    int mode = atoi(argv[1]);
    visible_service = mode != 3;
    server = mode != 4;
    fail_start = mode == 2;
    opt = mode == 5;
    if (mode == 0) unsetenv("NVMTL_WS_AHEAD_THREAD");
    else setenv("NVMTL_WS_AHEAD_THREAD", mode >= 5 ? getprogname() : "applevtd", 1);
    entered = dispatch_semaphore_create(0);
    release = dispatch_semaphore_create(0);
    pending = dispatch_semaphore_create(0);
    atomic_store(&generation, 1);
    nvmtl_ahead_kick();
    wait_for(entered);
    assert((nvmtl_ahead_signal != nil) == (mode == 1 || mode == 5));
    assert(calls == (mode == 1 || mode == 2 || mode == 5));
    for (unsigned i = 0; i < 2000; ++i) {
        atomic_fetch_add(&generation, 1);
        nvmtl_ahead_kick();
    }
    dispatch_semaphore_signal(release);
    wait_for(pending);
    wait_for(pending);
    quiet();
    assert(atomic_load(&passes) == 2 && atomic_load(&done) == 2001);
    dispatch_apply(8, dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^(size_t k) {
        for (unsigned i = 0; i < 4000; ++i) {
            atomic_fetch_add(&generation, 1);
            nvmtl_ahead_kick();
        }
    });
    quiet();
    assert(atomic_load(&done) == 34001);
    int before = atomic_load(&passes);
    @synchronized ([NVMTLCommandBuffer class]) { nvmtl_pumping = NO; }
    nvmtl_ahead_kick();
    quiet();
    assert(atomic_load(&passes) == before);
    @synchronized ([NVMTLCommandBuffer class]) { nvmtl_pumping = YES; }
    @synchronized ([NVMTLCommandBuffer class]) { nvmtl_idle_submitting = YES; }
    nvmtl_ahead_kick();
    quiet();
    assert(atomic_load(&passes) == before);
    @synchronized ([NVMTLCommandBuffer class]) { nvmtl_idle_submitting = NO; }
    if (!nvmtl_ahead_signal) assert(!nvmtl_ahead_handoff());
    if (nvmtl_ahead_signal) {
        dispatch_suspend(original_queue);
        int served = atomic_load(&passes);
        for (int cycle = 0; cycle < 40; ++cycle) {
            @synchronized ([NVMTLCommandBuffer class]) {
                assert(nvmtl_ahead_handoff());
                assert(!nvmtl_ahead_handoff());
            }
            quiet();
            assert(atomic_load(&passes) == served + cycle + 1);
        }
        dispatch_resume(original_queue);
        dispatch_sync(original_queue, ^{});
        assert(atomic_load(&passes) == served + 40);
        before += 40;
        NSCondition *waiting = [NSCondition new];
        [waiting lock];
        atomic_store(&nvmtl_ahead_state, NVMTL_AHEAD_HANDOFF);
        nvmtl_ahead_wait_once(waiting);
        [waiting unlock];
        dispatch_sync(original_queue, ^{});
        quiet();
        ++before;
        assert(atomic_load(&passes) == before);
        assert(!nvmtl_ahead_drain());
        dispatch_suspend(original_queue);
        int saved = atomic_load(&passes);
        NSCondition *condition = [NSCondition new];
        [condition lock];
        nvmtl_ahead_kick();
        assert(atomic_load(&nvmtl_ahead_state) == NVMTL_AHEAD_QUEUED);
        nvmtl_ahead_wait_once(condition);
        [condition unlock];
        quiet();
        assert(atomic_load(&passes) == saved + 1);
        dispatch_resume(original_queue);
        dispatch_sync(original_queue, ^{});
        assert(atomic_load(&passes) == saved + 1);
        ++before;
    }
    for (int i = 0; i < 300; ++i) {
        atomic_fetch_add(&generation, 1);
        nvmtl_ahead_kick();
        quiet();
        assert(atomic_load(&done) == 34002 + i);
    }
    assert(calls == (mode == 1 || mode == 2 || mode == 5));
    assert(atomic_load(&passes) == before + 300);
    if (nvmtl_ahead_signal) {
        dispatch_apply(8, dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^(size_t k) {
            for (unsigned i = 0; i < 1000; ++i) {
                atomic_fetch_add(&generation, 1);
                if (((k + i) & 1) || !nvmtl_ahead_handoff()) nvmtl_ahead_kick();
            }
        });
        quiet();
        dispatch_sync(original_queue, ^{});
        assert(atomic_load(&done) == 42301 && !nvmtl_ahead_drain());
    }
    printf("PASS mode=%d generation=%d starts=%d runs=%d\n", mode, atomic_load(&done), calls, atomic_load(&passes));
    return 0;
} }
'''
with tempfile.TemporaryDirectory() as tmp:
    source = Path(tmp) / 'worker.m'
    exe = Path(tmp) / 'worker'
    source.write_text(test)
    subprocess.run([os.environ.get('CC', 'clang'), '-fobjc-arc', '-Wall', '-Werror', '-O2',
                    str(source), '-framework', 'Foundation', '-o', str(exe)], check=True)
    for mode in range(7):
        subprocess.run([str(exe), str(mode)], check=True, timeout=20)
