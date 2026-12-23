#!/bin/bash
# build_fork_package.sh <base pkgroot> <deps dir> <out dir>
#
# Builds this fork's driver package on one Intel Mac from this checkout's committed HEAD. The only GeekAudio binary is the CUDA archive below:
# the base is HighDelay's official 3.4 package, and these parts are compiled here and replace the ones in it:
#   NVRM, NVRMFB, NVAccel (15 and 26), NVRMAGDC, the Metal plugin, the shader translator, nvmtl-air-dis, the video codec
#   library and its encode companion, NVK with the Minecraft and Wine frontends, Zink/CGL/GLD with their probes, the
#   Vulkan loader, nvmtl-smi, nvmtl-boost, the DLSS cache tools, NMXAudio, NMIntelFB, NMGopFB, NMHDA, NMKbdBacklight, NMSMN
#   and RyzenAdj.
# The package has every file of NullMoth's 3.4.1 release at the same path (build/match_release_layout.py), plus this fork's.
# docs/FORK-3.4.1.md lists what is still taken from the base. Nothing is installed.
#
# <base pkgroot>  pkgroot/ of nvidia-macos-driver-3.4-nvk.tar.gz (HighDelay release v3.4-nvk), extracted
# <deps dir>      source trees, each at the pinned commit:
#   ogkm620          NVIDIA/open-gpu-kernel-modules 620.70.06, clean    ogkm610       the same, 610.57.04
#   mesa, mesa-zink  two Mesa checkouts holding nvk/MESA_BASE           nvenc         see video/nvenc-source.json
#   Vulkan-Headers   KhronosGroup/Vulkan-Headers                        webkit-spi    CMBaseObjectSPI.h, VTVideoDecoderSPI.h
#   liberator, freebsd-src   see kexts/NMXAudio/build.sh                MacKernelSDK  acidanthera/MacKernelSDK
#   lilu, virtualsmc Lilu and VirtualSMC 1.3.8 sources                  ryzenadj      FlyGoat/RyzenAdj v0.19.0
#   official-341/x/pkgroot   NullMoth's nullmoth-nvidia-3.4.1.tar.gz, extracted
# <out dir>       a part that is already there is reused: use a new folder after changing source. The package is
#                 <out dir>/pkgroot and <out dir>/nvidia-macos-driver-3.4.1-fork.tar.gz (both replaced).
#
# Tools: the Command Line Tools, plus the environment build_nvk.sh describes (NVK_PATH, PKG_CONFIG_PATH, NVK_SYSROOT,
# LIBCLANG_PATH, SDKROOT); NVK_PATH also needs cargo (Rust 1.98.1), cmake, ninja and python3 3.11 or later.
set -euo pipefail
BASE=$(cd "${1:?base pkgroot}" && pwd); DEPS=$(cd "${2:?deps dir}" && pwd); mkdir -p "${3:?out dir}"; OUT=$(cd "$3" && pwd)
HERE=$(cd "$(dirname "$0")/.." && pwd); cd "$HERE"
export PATH="${NVK_PATH:?see the header of build/build_nvk.sh}:$PATH" VULKAN_HEADERS=$DEPS/Vulkan-Headers/include
export ZINK_BUILD_JOBS=${ZINK_BUILD_JOBS:-${NVK_JOBS:-4}}
BUNDLES=Library/GPUBundles
die() { echo "STOP: $*" >&2; exit 1; }
step() { echo; echo "== $*"; }
have() { [ -e "$1" ] && { echo "reused: ${1#"$OUT"/}"; return 0; }; return 1; }
sign() { codesign --force --sign - --timestamp=none "$1" 2>/dev/null; codesign --verify --strict "$1"; }

grep -q '"release_tag": "v3.4-nvk"' "$BASE/PACKAGE-IDENTITY.json" \
  && grep -q '"repository": "https://github.com/HighDelay/' "$BASE/PACKAGE-IDENTITY.json" \
  || die "$BASE is not HighDelay's official v3.4-nvk package"
[ -z "$(git status --porcelain --untracked-files=no)" ] || die "commit your changes first; the package records HEAD"
REV=$(git rev-parse HEAD)
OGKM=$OUT/kernel/ogkm-620.70.06

step "kernel extensions"
if ! have "$OUT/kernel/nvrm/NVRM.kext"; then
  mkdir -p "$OUT/kernel"
  bash build/build_rm620.sh "$OUT/kernel" "$DEPS/ogkm620"
  bash build/build_kms620.sh "$OUT/kernel"
  bash build/build_nvrm.sh kexts/NVRM "$OGKM" "$OUT/kernel/nvrm"
