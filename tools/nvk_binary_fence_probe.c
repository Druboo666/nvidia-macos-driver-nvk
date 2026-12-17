#include <assert.h>
#include <limits.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define nvkmd_nvrm_dev(d) (d)
#define vk_sync_as_nvkmd_nvrm_sync(s) (s)
#define nvkmd_nvrm_gsub_count(x) ((void)0)
#define nvkmd_nvrm_reap_deferred() ((void)0)
#define nvkmd_nvrm_flush_timeout_ms() (4)
#define nvkmd_nvrm_diag_on() false
#define nvkmd_nvrm_diag_dump(a,b) ((void)0)
#define nvkmd_nvrm_slot_health(a,b,c) ((void)(c), health)
#define nvkmd_nvrm_slot_stalled(a,b,c,d,e) (-7)
#define os_log_with_type(a,b,c) (++messages)
#define getprogname() process
#define kIOMainPortDefault 0

enum vk_sync_wait_flags { VK_SYNC_WAIT_COMPLETE, VK_SYNC_WAIT_ANY, VK_SYNC_WAIT_PENDING };
enum { VK_SUCCESS, VK_TIMEOUT, VK_SYNC_IS_TIMELINE };
typedef int VkResult;
typedef int io_service_t;
typedef int CFMutableDictionaryRef;
struct vk_object_base { int id; };
struct nvkmd_nvrm_sync_pend { uint32_t slot, gen; uint64_t seq, value; };
struct nvkmd_nvrm_sync {
    struct { int flags; } base;
    uint64_t value, pending;
    uint32_t npend;
    struct nvkmd_nvrm_sync_pend pend[2];
};
struct vk_sync_wait { struct nvkmd_nvrm_sync *sync; uint64_t wait_value; };
struct ctx { bool ceOnly; };
struct dev { int osEvent; };
struct nvkmd_nvrm_slot {
    struct ctx *ctx;
    struct dev *dev;
    uint64_t *sem;
    uint32_t gen;
};
static pthread_mutex_t nvkmd_nvrm_gsub_mtx = PTHREAD_MUTEX_INITIALIZER;
static struct nvkmd_nvrm_slot nvkmd_nvrm_slots[2];
static struct nvkmd_nvrm_sync syncs[2];
static struct vk_sync_wait waits[2];
static struct ctx graphics, copy = {true};
static struct dev device;
static uint64_t sem[2];
static const char *process, *policy;
static unsigned service, allow, chosen, signals, checks, pauses, sleeps, mode, micros;
static int health;
static int64_t ticks;
static _Atomic unsigned reads, queries, releases, messages;

static const char *nvmtl_cfg_getenv(const char *key) {
    assert(!strcmp(key, "NVRM_EVENT_FENCE_SLEEP"));
    reads++;
    return policy;
}
static bool nvkmd_nvrm_event_wait_on(void) { return allow != 0; }
static int IOServiceMatching(const char *name) {
    assert(!strcmp(name, "AppleVTD"));
    queries++;
    return service != 2;
}
static int IOServiceGetMatchingService(int port, int match) { assert(!port && match); return service == 1; }
static void IOObjectRelease(int obj) { assert(obj == 1); releases++; }
static int64_t os_time_get_nano(void) { return ticks += 2400; }

static bool nvkmd_nvrm_seq_done(unsigned slot, unsigned gen, uint64_t seq) {
    struct nvkmd_nvrm_slot *s = &nvkmd_nvrm_slots[slot];
    return !s->ctx || gen != s->gen || *s->sem >= seq;
}
static void nvkmd_nvrm_wait_block(int64_t t, unsigned n, const uint32_t *slot,
                                  const uint32_t *gen, const uint64_t *target) {
    assert(t >= 0 && n <= 2 && slot && gen && target);
    pauses++;
    assert(!pthread_mutex_trylock(&nvkmd_nvrm_gsub_mtx));
    if (n) sem[0] = sem[1] = 19;
    if (!n) syncs[0].value = 1;
    pthread_mutex_unlock(&nvkmd_nvrm_gsub_mtx);
}
static int64_t nvrm_xnu_wait_event(int fd, uint32_t seen, uint32_t us) {
    assert(fd == device.osEvent && !pthread_mutex_trylock(&nvkmd_nvrm_gsub_mtx));
    pthread_mutex_unlock(&nvkmd_nvrm_gsub_mtx);
    if (!us) {
        assert(!seen);
        ++checks;
        if (mode == 1) sem[0] = 4;
        if (mode == 2) nvkmd_nvrm_slots[0].gen++;
        if (mode == 3) return -1;
        if (mode == 4) health = -9;
        if (mode == 5 && checks == 1) device.osEvent++;
        if (mode == 6) ticks += 5001000;
        if (mode == 7) nvkmd_nvrm_slots[0].ctx = &copy;
        if (mode == 8 && checks == 1) syncs[0].pend[0].seq++;
        if (mode == 9) ticks += 15000;
        if (mode == 10) signals = UINT32_MAX;
        return signals;
    }
    assert(us <= 1000);
    if (mode == 13 && !sleeps) {
        assert(seen == 42 && signals != seen && !checks);
        ++sleeps;
        return signals;
    }
    if (mode == 14) {
        assert(seen == 42 && !checks && !sleeps);
        ++sleeps;
        ticks += 50000;
        return signals;
    }
    if (mode == 15) {
        assert(!checks && !sleeps);
        ++sleeps;
        health = -9;
        return signals;
    }
    assert(seen == signals);
    ++sleeps;
    micros = us;
    if (mode == 11) return -1;
    if (mode == 12 && sleeps == 1) return signals;
    signals++;
    if (mode != 10 || sleeps > 1) sem[0] = 8;
    return signals;
}

