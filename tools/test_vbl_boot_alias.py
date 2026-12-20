from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
fb = root / "kexts/NVRMFB/fb"
src = (fb / "nvrm-fb.cpp").read_text()


def method(name):
    pos = src.index(name)
    return src[pos:src.index("\n}", pos) + 2]


before = src.index("    if (fCurId == kModeId || dtIndex(fCurId) < 0 ||")
after = src.index('    FBLOG("fb%u setDetailedTimings: %u timing(s)', before)
adopt = src[before:after]
choice = method("IOReturn NVRMNVDAFramebuffer::setDisplayMode(")
assert "mode == fCurId && depth == fModeDepth && dtIsCurrent(fDT[i])" in choice
assert choice.index("result = fModeSet ? kIOReturnSuccess") < choice.index("fCurDT = dt;")
assert src.index("publishStartupTiming();", after) < src.index("\n}", after)
model = (root / "tools/test_t2751u_vbl.cpp").read_text().split('#include "timing.inc"')[0]
model = model.replace("horizontalScaled, verticalScaled;", "horizontalScaled, verticalScaled, scalerFlags = 0, dynamicRange = 0, reserved = 0;")
model = model.replace("    IODetailedTimingInformationV2 fDT[1]={exact}", "    IODetailedTimingInformationV2 fDT[54]={}")
model = model.replace("struct NVRMNVDAFramebuffer {", """using NvU32 = uint32_t;
enum { kIOScaleSwapAxes = 1, kIODynamicRangeHDR10 = 2 };
[[maybe_unused]] static void nanoseconds_to_absolutetime(uint64_t ns, uint64_t *out) { *out = ns; }
struct NVRMNVDAFramebuffer {""")
model = model.replace("    int dtIndex(unsigned m) const { return m==2?0:-1; }", """
    bool fModeSet = true, fBootInDT = false;
    NvU32 fW = 3840, fH = 2160, fBootH = 2160, fRasterW = 3840, fRasterH = 2160, fCurTransform = 0;
    unsigned fNDT = 54;
    IODetailedTimingInformationV2 fCurDT = {};
    int dtIndex(IODisplayModeID) const;
    bool desktopRgb10(const IODetailedTimingInformationV2 &timing) const {
        return timing.dynamicRange == kIODynamicRangeHDR10 && timing.detailedTimingModeID == 0x50000;
    }
    bool dtIsBootRaster(const IODetailedTimingInformationV2 &) const;
    void dtSurfaceSize(const IODetailedTimingInformationV2 *, NvU32 *, NvU32 *) const;
    bool dtIsCurrent(const IODetailedTimingInformationV2 &) const;
    uint64_t vblReferencePeriodAbs(int *source) const;
    void adopt() {
        const unsigned n = fNDT;
""" + adopt + "    }")
model += "\n".join(method(s) for s in (
    "int NVRMNVDAFramebuffer::dtIndex(", "bool NVRMNVDAFramebuffer::dtIsBootRaster(",
    "void NVRMNVDAFramebuffer::dtSurfaceSize(", "bool NVRMNVDAFramebuffer::dtIsCurrent(",
    "uint64_t NVRMNVDAFramebuffer::vblReferencePeriodAbs(",
    "IOReturn NVRMNVDAFramebuffer::getTimingInfoForDisplayMode("))
