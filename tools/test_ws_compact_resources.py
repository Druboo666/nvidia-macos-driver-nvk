from pathlib import Path
import os
import re
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
header = (root / "plugin/NVMTLObjects.h").read_text()
objects = (root / "plugin/NVMTLObjects.m").read_text()
sync = (root / "plugin/NVMTLEventSync.m").read_text()
iface = re.search(r"@interface NVMTLResSet : NSMutableSet .*?@end", header, re.S).group()
width = re.search(r"^#define NVMTL_RESSET_DM\s+\d+", header, re.M).group()
impl = objects[objects.index("static NSMutableSet *nvmtl_identity_set("):objects.index("@end", objects.index("@implementation NVMTLResSet")) + 4]
commit = sync[sync.index("@interface NVMTLCommittedMembers"):sync.index("@interface NVMTLQueueReservation")]
assert "part->resources = nvmtl_take_submission_members((NVMTLResSet *)_resources);" in sync
assert "cb->_gpuUses = last->resources;" in sync
assert "[quarantined addObject:uses]" in sync

support = r"""
#import <Foundation/Foundation.h>
#include <assert.h>
#include <os/lock.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
static _Atomic unsigned long gRes2Tick;
static _Atomic long held, made, gone;
@interface Item : NSObject {
@public
    NSUInteger identifier;
    _Atomic long residency;
}
@end
@implementation Item
- (instancetype)init {
    if ((self = [super init])) identifier = atomic_fetch_add(&made, 1);
    return self;
}
- (NSUInteger)hash { return 1; }
- (BOOL)isEqual:(id)other { return [other isKindOfClass:[Item class]]; }
- (void)dealloc {
    assert(!atomic_load(&residency));
    atomic_fetch_add(&gone, 1);
}
@end
static BOOL nvmtl_resset_arg_ok(const void *p, void *caller) { return p != NULL; }
static void nvmtl_resref(Item *o, int delta) {
    atomic_fetch_add(&o->residency, delta);
    atomic_fetch_add(&held, delta);
}
"""