fi
# The compile-time defaults of GeekAudio's v3.4.1-geekaudio.13-stable; without them its display defaults are lost.
have "$OUT/kernel/fb/NVRMFB.kext" || OGKM=$OGKM \
  FB_DEFS="-DNVRM_COPY_GPU_DEFAULT=1 -DNVRMFB_VBL_REQUESTS=3 -DNVRMFB_PREZERO_DISPLAY_RESERVE=2" \
  bash build/fb_build.sh kexts "$OUT/kernel/fb"
have "$OUT/kernel/acc/26/NVAccel.kext" || NVACCEL_BUFFERED_RETRY_DEFAULT=5 NVACCEL_SURFACE_WAKE_DEFAULT=1 OGKM=$OGKM \
  bash build/accel_build_all.sh kexts/NVRM "$OUT/kernel/acc"
have "$OUT/agdc/NVRMAGDC.kext" || bash build/build_agdc.sh "$HERE/kexts/NVRMAGDC" "$OUT/agdc"

step "Metal plugin, translator and video codecs"
if ! have "$OUT/plugin/NVMTLDriver"; then
  mkdir -p "$OUT/plugin"
  (cd plugin && xcrun clang -arch x86_64 -mmacosx-version-min=15.0 -bundle -fobjc-arc -O2 -DNVMTL_RELEASE=1 \
    -Wno-protocol -Wno-incomplete-implementation -Werror=unguarded-availability-new -I"$VULKAN_HEADERS" \
    -o "$OUT/plugin/NVMTLDriver" NVMTLDevice.m nvmtl_dlss.c dlss/elfhost.c dlss/lnxlibc.c -framework Foundation \
    -framework Metal -framework IOSurface -framework IOKit -framework CoreFoundation -framework MetalFX -liconv) \
    2> "$OUT/plugin/build.err" || { grep ' error:' "$OUT/plugin/build.err" | head -20; exit 1; }
  bash build/warn_ceiling.sh plugin "$(grep -c ': warning:' "$OUT/plugin/build.err" || true)" "$OUT/plugin/build.err"
fi
strings -a "$OUT/plugin/NVMTLDriver" > "$OUT/plugin/strings.txt"
grep -q 'NVMTL_FLAVOR=release' "$OUT/plugin/strings.txt" && ! grep -qE 'NVMTL_FLAVOR=dev|nvmtl-(dump|trace|passtime)-request' \
  "$OUT/plugin/strings.txt" || die "the plugin is not a release build"
if ! have "$OUT/xlate/libnvmtl_translate.dylib"; then
  X=$OUT/xlate; mkdir -p "$X/src"; git archive HEAD translator | tar x -C "$X/src"
  (cd "$X/src/translator" && RUSTFLAGS="--remap-path-prefix=$X/src/translator=/src --remap-path-prefix=${CARGO_HOME:-$HOME/.cargo}=/cargo --remap-path-prefix=$HOME=/build" \
    cargo build --release --target x86_64-apple-darwin --manifest-path wrapper/Cargo.toml --target-dir "$X/target")
  L=$X/libnvmtl_translate.dylib; cp "$X/target/x86_64-apple-darwin/release/libnvmtl_translate.dylib" "$L.tmp"
  strip -S "$L.tmp"; install_name_tool -id @rpath/libnvmtl_translate.dylib "$L.tmp"; sign "$L.tmp"; mv "$L.tmp" "$L"
fi
have "$OUT/codec/NVENC-BUILD.json" || python3 build/build_nvenc.py "$DEPS/nvenc" "$OUT/codec" --fetch
mkdir -p "$OUT/small"
have "$OUT/small/nvmtl-air-dis" || bash build/build_air_dis.sh "$OUT/small"
have "$OUT/small/libnvenc_dynamic_boost.dylib" || bash tools/nvmtl-boost/build_encode_dynamic.sh "$DEPS/ogkm610" \
  "$DEPS/webkit-spi" "$OUT/small/libnvenc_dynamic_boost.dylib"

step "optional kexts and tools"
have "$OUT/nmxaudio/BUILD-INFO.txt" || bash kexts/NMXAudio/build.sh "$DEPS/liberator" "$DEPS/freebsd-src" "$HERE" "$OUT/nmxaudio"
P=$OUT/parts; mkdir -p "$P/NMHDA" "$P/NMKbdBacklight" "$P/lilu-sdk.kext/Contents"
ln -sfn "$DEPS/lilu/Lilu" "$P/lilu-sdk.kext/Contents/Resources"   # what a DEBUG Lilu.kext carries
have "$P/NMHDA/NMHDA.kext" || bash kexts/NMHDA/build.sh "$P/lilu-sdk.kext" "$DEPS/MacKernelSDK" "$P/NMHDA"
have "$P/NMKbdBacklight/NMKbdBacklight.kext" || bash kexts/NMKbdBacklight/build.sh "$P/lilu-sdk.kext" "$DEPS/virtualsmc" \
  "$DEPS/MacKernelSDK" "$P/NMKbdBacklight"
