#!/usr/bin/env python3
"""Every sysctl the shipped kexts declare is on a reviewed list, none is writable by an ordinary user, and the
diagnostics that read physical memory stay behind the nvrmdiag boot-arg and a root check.

Before 2.0.3 debug.nvrm_winraw returned 256 KB of physical memory to any user, beside other panic-hunt leftovers.
The fix removed or gated them, but nothing stopped the next debug switch from shipping: this list does. A new sysctl
fails here until it is added below with the reason it is safe, and the arms show the check fires on an unlisted name,
on CTLFLAG_ANYBODY, and on an ungated diagnostic.
Usage: test_sysctl_allowlist.py [driver checkout]"""
import pathlib
import re
import sys

ROOT = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else pathlib.Path(__file__).resolve().parents[1]
# The kexts the package ships (kexts/NVRM/fb and kexts/NVRM/agdc are older copies that no build uses).
SOURCES = ["kexts/NVRM/NVRM.cpp", "kexts/NVRM/os-xnu2.cpp", "kexts/NVRM/os-nvkms-xnu.cpp", "kexts/NVRM/nvrm_surfshare.cpp",
           "kexts/NVRM/accel/nvrm-accel.cpp", "kexts/NVRMFB/fb/nvrm-fb.cpp", "kexts/NVRMAGDC/nvrm-agdc.cpp",
           "kexts/NMIntelFB/intelfb.cpp"]
# Writable sysctls: root-only (no CTLFLAG_ANYBODY), each a display or WindowServer-path switch support asks users to
# set with sudo. Reviewed 2.6.6.
DISPLAY_CONTROL_REVIEW = {
    "nvaccel_vrr_hold": "Privileged pacing switch for variable-refresh frames. The wait is bounded at 21 ms. Disabled at boot.",
    "nvrmfb_rgb10_swap": "Privileged choice between flipping to and copying a 30-bit frame. Every flip still passes the allocation, size and head-state checks. Copies at boot unless nvfbvrr=1.",
    "nvrmfb_vrr_pace": "Privileged frame-grid divider while a head runs at a variable rate. Clamped to 8. Disabled at boot unless nvfbvrr=1.",
    "nvrmfb_vrr": "Privileged variable-refresh policy, only effective with boot-arg nvfbvrr=1. Unknown values mean a fixed refresh.",
    "nvrmfb_vrr_steady": "Privileged switch for the even-frames rule of the variable refresh. Only effective with boot-arg nvfbvrr=1; any value just picks between a fixed and a variable refresh.",
    "nvaccel_iop_copy_retry": "Privileged bounded retry selector. Unknown values disable deferral.",
    "nvaccel_surface_wake_scope": "Privileged wake grouping. Only 1 selects keyed waits. Both wait sets can be woken.",
    "nvrmfb_vbl_queue_mask": "Privileged deferral filter for requested VBL heads only. Disabled at boot, invalid masks preserve normal delivery.",
    "nvrmfb_vbl_phase_mask": "Privileged per-head phase policy. Only a primary guard build can arm head zero at startup. Invalid or conflicting selections fail open to normal callback delivery.",
    "nvrmfb_vbl_request_mask": "Privileged callback mask for the first two heads. Values outside 0 through 3 do not mask callbacks.",
}
WRITABLE = set(DISPLAY_CONTROL_REVIEW) | {"nvaccel_igpu", "nvaccel_iop", "nvaccelfb", "nvaccel_vm_sticky", "nvaccel_iop_flip", "nvaccel_surface_gpu_on",
            "nvaccel_iop_async", "nvaccel_crc_head", "nvaccel_svdiag", "nvrmfb_agdc", "nvrmfb_vram_display_aware",
            "nvrmfb_vramtest", "nvrmfb_vramtest_mode", "nvrmfb_flip_latch", "nvrmfb_flip_lean", "nvrmfb_flip_interval",
            # Reviewed 3.2: the flip-latch rate switch (root-only). Fork: the brightness helper's saved level (root-only).
            "nvrmfb_flip_latch_auto", "nvrmfb_backlight_disk",
            # Reviewed 2.7.2: the display-link switch the boot guard manages, and the Intel panel's test attach. Both root-only.
            "nvrmfb_agdc_k5", "nmintelfb_attach",
            "nvaccel_nmframe_trace", "nvrmfb_copy_present_gpu",
            # Fork Intel-panel controls: root-only; copy/blank options default off,
            # and RAM scanout still requires an explicit lease/activation choice.
            "nvaccel_iop_memcpy", "nvaccel_iop_direct", "nvaccel_iop_blank_hold",
            "nmintelfb_agdc", "nmintelfb_ram",
            "nvrmfb_vram_prezero",
            "nvaccel_nmframe_trace", "nvrmfb_copy_present_gpu"}