#include "wait.inc"

static void *initialize(void *unused) {
    (void)unused;
    for (int i = 0; i < 800; i++) {
        assert(!pthread_once(&nvrm_fence_once, nvrm_fence_init));
        assert(nvrm_fence_enabled == (chosen != 0));
    }
    return NULL;
}
static void reset(unsigned scenario) {
    mode = scenario;
    ticks = 0;
    health = 0;
    pauses = sleeps = checks = micros = 0;
    signals = 41;
    device.osEvent = 7;
    for (unsigned i = 0; i < 2; i++) {
        sem[i] = 0;
        nvkmd_nvrm_slots[i] = (struct nvkmd_nvrm_slot){ &graphics, &device, sem+i, 5 };
        syncs[i] = (struct nvkmd_nvrm_sync){ .npend = 1, .pend = {{i,5,4,1}} };
        waits[i] = (struct vk_sync_wait){syncs+i,1};
    }
}
static int wait_one(uint64_t limit) {
    return nvrm_gsub_wait(1, waits, VK_SYNC_WAIT_COMPLETE, limit, NULL);
}
static void *isolated(void *unused) {
    (void)unused;
    assert(!nvrm_previous_fence.last.timed);
    return NULL;
}
static void adjacent_tests(void) {
    struct nvrm_fence_hint h = {
        .last = { .fd=7, .slot=0, .generation=5, .wanted=4, .seen=42, .timed=true },
        .start = 2400,
    };
    assert(nvrm_fence_next(&h,32002400,7,0,5,5));
    assert(!nvrm_fence_next(&h,32002401,7,0,5,5));
    assert(!nvrm_fence_next(&h,2400,7,0,5,5));
    assert(!nvrm_fence_next(&h,2300,7,0,5,5));
    assert(!nvrm_fence_next(&h,5200,7,1,5,5));
    assert(!nvrm_fence_next(&h,5200,8,0,5,5));
    assert(!nvrm_fence_next(&h,5200,7,0,6,5));
    assert(!nvrm_fence_next(&h,5200,7,0,5,4));
    assert(!nvrm_fence_next(&h,5200,7,0,5,6));
    h.last.wanted=UINT64_MAX;
    assert(!nvrm_fence_next(&h,5200,7,0,5,0));
    h.last.wanted=4;
    h.last.timed=false;
    assert(!nvrm_fence_next(&h,5200,7,0,5,5));
    for (unsigned trial=0; trial<13; ++trial) {
        reset(0);
        assert(!wait_one(UINT64_MAX) && checks==1 && sleeps==1 && signals==42);
        assert(nvrm_previous_fence.last.timed && nvrm_previous_fence.last.wanted==4);
        if (!trial) {
            pthread_t t;
            assert(!pthread_create(&t,NULL,isolated,NULL));
            assert(!pthread_join(t,NULL));
        }
        reset(0);
        sem[0]=4;
        signals=42;
        ticks=1000000;
        syncs[0].pend[0].seq=5;
        if (trial==1 || trial==2) { mode=13; signals=trial==1?43:0; }
        if (trial==3) ++device.osEvent;
        if (trial==4) ++syncs[0].pend[0].seq;
        if (trial==5) ++nvkmd_nvrm_slots[0].gen, ++syncs[0].pend[0].gen;
        if (trial==6) ticks=32000001;
        if (trial==7) {
            mode=14;
            assert(wait_one(1017000)==VK_TIMEOUT && sleeps==1 && !checks);
            assert(!nvrm_previous_fence.last.timed);
            continue;
        }
        if (trial==8) {
            mode=15;
            assert(wait_one(UINT64_MAX)==-9 && sleeps==1 && !checks);
            assert(!nvrm_previous_fence.last.timed);
            continue;
        }
        if (trial==9) {
            sem[0]=5;
            assert(!wait_one(UINT64_MAX) && !sleeps && !checks);
            continue;
        }
        if (trial==10) {
            syncs[0].base.flags=VK_SYNC_IS_TIMELINE;
            assert(!wait_one(UINT64_MAX) && !checks && !sleeps && pauses==1);
            continue;
        }
        if (trial==11) {
            nvkmd_nvrm_slots[0].ctx=&copy;
            assert(!wait_one(UINT64_MAX) && !checks && !sleeps && pauses==1);
            continue;
        }
        if (trial==12) {
            mode=11;
            assert(!wait_one(UINT64_MAX) && !checks && sleeps==1 && pauses==1);
            assert(!nvrm_previous_fence.last.timed);
            __atomic_store_n(&nvrm_fence_unavailable,0,__ATOMIC_RELAXED);
            continue;
        }
        assert(!wait_one(UINT64_MAX));
        assert(sem[0]==8 && !pauses && micros==1000);
        assert(checks==(trial>=3) && sleeps==(trial==1 || trial==2 ? 2u : 1u));
    }
    assert(messages==2);
}
int main(int argc, char **argv) {
    assert(argc == 6);
    process = argv[1];
    policy = strcmp(argv[2], "-") ? argv[2] : NULL;
    service = atoi(argv[3]);
    allow = atoi(argv[4]);
    chosen = atoi(argv[5]);
    pthread_t threads[8];
    for (unsigned i=0; i<8; i++) assert(!pthread_create(threads+i,NULL,initialize,NULL));
    for (unsigned i=0; i<8; i++) assert(!pthread_join(threads[i],NULL));
    assert(reads == 1);
    assert(queries == (unsigned)(policy && !strcmp(process,"WindowServer") && !strcmp(policy,"applevtd")));
    assert(releases == (unsigned)(queries && service == 1));
    reset(0);
    assert(!wait_one(UINT64_MAX));
    assert(pauses == 1-chosen && sleeps == chosen && checks == chosen);
    if (!chosen) return 0;
    assert(micros == 1000);
    reset(0); assert(!wait_one(17000) && micros == 7);
    reset(0); assert(wait_one(9000) == VK_TIMEOUT && !sleeps);
    reset(0); assert(wait_one(0) == VK_TIMEOUT && !checks && !sleeps);
    reset(0); assert(!nvrm_gsub_wait(0, NULL, VK_SYNC_WAIT_COMPLETE, 0, NULL) && !checks);
    reset(0); sem[0]=4; assert(!wait_one(0) && !checks);
    reset(0); waits[0].sync=NULL; assert(!wait_one(0) && !checks);
    reset(0); nvkmd_nvrm_slots[0].ctx=&copy; assert(!wait_one(UINT64_MAX) && pauses==1 && !checks);
    reset(0); device.osEvent=-1; assert(!wait_one(UINT64_MAX) && pauses==1 && !checks);
    reset(0); nvkmd_nvrm_slots[0].dev=NULL; assert(!wait_one(UINT64_MAX) && pauses==1 && !checks);
    reset(0); syncs[0].npend=0; assert(!wait_one(UINT64_MAX) && pauses==1 && !checks);
    reset(0); syncs[0].npend=2; syncs[0].pend[1]=syncs[1].pend[0]; assert(!wait_one(UINT64_MAX) && !checks && pauses==1);
    reset(0); syncs[0].base.flags=VK_SYNC_IS_TIMELINE; assert(!wait_one(UINT64_MAX) && pauses==1 && !checks);
    reset(0); assert(!nvrm_gsub_wait(2,waits,VK_SYNC_WAIT_COMPLETE,50000,NULL) && !checks && pauses==1);
    reset(0); assert(!nvrm_gsub_wait(1,waits,VK_SYNC_WAIT_ANY,50000,NULL) && !checks && pauses==1);
    reset(0); syncs[0].pending=1; assert(!nvrm_gsub_wait(1,waits,VK_SYNC_WAIT_PENDING,0,NULL) && !checks);
    reset(1); assert(!wait_one(UINT64_MAX) && checks==1 && !sleeps);
    reset(2); assert(!wait_one(UINT64_MAX) && checks==1 && !sleeps);
    reset(4); assert(wait_one(UINT64_MAX)==-9 && checks==1 && !sleeps);
    reset(5); assert(!wait_one(UINT64_MAX) && checks==2 && sleeps==1);
    reset(6); assert(wait_one(UINT64_MAX)==-7 && !sleeps);
    reset(7); assert(!wait_one(UINT64_MAX) && checks==1 && !sleeps && pauses==1);
    reset(8); assert(!wait_one(UINT64_MAX) && checks==2 && sleeps==1);
    reset(9); assert(wait_one(15000)==VK_TIMEOUT && checks==1 && !sleeps);
    reset(10); assert(!wait_one(UINT64_MAX) && checks==1 && sleeps==2);
    reset(12); assert(!wait_one(UINT64_MAX) && checks==1 && sleeps==2);
    assert(messages==1);
    adjacent_tests();
    reset(11); assert(!wait_one(UINT64_MAX) && checks==1 && sleeps==1 && pauses==1);
    reset(0); assert(!wait_one(UINT64_MAX) && !checks && pauses==1);
    __atomic_store_n(&nvrm_fence_unavailable,0,__ATOMIC_RELAXED);
    reset(3); assert(!wait_one(UINT64_MAX) && checks==1 && !sleeps && pauses==1);
    return 0;
}
