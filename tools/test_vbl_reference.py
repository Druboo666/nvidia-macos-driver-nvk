from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
fb = root / "kexts/NVRMFB/fb"
source = (fb / "nvrm-fb.cpp").read_text()
first = source.index("uint64_t NVRMNVDAFramebuffer::vblReferencePeriodAbs(int *source) const")
end = source.index("\n}", first) + 2
method = source[first:end]
assert source.count("stablePeriod ? me->vblReferencePeriodAbs(&source) : 0") == 1
assert source.count("fHead ? 0 : __atomic_load_n(&fVblReferencePeriod, __ATOMIC_ACQUIRE)") == 2
assert source.count("__atomic_store_n(&me->fVblReferencePeriod, reference, __ATOMIC_RELEASE)") == 1
assert "fVblNext" not in method and "registerVblank" not in method
assert source.count("period = me->vblPeriodAbs();") == 1
timing = source.index("IOReturn NVRMNVDAFramebuffer::getTimingInfoForDisplayMode(")
body = source[timing:source.index("\n}", timing) + 2]
fixture = (root / "tools/test_t2751u_vbl.cpp").read_text()
fixture = fixture.replace("    IOReturn getTimingInfoForDisplayMode(", """    IODetailedTimingInformationV2 fCurDT = {};
    uint64_t vblReferencePeriodAbs(int *source = nullptr) const;
    IOReturn getTimingInfoForDisplayMode(""")
fixture = fixture.replace('#include "timing.inc"', """[[maybe_unused]] static void nanoseconds_to_absolutetime(uint64_t ns, uint64_t *t) { *t = ns; }
""" + method + "\n" + body)
fixture = fixture.replace("    assert(!memcmp(&fb,&prior,sizeof fb));", """    auto active = fb;
    if (active.fCurId == 2) active.fCurDT = fb.fDT[0];
    const auto expect = uint64_t(eligible && enabled && EXPECT_REFERENCE) * 16666666;
    int source = -1;
    assert(active.vblReferencePeriodAbs(&source) == expect);
    assert((source >= 5) == (expect != 0));
    if (expect) assert(source == (id == 1 ? 5 : 6));
    assert(active.vblReferencePeriodAbs() == expect);
    assert(!memcmp(&fb,&prior,sizeof fb));""")
assert fixture.count("assert(active.vblReferencePeriodAbs() == expect);") == 1
fixture = fixture.replace("    printf(\"PASS %u reports", """    for (unsigned flag : {0u, 1u}) {
        for (unsigned scale : {0u, 640u, 1920u, 3840u}) {
            for (unsigned code = 0; code < 10; ++code) {
                NVRMNVDAFramebuffer current;
                current.fCurId = 2;
                auto &d = current.fCurDT;
                d = exact;
                d.signalConfig = flag;
                d.horizontalScaled = scale;
                d.verticalScaled = scale * 9 / 16;
                if (code != 0) d.minPixelClock = d.maxPixelClock = 533280000ull;
                if (code == 2) --d.minPixelClock;
                if (code == 3) ++d.maxPixelClock;
                if (code == 4) d.minPixelClock = d.maxPixelClock = 533279000;
                if (code == 5) d.pixelClock = 533250000;
                if (code == 6) d.horizontalSyncOffset++;
                if (code == 7) current.fHead = 1;
                if (code == 8) current.fVrrOn = true;
                if (code == 9) current.fHdrActive = true;
                const auto before = current;
                const uint64_t expected = EXPECT_REFERENCE && code < 2 ? 16666666 : 0;
                int source = -1;
                assert(current.vblReferencePeriodAbs(&source) == expected);
                const int reason = code == 0 ? 6 : code == 1 ? 7 : code == 7 ? 1 : code >= 8 ? 2 : 4;
                assert(source == (EXPECT_REFERENCE ? reason : 0));
                assert(current.vblReferencePeriodAbs() == expected);
                assert(!memcmp(&before, &current, sizeof before));
            }
        }
    }
    printf(\"PASS %u reports""")
assert 'code < 2 ? 16666666' in fixture

with tempfile.TemporaryDirectory() as tmp:
    d = Path(tmp)
    src = d / "check.cpp"
    src.write_text(fixture)
    for flags in (0, 1, 2, 3, 4, 5, 6, 7):
        options = ["-DNVRMFB_T2751U_60=" + str(flags & 1),
                   "-DNVRMFB_T2751U_VBL_CALIBRATION=" + str((flags >> 1) & 1),
                   "-DNVRMFB_VBL_PRIMARY_GUARD=" + str((flags >> 2) & 1),
                   "-DEXPECT_REFERENCE=" + str(int(flags == 7))]
        subprocess.run(["clang++", "-Wall", "-Wextra", "-Werror", "-std=c++17", "-O2",
                        "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                        *options, "-I", str(fb), str(src), "-o", str(d / "reference")], check=True)
        subprocess.run([str(d / "reference"), str(int((flags & 3) == 3))], check=True)
print("PASS eight clock and phase configurations with calibrated primary reference isolation")
print('PASS 640 calibrated, native, mismatched and inactive reference checks')