model += r"""
int main() {
    static_assert(sizeof(IODetailedTimingInformationV2) == 3 * sizeof(uint64_t) + 18 * sizeof(unsigned));
    unsigned matched = 0;
    for (unsigned slot : {0u, 48u, 53u}) for (unsigned test = 0; test < 19; ++test) {
        NVRMNVDAFramebuffer fb;
        fb.fRotationEnabled = true;
        auto &t = fb.fDT[slot];
        t = exact;
        t.detailedTimingModeID = 0x10000;
        if (test == 1) t.minPixelClock = t.maxPixelClock = 533280000;
        if (test == 2) fb.fHead = 1;
        if (test == 3) fb.fIndex = 1;
        if (test == 4) fb.fT2751UTrimmed = false;
        if (test == 5) fb.fT2751UActive = false;
        if (test == 6) fb.fT2751UAttempted = false;
        if (test == 7) t.horizontalSyncOffset++;
        if (test == 8) t.verticalBlanking++;
        if (test == 9) t.horizontalScaled = 1920;
        if (test == 10) t.pixelClock = t.minPixelClock = t.maxPixelClock = 533250000;
        if (test == 11) t.dynamicRange = kIODynamicRangeHDR10;
        if (test == 12) t.scalerFlags = 1;
        if (test == 13) fb.fModeSet = false;
        if (test == 14) fb.fVrrOn = true;
        if (test == 15) fb.fSurActive = true;
        if (test == 16) fb.fCurDT.pixelClock = 533250000;
        if (test == 17) t.minPixelClock--;
        if (test == 18) t.minPixelClock = t.maxPixelClock = 533279000;
        if (test == 11) {
            auto hdr = fb;
            hdr.fDT[slot].detailedTimingModeID = 0x50000;
            hdr.adopt();
            assert(hdr.fCurId == kModeId && !hdr.fBootInDT);
        }
        const auto original = fb;
        fb.adopt();
        assert(!std::memcmp(&fb.fMode, &original.fMode, sizeof fb.fMode));
        assert(!std::memcmp(&fb.fBootMode, &original.fBootMode, sizeof fb.fBootMode));
        assert(!std::memcmp(fb.fDT, original.fDT, sizeof fb.fDT));
        if (test == 9) {
            assert(fb.fCurId == kModeId && !fb.fBootInDT);
        } else {
            assert(fb.fCurId == 0x10000 && fb.fBootInDT);
        }
        if (test < 2) {
            assert(fb.dtIndex(fb.fCurId) == int(slot) && fb.dtIsCurrent(t));
            IOTimingInformation info = {};
            assert(fb.getTimingInfoForDisplayMode(fb.fCurId, &info) == kIOReturnSuccess);
            const auto &reported = info.detailedInfo.v2;
            assert(reported.pixelClock == 533278000 && reported.minPixelClock == 533280000 && reported.maxPixelClock == 533280000);
            int source = -1;
            const auto actual = fb.vblReferencePeriodAbs(&source);
            if (slot == 48 && !test) {
                std::printf("mode 0x%x, reported %llu, cached %llu, source %d, period %llu\n", fb.fCurId,
                            (unsigned long long)reported.minPixelClock, (unsigned long long)fb.fCurDT.pixelClock,
                            source, (unsigned long long)actual);
                std::fflush(stdout);
            }
            if (EXPECT_RECORD) {
                assert(actual == 16666666 && source == (test ? 7 : 6));
                assert(!std::memcmp(&fb.fCurDT, &t, sizeof t));
                ++matched;
            } else {
                assert(!actual && source == (GUARD ? 4 : 0) && !fb.fCurDT.pixelClock);
            }
        } else assert(!std::memcmp(&fb.fCurDT, &original.fCurDT, sizeof fb.fCurDT));
        const auto first = fb;
        fb.adopt();
        assert(!std::memcmp(&fb.fCurDT, &first.fCurDT, sizeof fb.fCurDT));
    }
    assert(matched == (EXPECT_RECORD ? 6u : 0u));
    printf("PASS 57 boot alias cases and repeat registration, guard=%d record=%d\n", GUARD, EXPECT_RECORD);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    p = Path(tmp)
    original = "fCurDT = d;"
    for armed, expected in ((0, 0), (1, 0), (1, 1)):
        example = model
        if armed and not expected:
            assert adopt.count(original) == 1
            example = model.replace(adopt, adopt.replace(original, "(void)d;"))
        (p / "fixture.cpp").write_text(example)
        subprocess.run(["clang++", "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function",
                        "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-I", str(fb),
                        "-DNVRMFB_T2751U_60=1", "-DNVRMFB_T2751U_VBL_CALIBRATION=1", "-DNVRMFB_VBL_REQUESTS=3",
                        f"-DNVRMFB_VBL_PRIMARY_GUARD={armed}", f"-DGUARD={armed}", f"-DEXPECT_RECORD={expected}",
                        str(p / "fixture.cpp"), "-o", str(p / "alias")], check=True)
        subprocess.run([str(p / "alias")], check=True, timeout=15)