have "$P/NMSMN/NMSMN.kext" || bash kexts/NMSMN/build.sh "$P/NMSMN" 15.0
have "$P/ryzenadj/ryzenadj" || bash tools/ryzenadj-macos/build.sh "$DEPS/ryzenadj" "$P/ryzenadj"

step "NVK and what is built on it"
N=$OUT/nvk/libvulkan_nouveau.dylib
have "$N" || bash build/build_nvk.sh "$DEPS/mesa" "$DEPS/ogkm610" "$OUT/nvk" 3.1
# Signed before anything copies it: the packages below record its hash.
codesign --verify --strict "$N" 2>/dev/null || sign "$N"
have "$OUT/small/nvmtl-smi" || { OGKM=$OGKM bash tools/nvmtl-smi/build.sh "$OUT/nvk/mesa" "$OUT/small/nvmtl-smi"; sign "$OUT/small/nvmtl-smi"; }
have "$OUT/small/nvmtl-boost" || { bash tools/nvmtl-boost/build.sh "$OUT/nvk/mesa" "$OUT/small/nvmtl-boost"; sign "$OUT/small/nvmtl-boost"; }
have "$OUT/loader/libvulkan.1.dylib" || bash build/build_vulkan_loader.sh "$OUT/loader"
have "$OUT/minecraft" || python3 nvk/native-macos/build.py --output "$OUT/minecraft" --renderer "$N" --headers "$VULKAN_HEADERS" >/dev/null
have "$OUT/wine-frontend" || python3 nvk/wine-macos/build.py --output "$OUT/wine-frontend" \
  --renderer "$OUT/minecraft/lib/libnvk_renderer.dylib" --headers "$VULKAN_HEADERS" >/dev/null
have "$OUT/wine-provider" || python3 nvk/wine-macos/provider.py --base "$BASE/$BUNDLES/nvmtl/wine" --frontend "$OUT/wine-frontend" \
  --renderer-source "$N" --output "$OUT/wine-provider"
have "$OUT/zink/libnvk_zink.dylib" || bash build/build_zink.sh "$DEPS/mesa-zink" "$OUT/zink-build" "$OUT/zink"
if ! have "$OUT/zink/NVKZinkGLDriver.bundle"; then
  python3 build/build_zink_vulkan.py "$OUT/zink" --renderer "$N" --headers "$VULKAN_HEADERS" >/dev/null
  bash build/build_cgl_zink.sh "$OUT/zink" "$OUT/cgl-build"
  bash build/build_gld_bridge.sh "$OUT/zink" "$OUT/gld-build"
fi

step "package"
for d in input staged pkgroot pkgroot-build-records; do [ ! -e "$OUT/$d" ] || /bin/rm -rf "${OUT:?}/$d"; done
cp -cR "$BASE" "$OUT/input"
export OGKM=$(cd "$DEPS/ogkm620" && pwd -P)   # package_zink.stage builds NMIntelFB, which insists on the unpatched tree
python3 - "$HERE" "$OUT/input" <<'PY'
# The base with this branch's installer files, version and runtime defaults.
import json, shutil, sys
from pathlib import Path
here, root = Path(sys.argv[1]), Path(sys.argv[2])
sys.path.insert(0, str(here / 'build'))
import stage_package as stage
stage.verify_manifest(root)
# Without the base's copies, package_zink.stage compiles both panel kexts from this checkout.
for name in ('NMIntelFB', 'NMGopFB'):
    shutil.rmtree(root / 'Optional' / (name + '.kext'))
for name in ('install.sh', 'uninstall.sh', 'Install.command', 'Uninstall.command', 'Verify.command', 'ai_install.sh',
             'dlss_fetch.sh', 'sums_complete.sh', 'verify_webkit_runtime.sh', 'lang/en.sh', 'lang/zh.sh', 'lang/vi.sh'):
    (root / name).parent.mkdir(exist_ok=True)
    stage.replace_file(here / 'package' / name, root / name)
    (root / name).chmod(0o644 if name.startswith('lang/') else 0o755)
(root / 'VERSION').write_text('3.4.1\n')
conf = root / 'Library/GPUBundles/nvmtl/nvrm610.conf'
defaults = json.loads((here / 'build/geekaudio-341-r9.json').read_text())['defaults']
text = conf.read_text()
stage.require(not any(key + '=' in text for key in defaults), 'the base already sets a WindowServer or 10-bit default')
conf.write_text(text.rstrip('\n') + "\n\n# WindowServer submission and 10-bit video defaults of GeekAudio's 3.4.1 release.\n"
                + ''.join(f'{k}={v}\n' for k, v in defaults.items()))
