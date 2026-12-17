# Additional display mode checks

This change uses the mode and EDID helpers from the 8e5351e1 driver history and the fork's current DVI, HDR and scanout implementations. Only the validated physical raster can be advertised. The limits of the timing range still require per-mode validation.

## Behavior

- A mode switch uses a bounded recursive display gate. It gives up after a 20,000 ms retry budget. Waiting for the display lock and waiting for an individual head are separate operations.
- The timing range reaches 1,000 Hz and 2,700 MHz. The existing flip policy still honors explicit settings and uses its high refresh threshold. The macOS timing budget keeps up to 448 out of 512 slots, prioritizing the current and boot modes and then the highest refresh rates. An oversized input above 16,384 entries is refused. Incoming order is preserved among retained entries.
- DisplayID-only modes must fit pitch, memory and head limits. DSC hints depend on DP, eDP or HDMI and on payload. TMDS DVI, analog and unknown connectors get no new hint. HiDPI flags are limited to scaled modes.
- A root-owned EDID file under `/Library/NullMoth/edid-override` can override the vendor/product match. For vendor bytes 12 34 and product bytes 78 56 the filename is `1234-5678.bin`. The file must be a regular file, not writable by the group or others, contain valid checksums for all declared EDID blocks and match the attached display. The candidate is passed to NVKMS on a separate buffer. A rejected file does not replace the recorded display.
- `nvfbsmall=1` enables smaller validated rasters. The boot choice takes precedence over the optional root-owned marker `/Library/NullMoth/nvfb-small`. A zero boot value explicitly disables them.
- `nvfbdsr=1` permits supersampled desktops on the boot raster within the existing allocation and hardware caps. `nvfbrotscale=1` permits additional even-sized rotated desktops on the supported rotation path. Both are opt-in. The head's raster and physical timing remain unchanged.
- The scaler policy learns a maximum load from a refused hardware-scaled mode. Changing displays resets the learned value. The optional `nvfbscalerprobe=1` performs NVKMS test-only submissions on eligible heads and never requests an actual mode change. Trial failures during connection loss or allocation failure do not establish a limit.

## Reproduction

Run the following on macOS with Xcode command line tools. Use a pristine 620.70.06 open-gpu-kernel-modules tree for the DVI and modeset fixtures. A tree containing the vblank patch cannot serve as its own negative control.

```sh
python3 tools/run_all_tests.py -j 2 test_fb_bounded_gate.py test_fb_dsc_connector.py test_fb_displayid_raster_offer.py test_fb_edid_override.py test_fb_highrefresh.py test_fb_hidpi_modes_flag.py test_fb_rot_scale.py test_fb_scaler_limit.py test_fb_timing_budget.py test_boot_raster_modes.py
python3 tools/test_dvi_modes.py --ogkm "$OGKM"
python3 tools/test_modeset_vblank_restore.py --ogkm "$OGKM"
bash build/fb_build.sh kexts "$OUT"
```

A successful build and isolated AuxKC link do not validate physical mode changes. Test high refresh, DSC, HDR, scaled and rotated modes, hotplug and wake on compatible hardware with a working recovery path before deployment.

## Checking both display changes together

Run `python3 -B tools/verify_nvrmfb_display.py --ogkm "$OGKM"` with a pristine NVIDIA 620.70.06 checkout. The command requires all 37 scripts. It supplies the external tree for the DVI and vblank restoration fixtures and enables sanitizer coverage for the display pool. The original ten display mode checks must be enabled in the main test runner. Any missing script, exclusion, skipped test or failure fails this run.

The same set exercises EDID override application, the optional T2751U timing and clock report, requested vblank delivery and display block replenishment. Neither a personal EDID nor a boot argument is needed for the offline fixtures. General builds retain the default clock and callback policy.
