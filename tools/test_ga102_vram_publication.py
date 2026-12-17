from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
accel = root / "kexts/NVRM/accel"
source = (accel / "nvrm-accel.cpp").read_text()


def extract(name):
    pos = source.index("    void " + name + "() {")
    return source[pos:source.index("\n    }", pos) + 6]


sample, update = extract("sampleTemperature"), extract("publishMemoryTemperature")
assert source.index("me->sampleTemperature();") < source.index("me->publishStatistics();")
assert 'if (fGA102Memory) publishMemoryTemperature();' in source
assert 'const char *key = "GPU Memory Temperature(C)";' in source
assert 'if (!value || !d->setObject(key, value)) d->removeObject(key);' in source
assert 'nvGA102MemorySupported(pciID & 0xffffu, pciID >> 16)' in source
assert all(x not in sample for x in ("configWrite", "memoryWrite", "IOLock", "IOSleep"))
assert "kNvTsensOffset     = 0x20460" in source
fixture = r'''
#include "nvaccel_vram_temperature.h"
#include <cassert>
#include <cstring>
#include <cstdio>
using UInt32=unsigned;
using UInt8=unsigned char;
constexpr unsigned kNvTsensOffset=0x20460, kNvTsensValueMask=0x1fff8, kNvTempMinC=1, kNvTempMaxC=125;
constexpr int kIOPCIConfigBaseAddress0=0;
#define ALOG(...) ((void)0)
struct Card {
    UInt32 page[0x20464/4] = {};
    bool suspended=false, allow=true;
    unsigned size=sizeof page;
    bool isInactive(){return suspended;}
    Card *mapDeviceMemoryWithRegister(int,int){return allow ? this : nullptr;}
    void *getVirtualAddress(){return page;}
    unsigned getLength(){return size;}
};
struct Probe {
    Card *fPCI, *fTempMap=nullptr;
    volatile UInt32 *fTempRegs=nullptr;
    UInt8 fMemoryC=0,fPublishedMemoryC=0;
    unsigned fTempFails=0;
    int fTempC=0;
    bool fGA102Memory=true, fTempLogged=false, source=false, fail=false;
    unsigned temperature=0,writes=0;
    bool isInactive(){return false;}
    bool setProperty(const char *key,const char *v) {
        assert(!strcmp(key,"NVRMVRAMTemperatureSource") && !strcmp(v,"ga102-bar0-e2a8"));
        ++writes;
        return source=true;
    }
    bool setProperty(const char *key,unsigned long long v,unsigned bits) {
        assert(!strcmp(key,"NVRMVRAMTemperatureC") && bits==32 && source);
        if (fail) return false;
        temperature=(unsigned)v;
        ++writes;
        return true;
    }
    void removeProperty(const char *key) {
        if (!strcmp(key,"NVRMVRAMTemperatureSource")) source=false;
        else {assert(!strcmp(key,"NVRMVRAMTemperatureC"));temperature=0;}
    }
    void tick(unsigned mem, unsigned core, unsigned expected) {
        fPCI->page[0xe2a8/4]=mem;
        fPCI->page[0x20460/4]=core;
        sampleTemperature();
        publishMemoryTemperature();
        assert(temperature==expected && source==(expected!=0));
        assert(fPCI->page[0xe2a8/4]==mem && fPCI->page[0x20460/4]==core);
    }
''' + sample + "\n" + update + r'''
};
int main(){
    static Card card;
    Probe p{&card};
    constexpr unsigned core=52<<8;
    card.allow=false; p.tick(66<<5,core,0);
    card.allow=true; p.tick(66<<5,core,66);
    p.tick(66<<5,58<<8,66);assert(p.writes==2);
    p.tick(72<<5,core,72);assert(p.writes==3);
    p.tick(0,core,0);
    p.tick(68<<5,0xffffffff,0);
    p.tick(0xffffffff,core,0);
    p.tick(68<<5,core,68);
    card.suspended=true;p.tick(70<<5,core,0);
    card.suspended=false;p.tick(64<<5,core,64);
    p.fail=true;p.tick(66<<5,core,0);
    p.fail=false;p.tick(68<<5,core,68);
    card.size=0xe2a8;p.tick(64<<5,core,0);
    p.fGA102Memory=false;card.size=sizeof card.page;p.tick(72<<5,core,0);
    puts("PASS production temperature methods, two independent registers, invalidation, provider, bounds, unchanged values, retry");
}
'''
with tempfile.TemporaryDirectory() as td:
    test = Path(td) / "probe.cpp"
    test.write_text(fixture)
    program = Path(td) / "probe"
    for flags in (["-O2"], ["-O1", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"]):
        subprocess.run(["clang++", "-std=c++17", "-Wall", "-Wextra", "-Werror", *flags, "-I", accel,
                        test, "-o", program], check=True)
        subprocess.run([program], check=True)