stage.write_manifest(root)
PY
K=$OUT/kernel
python3 build/stage_package.py "$OUT/input" "$OUT/staged" --plugin "$OUT/plugin/NVMTLDriver" \
  --translator "$OUT/xlate/libnvmtl_translate.dylib" --air-dis "$OUT/small/nvmtl-air-dis" --nvrm "$K/nvrm/NVRM.kext" \
  --framebuffer "$K/fb/NVRMFB.kext" --agdc "$OUT/agdc/NVRMAGDC.kext" --accel-26 "$K/acc/26/NVAccel.kext" \
  --accel-15 "$K/acc/15/NVAccel.kext" --minecraft-runtime "$OUT/minecraft" --wine-runtime "$OUT/wine-provider" \
  --encode-boost "$OUT/small/libnvenc_dynamic_boost.dylib" --video-runtime "$OUT/codec" --nvk "$N" \
  --vulkan-loader "$OUT/loader/libvulkan.1.dylib" --nvmtl-smi "$OUT/small/nvmtl-smi" --boost "$OUT/small/nvmtl-boost"
python3 - "$HERE" "$OUT" "$REV" "$DEPS/official-341/x/pkgroot" <<'PY'
import json, plistlib, sys
from pathlib import Path
here, out, rev = Path(sys.argv[1]), Path(sys.argv[2]), sys.argv[3]
sys.path.insert(0, str(here / 'build'))
import match_release_layout, package_zink, stage_package as stage
root = package_zink.stage(out / 'staged', out / 'zink', out / 'pkgroot', native_gld=True,
                          records=out / 'pkgroot-build-records', audio_build=out / 'nmxaudio')
# r13's fallback personality for the desktop framebuffer (build/package_geekaudio_r13.py).
fb = root / stage.FRAMEBUFFER
plist = fb / 'Contents/Info.plist'
info = plistlib.loads(plist.read_bytes())
people = info['IOKitPersonalities']
people['NVRMFBDesktop'] = dict(people['NVRMFB'], IOClass='NVRMAMDCompatFramebuffer', IOProbeScore=1100)
plist.write_bytes(plistlib.dumps(info, sort_keys=False))
for kext in (fb, root / stage.NVRM, root / stage.AGDC):
    stage.run('codesign', '--force', '--sign', '-', '--timestamp=none', kext)
    stage.run('codesign', '--verify', '--strict', kext)
version = next(l for l in (here / 'build/build_vulkan_loader.sh').read_text().splitlines() if l.startswith('TAG=v'))[5:]
match_release_layout.add(root, Path(sys.argv[4]), out / 'parts', out / 'nmxaudio', version)
path = root / 'PACKAGE-IDENTITY.json'
identity = json.loads(path.read_text())
identity.update(repository='https://github.com/Druboo666/nvidia-macos-driver-nvk', release_tag='fork/3.4.1-geekaudio',
                source_commit=rev)
identity['components_sha256'] = {name: stage.digest(root / name) for name in identity['components_sha256']}
path.write_text(json.dumps(identity, indent=2) + '\n')
stage.write_manifest(root)
stage.validate_links(root); stage.validate_modeset_abi(root); stage.validate_native_gld(root)
stage.validate_video_runtime(root, inherited=True); stage.verify_manifest(root / stage.WINE)
PY

step "checks"
PKG=$OUT/pkgroot
(cd "$PKG" && shasum -a 256 --strict -c SHA256SUMS --quiet) || die "SHA256SUMS does not verify"
bash "$PKG/sums_complete.sh" "$PKG"
# check_package.sh refuses two things this package carries on purpose: ELF files (NVIDIA's GSP firmware, which must be byte
# for byte the base's) and a bundled Hackintosh-cuda (match_release_layout.py pins its hash).
diff -r "$BASE/Users/Shared/nvfw" "$PKG/Users/Shared/nvfw" || die "the firmware differs from the base package"
bash package/check_package.sh "$PKG" > "$OUT/check.log" 2>&1 || true
if grep -E 'STOP|FAIL' "$OUT/check.log" | grep -vE 'STOP: Users/Shared/nvfw/nvidia/[0-9.]+/gsp_[a-z0-9]+\.bin is a Linux ELF|bundled Hackintosh-cuda files'; then die "package check failed"; fi
if LC_ALL=C grep -rlF "$HOME" "$PKG"; then die "the files above hold a path of this Mac"; fi
T=$OUT/nvidia-macos-driver-3.4.1-fork.tar.gz
COPYFILE_DISABLE=1 tar -czf "$T.tmp" --uid 0 --gid 0 --uname root --gname wheel -C "$OUT" pkgroot && mv "$T.tmp" "$T"
echo "built from $REV"; shasum -a 256 "$T"
echo "install: cd \"$PKG\" && sudo ./install.sh"
