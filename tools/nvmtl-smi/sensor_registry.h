#pragma once
#include <IOKit/IOKitLib.h>
#include <CoreFoundation/CoreFoundation.h>
#include "sensor_snapshot.h"

static inline bool sensor_number(CFTypeRef value, uint64_t *out)
{
    int64_t n;
    if (!value || CFGetTypeID(value) != CFNumberGetTypeID() || CFNumberIsFloatType(value) ||
        !CFNumberGetValue(value, kCFNumberSInt64Type, &n) || n < 0) return false;
    *out = (uint64_t)n;
    return true;
}

static inline bool sensor_property(io_registry_entry_t entry, CFStringRef key, uint64_t *out)
{
    CFTypeRef value = IORegistryEntryCreateCFProperty(entry, key, kCFAllocatorDefault, 0);
    bool valid = sensor_number(value, out);
    if (value) CFRelease(value);
    return valid;
}

/* PCI ID properties are little-endian data, not numbers. */
static inline unsigned sensor_pci_id(io_registry_entry_t entry, CFStringRef key)
{
    unsigned id = 0;
    CFTypeRef value = IORegistryEntryCreateCFProperty(entry, key, kCFAllocatorDefault, 0);
    if (value && CFGetTypeID(value) == CFDataGetTypeID() && CFDataGetLength(value) >= 2) {
        const UInt8 *bytes = CFDataGetBytePtr(value);
        id = bytes[0] | bytes[1] << 8;
    }
    if (value) CFRelease(value);
    return id;
}

static inline bool sensor_displays(io_registry_entry_t rm, struct sensor_device *device)
{
    io_iterator_t children = IO_OBJECT_NULL;
    if (IORegistryEntryGetChildIterator(rm, kIOServicePlane, &children) != KERN_SUCCESS) return false;
    bool ok = true;
    io_registry_entry_t child;
    while (ok && (child = IOIteratorNext(children))) {
        if (IOObjectConformsTo(child, "NVRMDisplay")) {
            uint64_t id;
            ok = sensor_property(child, CFSTR("gpu-id"), &id) && sensor_head(device, id);
        }
        IOObjectRelease(child);
    }
    ok = ok && IOIteratorIsValid(children) && device->found;
    IOObjectRelease(children);
    return ok;
}

static inline bool sensor_lookup(uint64_t id, struct sensor_device *device)
{
    *device = (struct sensor_device){ .accelerator = id };
    io_registry_entry_t accel = IO_OBJECT_NULL, pci = IO_OBJECT_NULL, child;
    io_iterator_t children = IO_OBJECT_NULL;
    bool ok = false;
    CFMutableDictionaryRef match = IORegistryEntryIDMatching(id);
    if (!match) return false;
    accel = IOServiceGetMatchingService(kIOMainPortDefault, match);
    if (!accel || !IOObjectConformsTo(accel, "NVAccel")) goto done;
    if (IORegistryEntryGetParentEntry(accel, kIOServicePlane, &pci) != KERN_SUCCESS ||
        !IOObjectConformsTo(pci, "IOPCIDevice") ||
        IORegistryEntryGetRegistryEntryID(pci, &device->pci) != KERN_SUCCESS ||
        IORegistryEntryGetChildIterator(pci, kIOServicePlane, &children) != KERN_SUCCESS) goto done;
    while ((child = IOIteratorNext(children))) {
        bool valid = !IOObjectConformsTo(child, "NVRM") || (!device->found && sensor_displays(child, device));
        IOObjectRelease(child);
        if (!valid) goto done;
    }
    if (!IOIteratorIsValid(children) || !device->found) goto done;
    device->vendor = sensor_pci_id(pci, CFSTR("vendor-id"));
    device->device = sensor_pci_id(pci, CFSTR("device-id"));
    device->subvendor = sensor_pci_id(pci, CFSTR("subsystem-vendor-id"));
    device->haveLink = sensor_property(pci, CFSTR("IOPCIExpressLinkStatus"), &device->link);
    device->haveCapabilities = sensor_property(pci, CFSTR("IOPCIExpressLinkCapabilities"), &device->capabilities);
    device->haveTotal = sensor_property(pci, CFSTR("VRAM,totalsize"), &device->total) && device->total;
    CFTypeRef stats = IORegistryEntryCreateCFProperty(accel, CFSTR("PerformanceStatisticsAccum"), kCFAllocatorDefault, 0);
    if (stats && CFGetTypeID(stats) == CFDictionaryGetTypeID())
        device->haveActive = sensor_number(CFDictionaryGetValue(stats, CFSTR("inUseVidMemoryBytes")), &device->active);
    if (stats) CFRelease(stats);
    ok = true;
done:
    if (children) IOObjectRelease(children);
    if (pci) IOObjectRelease(pci);
    if (accel) IOObjectRelease(accel);
    return ok;
}