checks = r"""
static void inventory(NSSet *set, NSArray *input) {
    assert(set.count == input.count);
    NSMutableIndexSet *indices = [NSMutableIndexSet indexSet];
    for (Item *item in set) {
        assert([set member:item] == item);
        assert([input indexOfObjectIdenticalTo:item] != NSNotFound);
        assert(![indices containsIndex:item->identifier]);
        [indices addIndex:item->identifier];
    }
    assert(indices.count == input.count);
    assert([set member:[Item new]] == nil);
    assert(set.objectEnumerator.allObjects.count == input.count);
}
static void verify(NSUInteger n, BOOL compact) {
    @autoreleasepool {
        NSMutableArray *items = [NSMutableArray array];
        NVMTLResSet *live = [NVMTLResSet new];
        assert([live->_s isKindOfClass:[NVMTLInlineMembers class]] == compact);
        for (NSUInteger i = 0; i < n; ++i) {
            Item *item = [Item new];
            [items addObject:item];
            [live addObject:item];
            [live addObject:item];
        }
        assert(atomic_load(&held) == n);
        inventory(live, items);
        for (Item *item in items) {
            [live removeObject:item];
            assert([live member:item] == nil && live.count + 1 == n);
            [live addObject:item];
        }
        @autoreleasepool {
            NVMTLResSet *copy = [live mutableCopy];
            inventory(copy, items);
            Item *alias = [Item new];
            [copy addObject:alias];
            [copy addObject:alias];
            assert(copy.count == n + 1 && [copy member:alias] == alias);
            [copy removeObject:alias];
            assert(copy.count == n && ![copy member:alias]);
            [copy removeAllObjects];
            assert(atomic_load(&held) == n);
        }
        NSSet *part = nvmtl_take_submission_members(live);
        assert(part && [part isKindOfClass:[NVMTLCommittedMembers class]] == compact);
        assert(live.count == 0);
        for (Item *item in items) [live addObject:item];
        [live removeAllObjects];
        assert(atomic_load(&held) == n);
        inventory(part, items);
        if (compact) assert([part copy] == part);
        for (Item *item in part) {
            assert(atomic_load(&item->residency) == 1);
            break;
        }
        dispatch_apply(8, dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0), ^(size_t i) {
            @autoreleasepool { inventory(part, items); }
        });
        NSMutableArray *quarantine = [NSMutableArray arrayWithObject:part];
        part = nil;
        assert(atomic_load(&held) == n);
        [quarantine removeAllObjects];
    }
    assert(!atomic_load(&held) && atomic_load(&made) == atomic_load(&gone));
}
static void exchange(BOOL compact) {
    @autoreleasepool {
        NVMTLResSet *live = [NVMTLResSet new];
        NSMutableArray *ordered = [NSMutableArray array];
        NSMutableArray *pinned = [NSMutableArray array];
        for (unsigned i = 0; i < 65; ++i) [ordered addObject:[Item new]];
        for (unsigned k = 0; k < 48; ++k) {
            unsigned n = k % 3 == 0 ? 32 : k % 3 == 1 ? 33 : 65;
            for (unsigned pass = 0; pass < 3; ++pass)
                for (unsigned i = 0; i < n; ++i) [live addObject:ordered[i]];
            assert(live.count == n);
            const unsigned long tick = atomic_load(&gRes2Tick);
            NSSet *sealed = nvmtl_take_submission_members(live);
            assert(atomic_load(&gRes2Tick) == tick + 1);
            assert(sealed.count == n && !live.count);
            [pinned addObject:sealed];
            __weak id fresh = live->_s;
            [live removeAllObjects];
            if (compact) assert(fresh == live->_s);
            for (unsigned i = 0; i < n; ++i) {
                assert([sealed member:ordered[i]] == ordered[i]);
                [live addObject:ordered[i]];
                [live removeObject:ordered[i]];
            }
            assert(!live.count && sealed.count == n);
        }
        assert(atomic_load(&held) == 16 * (32 + 33 + 65));
        [pinned removeAllObjects];
    }
    assert(!atomic_load(&held) && atomic_load(&made) == atomic_load(&gone));
}
static void race(void) {
    @autoreleasepool {
        NVMTLResSet *active = [NVMTLResSet new];
        NSMutableArray *parts = [NSMutableArray new];
        dispatch_group_t group = dispatch_group_create();
        long before = atomic_load(&made);
        for (unsigned i = 0; i < 4; ++i)
            dispatch_group_async(group, dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
                for (int j = 0; j < 2000; ++j) @autoreleasepool {
                    [active addObject:[Item new]];
                    if ((j & 15) == 15) {
                        NSSet *sealed = nvmtl_take_submission_members(active);
                        @synchronized (parts) { [parts addObject:sealed]; }
                    }
                }
            });
        assert(!dispatch_group_wait(group, dispatch_time(DISPATCH_TIME_NOW, 15 * NSEC_PER_SEC)));
        [parts addObject:nvmtl_take_submission_members(active)];
        assert(!active.count && atomic_load(&held) == 8000);
        NSMutableIndexSet *seen = [NSMutableIndexSet new];
        for (NSSet *sealed in parts) for (Item *o in sealed) {
            assert(atomic_load(&o->residency) == 1);
            assert(![seen containsIndex:o->identifier]);
            [seen addIndex:o->identifier];
        }
        assert(seen.count == 8000 && atomic_load(&made) - before == 8000);
        [parts removeAllObjects];
    }
    assert(!atomic_load(&held) && atomic_load(&gone) == atomic_load(&made));
}
int main(int argc, char **argv) {
    assert(argc == 2);
    BOOL active = atoi(argv[1]) != 0;
    assert(nvmtl_compact_resources() == active);
    assert(!nvmtl_take_submission_members(nil));
    const unsigned sizes[] = {0, 1, 7, 8, 15, 16, 23, 31, 32, 33, 63, 64, 127, 256};
    for (unsigned i = 0; i < sizeof sizes / sizeof sizes[0]; ++i) verify(sizes[i], active);
    exchange(active);
    race();
    printf("PASS active=%d shapes=14 concurrent=8000 balanced=1\n", active);
}
"""


def run():
    with tempfile.TemporaryDirectory() as folder:
        src = Path(folder) / "members.m"
        exe = Path(folder) / "members"
        src.write_text("\n".join((support, width, iface, impl, commit, checks)))
        for flags in (["-O2"], ["-O0"], ["-O2", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"], ["-O1", "-fsanitize=thread"]):
            subprocess.run(["xcrun", "clang", "-fobjc-arc", "-Werror", *flags, str(src), "-framework", "Foundation", "-o", str(exe)], check=True)
            print(" ".join(flags), flush=True)
            for value, active, cache in (("", "0", "1"), ("Other", "0", "1"), ("members", "1", "1"), ("members", "1", "0")):
                env = {**os.environ, "NVMTL_WS_COMPACT_RESOURCES": value, "NVMTL_RESSET_CACHE": cache, "ASAN_OPTIONS": "detect_leaks=0", "TSAN_OPTIONS": "halt_on_error=1"}
                subprocess.run([str(exe), active], env=env, check=True, timeout=35)


if __name__ == "__main__":
    run()
