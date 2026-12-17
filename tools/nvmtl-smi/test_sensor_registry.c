#include <assert.h>
#include <IOKit/IOKitLib.h>
#include <CoreFoundation/CoreFoundation.h>
#include "sensor_snapshot.h"

enum { ACCEL=1, PCI, RM, DISPLAY, DISPLAY2, PEER, ROOT_ITER, HEAD_ITER };
enum { NORMAL, LOST, WRONG_CLASS, NO_PCI, NO_RM, NO_HEAD, CONFLICT, INVALID_ITER, PARTIAL, SECOND_RM };
static unsigned scenario, root_index, head_index;
static int refs;

static unsigned retain_entry(unsigned entry)
{
    refs += entry != 0;
    return entry;
}

static void drop_entry(unsigned entry)
{
    assert(entry && refs > 0);
    --refs;
}

static unsigned find_accel(unsigned port, CFMutableDictionaryRef match)
{
    (void)port;
    CFRelease(match);
    return scenario == LOST ? 0 : retain_entry(ACCEL);
}

static int conforms(unsigned obj, const char *type)
{
    if (obj == ACCEL) return !strcmp(type, "NVAccel") && scenario != WRONG_CLASS;
    if (obj == PCI) return !strcmp(type, "IOPCIDevice");
    if (obj == RM || (obj == PEER && scenario == SECOND_RM)) return !strcmp(type, "NVRM");
    return (obj == DISPLAY || obj == DISPLAY2) && !strcmp(type, "NVRMDisplay");
}

static int parent(unsigned obj, const char *plane, io_registry_entry_t *dest)
{
    assert(obj == ACCEL && !strcmp(plane, kIOServicePlane));
    if (scenario == NO_PCI) return -1;
    *dest = retain_entry(PCI);
    return 0;
}

static int child_list(unsigned entry, const char *plane, io_iterator_t *it)
{
    assert((entry == PCI || entry == RM) && !strcmp(plane, kIOServicePlane));
    if (entry == PCI) root_index = 0;
    else head_index = 0;
    *it = retain_entry(entry == PCI ? ROOT_ITER : HEAD_ITER);
    return 0;
}

static unsigned next_entry(unsigned it)
{
    if (it == ROOT_ITER) {
        if (root_index++ == 0) return retain_entry(scenario == NO_RM ? ACCEL : RM);
        if (root_index == 2) return retain_entry(PEER);
        return 0;
    }
    assert(it == HEAD_ITER);
    if (scenario == NO_HEAD) return 0;
    if (head_index++ == 0) return retain_entry(DISPLAY);
    return head_index == 2 ? retain_entry(DISPLAY2) : 0;
}

static int get_id(unsigned entry, uint64_t *id)
{
    assert(entry == PCI);
    *id = 0x100000431ULL;
    return 0;
}

static CFTypeRef property(unsigned entry, CFStringRef name, CFAllocatorRef alloc, unsigned options)
{
    (void)alloc;
    assert(!options);
    int64_t n;
    if (entry == DISPLAY || entry == DISPLAY2) {
        assert(CFEqual(name, CFSTR("gpu-id")));
        n = scenario == CONFLICT && entry == DISPLAY2 ? 512 : 256;
    } else if (entry == PCI) {
        if (CFEqual(name, CFSTR("VRAM,totalsize"))) n = 10LL << 30;
        else if (CFEqual(name, CFSTR("IOPCIExpressLinkStatus"))) n = 61700;
        else if (CFEqual(name, CFSTR("IOPCIExpressLinkCapabilities"))) n = 4541700;
        else return NULL;
    } else {
        assert(entry == ACCEL && CFEqual(name, CFSTR("PerformanceStatisticsAccum")));
        if (scenario == PARTIAL) return CFRetain(kCFBooleanTrue);
        CFMutableDictionaryRef stats = CFDictionaryCreateMutable(NULL, 1, &kCFTypeDictionaryKeyCallBacks,
                                                                &kCFTypeDictionaryValueCallBacks);
        int64_t used = 5LL << 30;
        CFNumberRef value = CFNumberCreate(NULL, kCFNumberSInt64Type, &used);
        CFDictionarySetValue(stats, CFSTR("inUseVidMemoryBytes"), value);
        CFRelease(value);
        return stats;
    }
    return CFNumberCreate(NULL, kCFNumberSInt64Type, &n);
}

#define IORegistryEntryIDMatching(id) CFDictionaryCreateMutable(NULL, 0, NULL, NULL)
#define IOServiceGetMatchingService find_accel
#define IOObjectConformsTo conforms
#define IORegistryEntryGetParentEntry parent
#define IORegistryEntryGetChildIterator child_list
#define IORegistryEntryGetRegistryEntryID get_id
#define IOIteratorNext next_entry
#define IOIteratorIsValid(it) ((it) != 0 && scenario != INVALID_ITER)
#define IOObjectRelease drop_entry
#define IORegistryEntryCreateCFProperty property
#include "sensor_registry.h"

int main(void)
{
    struct sensor_device selected;
    for (scenario = NORMAL; scenario <= SECOND_RM; ++scenario) {
        bool ok = sensor_lookup(4294969247ULL, &selected);
        assert(ok == (scenario == NORMAL || scenario == PARTIAL));
        assert(refs == 0);
        if (!ok) continue;
        assert(selected.gpu == 256 && selected.pci == 0x100000431ULL);
        assert(selected.haveTotal && selected.total == (10ULL << 30));
        assert(selected.haveActive == (scenario == NORMAL));
        if (selected.haveActive) assert(selected.active == (5ULL << 30));
        assert(selected.haveLink && selected.link == 61700);
    }
    uint64_t number;
    assert(!sensor_number(kCFBooleanTrue, &number));
    int64_t negative = -1;
    CFNumberRef bad = CFNumberCreate(NULL, kCFNumberSInt64Type, &negative);
    assert(!sensor_number(bad, &number));
    CFRelease(bad);
    puts("PASS 10 registry fixtures, wrong and duplicate providers, empty readings and service lifetimes");
    return 0;
}
