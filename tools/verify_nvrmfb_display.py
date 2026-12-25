import argparse
import os
from pathlib import Path
import re
import runpy
import subprocess
import sys


TOOLS = Path(__file__).resolve().parent
CHECKS = (
    "test_fb_boot_retry.py",
    "test_fb_boot_scanout.py",
    "test_fb_bounded_gate.py",
    "test_fb_console_scanout.py",
    "test_fb_ddc.py",
    "test_fb_displayid_raster_offer.py",
    "test_fb_dsc_connector.py",
    "test_fb_edid_override.py",
    "test_fb_highrefresh.py",
    "test_fb_hidpi_modes_flag.py",
    "test_fb_hotplug_poll.py",
    "test_fb_timing_budget.py",
    "test_fb_vrr.py",
    "test_vrr_present.py",
    "test_fb_rgb10_swap.py",
    "test_fb_rot_scale.py",
    "test_fb_scaler_limit.py",
    "test_fb_hdr.py",
    "test_nvrmfb_s3_edid.py",
    "test_hwvbl_retry.py",
    "test_vbl_period_highrefresh.py",
    "test_modeset_vblank_restore.py",
    "test_buffered_copy_present.py",
    "test_display_head_concurrency.py",
    "test_nvrmfb_open_survives_failed_modeset.py",
    "test_start_rate.py",
    "test_dvi_modes.py",
    "test_boot_raster_modes.py",
    "test_physical_vblank_trace.py",
    "test_vblank_requests.py",
    "test_fb_override_apply.py",
    "test_t2751u_timing.py",
    "test_t2751u_vbl.py",
    "test_prezero_limits.py",
    "test_surfin_stage_prezero.py",
    "test_sysctl_allowlist.py",
    "test_vram_display_budget.py",
    "test_vram_holes.py",
    "test_prezero_display_reserve.py",
)
WITH_TREE = {"test_dvi_modes.py", "test_modeset_vblank_restore.py"}


def preflight(tools, tree):
    if len(CHECKS) != 39 or len(set(CHECKS)) != len(CHECKS):
        raise ValueError("Expected 39 distinct display checks")
    absent = [name for name in CHECKS if not (tools / name).is_file()]
    if absent:
        raise ValueError("Missing display checks " + ", ".join(absent))
    runner = runpy.run_path(str(tools / "run_all_tests.py"))
    excluded = set(CHECKS).intersection(runner["NOT_TAKEN"])
    inputs = set(CHECKS).intersection(runner["NEEDS_INPUT"]).difference(WITH_TREE)
    if excluded or inputs:
        raise ValueError("Display checks excluded or lacking inputs " + ", ".join(sorted(excluded | inputs)))
    version = (tree / "version.mk").read_text()
    if not re.search(r"^NVIDIA_VERSION[ \t]*=[ \t]*620\.70\.06[ \t]*$", version, re.M):
        raise ValueError("Expected a pristine open-gpu-kernel-modules 620.70.06 tree")
    for name in ("kapi/interface/nvkms-kapi.h", "src/nvkms-modeset.c"):
        if not (tree / "src" / "nvidia-modeset" / name).is_file():
            raise ValueError("Missing NVIDIA source " + name)


def main():
    parser = argparse.ArgumentParser(description="Run all 39 offline NVRMFB display checks with no exclusions.")
    parser.add_argument("--ogkm", type=Path, required=True, help="Pristine open-gpu-kernel-modules 620.70.06 tree")
    tree = parser.parse_args().ogkm.resolve()
    preflight(TOOLS, tree)
    env = dict(os.environ, OGKM=str(tree), PREZERO_SANITIZE="1")
    env.pop("PYTHONOPTIMIZE", None)
    failures = []
    for name in CHECKS:
        args = [sys.executable, "-B", str(TOOLS / name)]
        if name in WITH_TREE:
            args += ["--ogkm", str(tree)]
        try:
            case = subprocess.run(args, cwd=TOOLS.parent, env=env, timeout=600, capture_output=True, text=True)
            output = case.stdout + case.stderr
            ok = case.returncode == 0 and not re.search(r"^\s*(skip(?:ped)?|not run|not taken)\b", output, re.I | re.M)
        except subprocess.TimeoutExpired:
            output, ok = "Timed out", False
        if not ok:
            failures.append(name)
        print("PASS" if ok else "FAIL", name, flush=True)
        if output.strip():
            print(output.rstrip(), flush=True)
    print(f"Display checks {len(CHECKS) - len(failures)}/{len(CHECKS)} passed", flush=True)
    return int(bool(failures))


if __name__ == "__main__":
    sys.exit(main())
