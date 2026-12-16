from pathlib import Path
import os
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
text = (root / 'kexts/NVRMFB/fb/nvrm-fb.cpp').read_text()

def block(start, end, source=text):
    i = source.index(start)
    return source[i:source.index(end, i)]

pool = block('    enum {\n        kPrezeroMaxBucketsCap', '    IOLock *fPrezeroLock')
pool += block('    NVPrezeroSlot fPrezeroSlots[', '    static void prezeroFire(')
pool += block('    bool prezeroIsHotSizeLocked(', '    unsigned fVblReg')
body = block('bool NVRMNVDAFramebuffer::prezeroIsHotSizeLocked(', 'bool NVRMNVDAFramebuffer::prezeroDrain(')
body += block('bool NVRMNVDAFramebuffer::prezeroDrainUnderGate(', 'void NVRMNVDAFramebuffer::prezeroFire(')
grant = block('bool NVRMNVDAFramebuffer::vramGrant(', '        if (needRefill && fPrezeroCall')
assert grant.index('NVRMDisplayGate gate;') < grant.index('IOLockLock(fPrezeroLock)') < grant.index('prezeroNoteDisplayLocked();') < grant.index('IOLockUnlock(fPrezeroLock)')
assert 'prezeroReplaceableLocked' not in body[body.index('bool NVRMNVDAFramebuffer::prezeroDrainUnderGate('):]
take = grant[grant.index('        const unsigned maxBuckets = prezeroMaxBuckets();'):]
fixture = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <random>
using NvU64 = unsigned long long;
using NvU32 = unsigned;
using SInt64 = long long;
using SInt32 = int;
static int gVramPrezero = 1;
static SInt64 gPrezeroPoolSlots, gPrezeroPoolBytes, gLastPrezeroBlockedColdSlots, gLastPrezeroBlockedColdBytes;
static SInt64 gCntPrezeroBlocked, gCntPrezeroBlockedZeroCold, gVramMappedBytes, gCntPrezeroDrained;
static void OSAddAtomic64(SInt64 delta, SInt64 *n) { *n += delta; }
static int OSAddAtomic(int n, volatile SInt32 *p) { assert(!n); return *p; }
static void IOLockLock(bool *held) { assert(!*held); *held = true; }
static void IOLockUnlock(bool *held) { assert(*held); *held = false; }
static constexpr int NVKMS_KAPI_MAPPING_TYPE_KERNEL = 2;
struct NvKmsKapiDevice {};
struct NvKmsKapiMemory {};
struct NvKmsKapiFunctionsTable {
    void unmapMemory(NvKmsKapiDevice *, NvKmsKapiMemory *, int, void *) { assert(false); }
    void freeMemory(NvKmsKapiDevice *, NvKmsKapiMemory *) { ++freed; }
    unsigned freed = 0;
};
static constexpr NvU64 MiB = 1ull << 20, unit = 65536, frame = 507 * unit;
struct NVRMNVDAFramebuffer {
    NvU64 fBarLen = 8192 * MiB;
    NvU32 fPitch = 3840 * 4, fH = 2160;
    SInt32 fStopping = 0;
    bool held = false;
    bool *fPrezeroLock = &held;
    NvKmsKapiFunctionsTable kms;
    unsigned displayRefills = 0;
@@POOL@@
    unsigned count(NvU64 size) const {
        unsigned n = 0;
        for (unsigned i = 0; i < fPrezeroCount; ++i) n += fPrezeroSlots[i].size == size;
        return n;
    }
    void check() const {
        NvU64 sum = 0;
        for (unsigned i = 0; i < fPrezeroCount; ++i) sum += fPrezeroSlots[i].size;
        assert(!held && sum == fPrezeroBytes && sum <= prezeroMaxBytes() && fPrezeroCount <= prezeroMaxSlots());
        assert(sum == NvU64(gPrezeroPoolBytes) && fPrezeroCount == gPrezeroPoolSlots);
    }
    void add(NvU64 size) {
        assert(size && fPrezeroCount < prezeroMaxSlots());
        fPrezeroSlots[fPrezeroCount++] = {&kms, nullptr, nullptr, nullptr, 0, size};
        fPrezeroBytes += size;
        ++gPrezeroPoolSlots;
        gPrezeroPoolBytes += size;
        check();
    }
    void refill() {
        for (unsigned step = 0; step < 2 * kPrezeroMaxSlotsCap + 1; ++step) {
            bool evict = true;
            NvU64 size = prezeroPickNextLocked(&evict, false);
            if (evict) {
                NVPrezeroSlot victim = {};
                assert(!size && prezeroEvictOneLocked(&victim));
                assert(victim.size && !prezeroIsHotSizeLocked(victim.size));
                check();
            } else if (size) {
                displayRefills += size == frame;
                add(size);
            } else return;
        }
        assert(false);
    }
    bool take(NvU64 want) {
@@TAKE@@
        assert(!gotHit || hit.size == want);
        check();
        if (needRefill) refill();
        return gotHit;
    }
};
@@BODY@@
int main() {
    constexpr bool enabled = NVRMFB_PREZERO_DISPLAY_RESERVE;
    NVRMNVDAFramebuffer fb;
    fb.prezeroNoteDisplayLocked();
    assert(fb.fPrezeroDisplayBytes == (enabled ? frame : 0));
    fb.fBarLen = 2048 * MiB;
    fb.prezeroNoteDisplayLocked();
    assert(!fb.fPrezeroDisplayBytes);
    fb.fBarLen = 8192 * MiB;
    fb.fH = 1080;
    fb.prezeroNoteDisplayLocked();
    assert(!fb.fPrezeroDisplayBytes);
    fb.fPitch = fb.fH = 0xffffffffu;
    fb.prezeroNoteDisplayLocked();
    assert(!fb.fPrezeroDisplayBytes);
    fb.fH = 2160;
    fb.fPitch = 3840 * 4;
    fb.prezeroNoteDisplayLocked();
    assert(!fb.prezeroPickNextLocked(nullptr, true));
    for (int i = 0; i < 6; ++i) fb.add(frame);
    fb.add(frame - unit);
    unsigned cold = 0;
    NvU64 bytes = 0;
    fb.prezeroCountColdLocked(&cold, &bytes);
    assert(cold == 7 - unsigned(enabled) && bytes == cold * frame - unit);
    assert(fb.prezeroDrainUnderGate(6 * frame));
    fb.check();
    assert(fb.kms.freed >= 6 && !fb.count(frame));
    assert(fb.prezeroDrainUnderGate());
    fb.check();
    assert(!fb.take(frame));
    assert(fb.count(frame) == fb.prezeroPerBucket());
    unsigned hits = 0;
    for (int n = 0; n < 10; ++n) {
        for (unsigned i = 2; i <= 17; ++i) fb.take((i == 16 ? 15 : i) * unit);
        assert(fb.count(frame) == unsigned(enabled));
        hits += fb.take(frame);
        assert(fb.take(frame) && fb.take(frame));
    }
    assert(hits == (enabled ? 10u : 0u));
    std::printf("reserve=%d hits=%u/10 display-refills=%u\n", enabled, hits, fb.displayRefills);
    assert(fb.displayRefills == (enabled ? 56 : 86));
    assert(fb.count(frame) == (enabled ? 3 : 6));
    assert(fb.prezeroTargetLocked(unit) == fb.prezeroPerBucket());
    fb.fPrezeroWorking = true;
    assert(fb.take(frame) && fb.take(frame));
    assert(fb.prezeroTargetLocked(frame) == fb.prezeroPerBucket());
    fb.fPrezeroWorking = false;
    fb.refill();
    assert(fb.count(frame) == 6);
    for (unsigned i = 2; i < 18; ++i) fb.take(i * unit);
    fb.fH = 1080;
    for (unsigned i = 20; i < 38; ++i) fb.take(i * unit);
    assert(fb.count(frame) == 0);
    fb.fH = 2160;
    std::mt19937 rng(812);
    for (int n = 0; n < 6000; ++n) {
        fb.take((rng() % 29 == 0) ? frame : (rng() % 48 + 1) * unit);
        fb.check();
        if (!(n % 193)) {
            const NvU64 prev = fb.fPrezeroBytes;
            assert(!fb.prezeroDrainUnderGate(prev + 1) && fb.fPrezeroBytes == prev);
            assert(fb.prezeroDrainUnderGate(prev / 2));
            fb.check();
        }
    }
    assert(fb.prezeroDrainUnderGate());
    fb.fPrezeroBuckets[0] = {unit, ++fb.fPrezeroTick};
    for (unsigned i = 1; i < fb.prezeroMaxBuckets(); ++i) fb.fPrezeroBuckets[i] = {};
    fb.add(frame);
    for (unsigned i = 1; i < fb.prezeroMaxSlots(); ++i) {
        NvU64 size = (i % 11 + 2) * unit;
        fb.fPrezeroBuckets[i % 11 + 1] = {size, i};
        fb.add(size);
    }
    bool needEvict = false;
    assert(!fb.prezeroPickNextLocked(&needEvict, true) && needEvict == !enabled);
    NVRMNVDAFramebuffer::NVPrezeroSlot victim = {};
    assert(fb.prezeroEvictOneLocked(&victim) == !enabled);
    if (enabled) assert(fb.prezeroDrainUnderGate(frame) && !fb.count(frame));
    for (int i = 0; i < 3; ++i) {
        fb.fStopping = i == 0;
        fb.fPrezeroSuspended = i == 1;
        gVramPrezero = i != 2;
        bool evict = true;
        assert(!fb.prezeroPickNextLocked(&evict, false) && !evict);
        NVRMNVDAFramebuffer::NVPrezeroSlot victim = {};
        assert(!fb.prezeroEvictOneLocked(&victim));
    }
    assert(fb.prezeroDrainUnderGate() && !fb.fPrezeroCount);
    fb.check();
}
'''
with tempfile.TemporaryDirectory() as tmp:
    src = Path(tmp) / 'reserve.cpp'
    exe = Path(tmp) / 'reserve'
    src.write_text(fixture.replace('@@POOL@@', pool).replace('@@BODY@@', body).replace('@@TAKE@@', take))
    for flag in [0, 1]:
        options = ['-std=c++17', '-O1', '-Wall', '-Wextra', '-Werror', f'-DNVRMFB_PREZERO_DISPLAY_RESERVE={flag}']
        if os.environ.get('PREZERO_SANITIZE'):
            options += ['-fsanitize=address,undefined', '-fno-sanitize-recover=all']
        subprocess.run(['xcrun', 'clang++', *options, str(src), '-o', str(exe)], check=True)
        subprocess.run([str(exe)], check=True)
print('PASS display supply churn, memory caps, pressure, drain and stop')
