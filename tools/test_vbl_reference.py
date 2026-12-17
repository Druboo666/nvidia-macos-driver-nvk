from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
fb = root / "kexts/NVRMFB/fb"
source = (fb / "nvrm-fb.cpp").read_text()
first = source.index("uint64_t NVRMNVDAFramebuffer::vblReferencePeriodAbs() const")
end = source.index("\n}", first) + 2
method = source[first:end]
assert source.count("stablePeriod ? me->vblReferencePeriodAbs() : 0") == 1
assert source.count("fHead ? 0 : __atomic_load_n(&fVblReferencePeriod, __ATOMIC_ACQUIRE)") == 2
assert source.count("__atomic_store_n(&me->fVblReferencePeriod, reference, __ATOMIC_RELEASE)") == 1
assert "fVblNext" not in method and "registerVblank" not in method
assert source.count("period = me->vblPeriodAbs();") == 1
timing = source.index("IOReturn NVRMNVDAFramebuffer::getTimingInfoForDisplayMode(")
body = source[timing:source.index("\n}", timing) + 2]
fixture = (root / "tools/test_t2751u_vbl.cpp").read_text()
fixture = fixture.replace("    IOReturn getTimingInfoForDisplayMode(", """    IODetailedTimingInformationV2 fCurDT = {};
    uint64_t vblReferencePeriodAbs() const;
    IOReturn getTimingInfoForDisplayMode(""")
fixture = fixture.replace('#include "timing.inc"', """[[maybe_unused]] static void nanoseconds_to_absolutetime(uint64_t ns, uint64_t *t) { *t = ns; }
""" + method + "\n" + body)
fixture = fixture.replace("    assert(!memcmp(&fb,&prior,sizeof fb));", """    auto active = fb;
    if (active.fCurId == 2) active.fCurDT = fb.fDT[0];
    const auto expect = uint64_t(eligible && enabled && EXPECT_REFERENCE) * 16666666;
    assert(active.vblReferencePeriodAbs() == expect);
    assert(!memcmp(&fb,&prior,sizeof fb));""")
assert fixture.count("assert(active.vblReferencePeriodAbs() == expect);") == 1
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