# Read-only diagnostics that print physical addresses or memory: registered only with boot-arg nvrmdiag=1, root only.
PHYSICAL = {"nvrm_watchpage", "nvrm_physmap", "nvrm_pvsentinel", "nvrm_winwhy", "nvrm_pvchain", "nvrm_winraw"}
DECL = re.compile(r"SYSCTL_(?:INT|UINT|QUAD|PROC|STRING|OPAQUE|LONG|ULONG)\s*\(\s*_debug\s*,\s*OID_AUTO\s*,\s*(\w+)\s*,(.*?)\)\s*;", re.S)
FAILS = []


def arm(name, ok, detail=""):
    print(("ok   " if ok else "FAIL ") + name + (f"  [{detail}]" if detail and not ok else ""))
    if not ok:
        FAILS.append(name)


def problems(text):
    out = []
    for m in DECL.finditer(text):
        name, flags = m.group(1), m.group(2)
        if "CTLFLAG_ANYBODY" in flags:
            out.append(f"{name}: writable by any user (CTLFLAG_ANYBODY)")
        if "CTLFLAG_RW" in flags and name not in WRITABLE:
            out.append(f"{name}: writable but not on the reviewed list")
    for name in PHYSICAL:
        if f"sysctl__debug_{name}" not in text:
            continue
        regs = re.findall(rf"^.*sysctl_register_oid\(&sysctl__debug_{name}\).*$", text, re.M)
        gated = all("nv_diag_on()" in r for r in regs) or (regs and "nv_pv_start" in text and
                    re.search(r"if \(nv_diag_on\(\)\) nv_pv_start\(\)", text))
        if not gated:
            out.append(f"{name}: registered without the nvrmdiag boot-arg")
    if "nv_wm_raw_sysctl" in text and not re.search(r"nv_wm_raw_sysctl SYSCTL_HANDLER_ARGS\s*\{[^}]*NV_DIAG_ROOT_ONLY", text, re.S):
        out.append("nvrm_winraw: handler has no root check")
    if re.search(r"SYSCTL_PROC\([^;]*nvrm_\w+[^;]*CTLFLAG_RD[^;]*\)", text) and "NV_DIAG_ROOT_ONLY" not in text and "os-xnu2" in text:
        out.append("physical-memory handlers lost their root check")
    return out


allp = []
for rel in SOURCES:
    p = ROOT / rel
    arm(f"{rel} exists", p.is_file())
    if p.is_file():
        allp += [f"{rel}: {x}" for x in problems(p.read_text(errors="replace"))]
contents = "\n".join((ROOT / rel).read_text() for rel in SOURCES if (ROOT / rel).is_file())
for control in DISPLAY_CONTROL_REVIEW:
    declared = [m.group(2) for m in DECL.finditer(contents) if m.group(1) == control]
    valid = len(declared) == 1 and re.fullmatch(r'\s*CTLFLAG_RW\s*\|\s*CTLFLAG_LOCKED\s*', declared[0].split(",", 1)[0])
    arm(control + " is a single protected integer", valid and
        contents.count("SYSCTL_INT(_debug, OID_AUTO, " + control + ",") == 1 and
        contents.count("sysctl_register_oid(&sysctl__debug_" + control + ");") == 1)
    arm(control + " cannot become user writable", bool(problems(
        'SYSCTL_INT(_debug, OID_AUTO, ' + control + ', CTLFLAG_RW | CTLFLAG_ANYBODY, &value, 0, "");')))
arm("hardware VBL filtering starts disabled", contents.count("static int gVblQueueMask = 0;") == 1)
header = (ROOT / "kexts/NVRMFB/fb/nvrmfb_vbl_phase.h").read_text()
arm("hardware VBL phase check has a disabled fallback", "#else\n        (void)requests;\n        return 0;\n#endif" in header and
    "return NVRMFB_VBL_PRIMARY_GUARD && (requests == 1 || requests == 3) ? 1 : 0;" in header)
arm("hardware VBL phase check uses the approved startup policy", contents.count("static int gVblPhaseMask = NvrmVblPhase::startupMask(NVRMFB_VBL_REQUESTS);") == 1)
arm("nvrmfb_vbl_phase_mask is tied to the approved storage", any(
    m.group(1) == "nvrmfb_vbl_phase_mask" and m.group(2).partition(",")[2].partition(",")[0].strip() == "&gVblPhaseMask"
    for m in DECL.finditer(contents)))
for head in (0, 1):
    for field in ("skipped", "unarmed", "phase_checks", "phase_late", "phase_deferred"):
        name = f"nvrmfb_vbl_{field}_h{head}"
        flags = [m.group(2).split(",", 1)[0].strip() for m in DECL.finditer(contents) if m.group(1) == name]
        arm(name + " is a read-only counter", flags == ["CTLFLAG_RD | CTLFLAG_LOCKED"] and
            contents.count("SYSCTL_QUAD(_debug, OID_AUTO, " + name + ",") == 1 and
            contents.count("sysctl_register_oid(&sysctl__debug_" + name + ");") == 1)
source_key = "nvrmfb_vbl_phase_reference_source_h0"
source_flags = [m.group(2).split(",") for m in DECL.finditer(contents) if m.group(1) == source_key]
arm("primary reference source is a read-only value", len(source_flags) == 1 and
    source_flags[0][0].strip() == "CTLFLAG_RD | CTLFLAG_LOCKED" and source_flags[0][1].strip() == "&gVblReferenceSource" and
    contents.count("SYSCTL_INT(_debug, OID_AUTO, " + source_key + ",") == 1 and
    contents.count("sysctl_register_oid(&sysctl__debug_" + source_key + ");") == 1)
for field, storage in (("ready", "referenceReady"), ("checks", "referenceChecks"), ("extra", "referenceExtra")):
    name = "nvrmfb_vbl_phase_reference_" + field + "_h0"
    decls = [m.group(2).split(",") for m in DECL.finditer(contents) if m.group(1) == name]
    arm(name + " is a read-only primary counter", len(decls) == 1 and
        decls[0][0].strip() == "CTLFLAG_RD | CTLFLAG_LOCKED" and
        decls[0][1].strip() == "&gVblRequests[0]." + storage and
        contents.count("SYSCTL_QUAD(_debug, OID_AUTO, " + name + ",") == 1 and
        contents.count("sysctl_register_oid(&sysctl__debug_" + name + ");") == 1 and
        name[:-1] + "1" not in contents)
arm("every shipped sysctl is reviewed: none user-writable, writable ones listed, physical-memory ones gated",
    not allp, "; ".join(allp))
# the check itself fires (negative controls on synthetic sources)
arm("an unlisted writable sysctl is caught",
    problems("SYSCTL_INT(_debug, OID_AUTO, nv_new_knob, CTLFLAG_RW | CTLFLAG_LOCKED, &x, 0, \"x\");") != [])
arm("CTLFLAG_ANYBODY is caught",
    problems("SYSCTL_INT(_debug, OID_AUTO, nvaccel_igpu, CTLFLAG_RW | CTLFLAG_ANYBODY, &x, 0, \"x\");") != [])
arm("a physical-memory sysctl registered without the boot-arg is caught",
    problems("SYSCTL_PROC(_debug, OID_AUTO, nvrm_physmap, CTLFLAG_RD, 0, 0, h, \"A\", \"\");\n"
             "static void f(void){ sysctl_register_oid(&sysctl__debug_nvrm_physmap); }") != [])
print(f"{len(FAILS)} failed")
sys.exit(1 if FAILS else 0)
