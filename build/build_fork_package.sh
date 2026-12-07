#!/bin/bash
# build_fork_package.sh <base pkgroot> <clean ogkm-620.70.06> <out dir>
#
# Builds this fork's driver package on one Intel Mac, from this checkout's HEAD:
#   NVRM.kext                 build_rm620.sh + build_kms620.sh + build_nvrm.sh (NVIDIA 620.70.06 + kexts/NVRM)
#   NVRMFB.kext               fb_build.sh
#   NVAccel.kext (15 and 26)  accel_build_all.sh
#   libnvencvt.dylib          vendor/nvenc, the same compile as build_nvencvt.sh but local (no build host)
# and stages them over the official HighDelay 3.2 package, which carries everything this fork did not change
# (Mesa/NVK, the Metal plugin, firmware, installer). The result installs like the official package:
#   cd <out dir>/pkgroot && sudo ./install.sh --dlss=yes --webkit-fixup=auto --efi-target disk0s1
#
# <base pkgroot>   nvidia-macos-driver-3.2-nvk.tar.gz from HighDelay's v3.2-nvk release, extracted (its pkgroot/);
#                  check it first with its own Verify.command. Release digest of the tarball: 18233f37...
# <clean ogkm>     git clone https://github.com/NVIDIA/open-gpu-kernel-modules at e6a2e01579fbbd1ca2ed43fef2ee2589e9bd8bd9
#                  (tag 620.70.06), with no local changes: build_rm620.sh copies it and applies kexts/NVRM's patches.
# <out dir>        work files under <out dir>/work, the package in <out dir>/pkgroot (both replaced).
#
# Needs Xcode or the Command Line Tools, git and python3. NVRM's RM build takes a long time the first time; the work
# folder keeps its objects, so a second run with the same NVIDIA tree is quicker.
# FORK_SKIP_RM=1 reuses <out dir>/work/ogkm-620.70.06 as it is (NVRMFB and NVAccel need only its patched headers).
set -euo pipefail
BASE=$(cd "${1:?base pkgroot}" && pwd); OGKM_CLEAN=$(cd "${2:?clean open-gpu-kernel-modules 620.70.06}" && pwd)
mkdir -p "${3:?out dir}"; OUT=$(cd "$3" && pwd)
HERE=$(cd "$(dirname "$0")/.." && pwd); W=$OUT/work; PKG=$OUT/pkgroot
REV=$(git -C "$HERE" rev-parse --short HEAD)
die() { echo "STOP: $*" >&2; exit 1; }
step() { echo; echo "== $*"; }

[ -f "$BASE/install.sh" ] && [ -f "$BASE/SHA256SUMS" ] && [ -d "$BASE/Library/Extensions/NVRM.kext" ] \
  || die "$BASE is not an extracted driver package (no install.sh, SHA256SUMS or NVRM.kext)"
grep -q '"package_version": "3.2"' "$BASE/PACKAGE-IDENTITY.json" 2>/dev/null || echo "note: the base package does not say version 3.2"
[ "$(git -C "$OGKM_CLEAN" rev-parse HEAD)" = e6a2e01579fbbd1ca2ed43fef2ee2589e9bd8bd9 ] \
  || die "$OGKM_CLEAN is not open-gpu-kernel-modules 620.70.06 (e6a2e015)"
[ -z "$(git -C "$OGKM_CLEAN" status --porcelain)" ] || die "$OGKM_CLEAN has local changes; build_rm620.sh needs a clean tree"
[ -z "$(git -C "$HERE" status --porcelain -- kexts vendor build package)" ] || echo "note: building with uncommitted changes in this checkout"

# The kexts are built from a copy of HEAD, so stray files in the checkout cannot leak in.
SRC=$W/src; mkdir -p "$W"
for d in src nvrm fb acc nvencvt; do [ ! -e "$W/$d" ] || /bin/rm -rf "${W:?}/$d"; done   # outputs of an earlier run
mkdir -p "$SRC"
git -C "$HERE" archive HEAD kexts vendor/nvenc | tar x -C "$SRC"

step "NVRM.kext (NVIDIA RM + NVKMS 620.70.06 and kexts/NVRM)"
if [ "${FORK_SKIP_RM:-0}" != 1 ]; then
  bash "$HERE/build/build_rm620.sh" "$W" "$OGKM_CLEAN"
  bash "$HERE/build/build_kms620.sh" "$W"
fi
OGKM=$W/ogkm-620.70.06; [ -f "$OGKM/.nm-source.json" ] || die "no patched NVIDIA tree in $OGKM (run without FORK_SKIP_RM)"
bash "$HERE/build/build_nvrm.sh" "$SRC/kexts/NVRM" "$OGKM" "$W/nvrm"

step "NVRMFB.kext"
OGKM=$OGKM bash "$HERE/build/fb_build.sh" "$SRC/kexts" "$W/fb"

step "NVAccel.kext for macOS 15 and 26"
OGKM=$OGKM bash "$HERE/build/accel_build_all.sh" "$SRC/kexts/NVRM" "$W/acc"

step "libnvencvt.dylib (vendor/nvenc)"
# The headers and pins of build_nvencvt.sh / video/nvenc-source.json, fetched once into the work folder.
H=$W/nvencvt-headers; mkdir -p "$H"
fetch() { local d=$1 u=$2 r=$3; shift 3
  [ -d "$H/$d/.git" ] || { git clone -q --filter=blob:none --no-checkout "$u" "$H/$d"; git -C "$H/$d" sparse-checkout set "$@"; }
  git -C "$H/$d" fetch -q --depth 1 origin "$r" 2>/dev/null || git -C "$H/$d" fetch -q --tags origin
  git -C "$H/$d" checkout -q "$r" 2>/dev/null || git -C "$H/$d" checkout -q FETCH_HEAD; }
fetch ogkm https://github.com/NVIDIA/open-gpu-kernel-modules.git 610.57.04 src/common/sdk/nvidia/inc src/nvidia/arch/nvalloc/unix/include
fetch ogd https://github.com/NVIDIA/open-gpu-doc.git 9fdf5c4062007929d9f4e6cbad9c9771fe61b880 classes/video
mkdir -p "$H/webkit-spi"
for f in CMBaseObjectSPI.h VTVideoDecoderSPI.h; do
  [ -s "$H/webkit-spi/$f" ] || curl -fsSL -o "$H/webkit-spi/$f" \
    "https://raw.githubusercontent.com/WebKit/WebKit/3bfbc200370710495ffa440abdd31b943c83ad7a/Source/ThirdParty/libwebrtc/Source/webrtc/webkit_sdk/WebKit/$f"
done
mkdir -p "$W/nvencvt"
(cd "$SRC/vendor/nvenc" && xcrun clang -arch x86_64 -mmacosx-version-min=15.0 -O2 -Wall -fvisibility=hidden -dynamiclib -install_name @rpath/libnvencvt.dylib \
  -DNVENC_VERSION="\"fork-$REV\"" -o "$W/nvencvt/libnvencvt.dylib" vt/nvencvt.c vt/nvencvt_dec.c src/*.c -I src \
  -I "$H/webkit-spi" -I "$H/ogkm/src/common/sdk/nvidia/inc" -I "$H/ogkm/src/nvidia/arch/nvalloc/unix/include" \
  -I "$H/ogd/classes/video" -Werror=unguarded-availability-new \
  -framework IOKit -framework CoreFoundation -framework CoreMedia -framework CoreVideo -framework VideoToolbox \
  -framework Accelerate -framework IOSurface 2>"$W/nvencvt/build.err") || { grep ' error:' "$W/nvencvt/build.err" | head -20; exit 1; }
bash "$HERE/build/warn_ceiling.sh" nvencvt "$(grep -c ': warning:' "$W/nvencvt/build.err" || true)" "$W/nvencvt/build.err" || exit 4
[ "$(vtool -show-build "$W/nvencvt/libnvencvt.dylib" | awk '/minos/{print $2; exit}')" = 15.0 ] || die "libnvencvt minos is not 15.0"
want="_NVDecVT_CreateInstance _NVEncVT_CreateInstance _NVEncVT_Register _NVEncVT_RegisterDecoders"
have=$(nm -gU "$W/nvencvt/libnvencvt.dylib" | awk '{print $3}' | sort | tr '\n' ' ' | sed 's/ $//')
[ "$have" = "$want" ] || die "libnvencvt exports [$have], want [$want]"

step "package: the 3.2 package with these four parts replaced"
[ ! -e "$PKG" ] || /bin/rm -rf "${PKG:?}"
ditto "$BASE" "$PKG"
put() { # put <built file> <path in the package>: the binary only; the package's Info.plist (version 3.2) stays
  [ -f "$PKG/$2" ] || die "the base package has no $2"; cp "$1" "$PKG/$2"; }
put "$W/nvrm/NVRM.kext/Contents/MacOS/NVRM"           Library/Extensions/NVRM.kext/Contents/MacOS/NVRM
put "$W/fb/NVRMFB.kext/Contents/MacOS/NVRMFB"         Library/Extensions/NVRMFB.kext/Contents/MacOS/NVRMFB
put "$W/acc/26/NVAccel.kext/Contents/MacOS/NVAccel"   Library/Extensions/NVAccel.kext/Contents/MacOS/NVAccel
put "$W/acc/26/NVAccel.kext/Contents/MacOS/NVAccel"   Library/NullMoth/kexts/26/NVAccel.kext/Contents/MacOS/NVAccel
put "$W/acc/15/NVAccel.kext/Contents/MacOS/NVAccel"   Library/NullMoth/kexts/15/NVAccel.kext/Contents/MacOS/NVAccel
put "$W/nvencvt/libnvencvt.dylib"                     Library/GPUBundles/NVMTLDriver.bundle/Contents/MacOS/libnvencvt.dylib
for k in Library/Extensions/NVRM.kext Library/Extensions/NVRMFB.kext Library/Extensions/NVAccel.kext \
         Library/NullMoth/kexts/26/NVAccel.kext Library/NullMoth/kexts/15/NVAccel.kext; do
  codesign --force -s - "$PKG/$k" >/dev/null 2>&1 && codesign --verify --strict "$PKG/$k" || die "cannot sign $k"
done
# the plugin bundle's seal covers libnvencvt (package/finish_package.sh seals it the same way)
B=Library/GPUBundles/NVMTLDriver.bundle
codesign --force -s - --deep "$PKG/$B" >/dev/null 2>&1 && codesign --verify --deep --strict "$PKG/$B" || die "cannot reseal $B"

# SHA256SUMS: every listed file gets its current hash; PACKAGE-IDENTITY.json: every file hash it names, then its own line
python3 - "$PKG" <<'EOF'
import hashlib, json, os, sys
P = sys.argv[1]
h = lambda r: hashlib.sha256(open(os.path.join(P, r), 'rb').read()).hexdigest()
pid = os.path.join(P, 'PACKAGE-IDENTITY.json'); j = json.load(open(pid)); fixed = []
def walk(o):
    if isinstance(o, dict):
        for k, v in o.items():
            if isinstance(v, str) and len(v) == 64 and os.path.isfile(os.path.join(P, k)):
                if h(k) != v: o[k] = h(k); fixed.append(k)
            else: walk(v)
    elif isinstance(o, list):
        for x in o: walk(x)
walk(j)
with open(pid, 'w') as f: json.dump(j, f, indent=2); f.write('\n')
out = []
for line in open(os.path.join(P, 'SHA256SUMS'), encoding='utf-8'):
    line = line.rstrip('\n')
    if len(line) > 66 and not line.startswith('\\') and not line.startswith('#'):
        name = line[66:]; rel = name[2:] if name.startswith('./') else name
        if os.path.isfile(os.path.join(P, rel)): line = h(rel) + line[64:]
    out.append(line)
open(os.path.join(P, 'SHA256SUMS'), 'w', encoding='utf-8').write('\n'.join(out) + '\n')
print('identity entries updated:', len(fixed))
EOF
(cd "$PKG" && shasum -a 256 --strict -c SHA256SUMS >/dev/null) || die "SHA256SUMS does not verify"
bash "$HERE/package/sums_complete.sh" "$PKG" || die "SHA256SUMS does not cover every file"
step "package check (the official 3.2 package itself reports 3 STOPs: Ryzen parts and two firmware files)"
bash "$HERE/package/check_package.sh" "$PKG" --nvk 2>&1 | grep -E "STOP|FAIL" || true

step "built from $REV"
for f in Library/Extensions/NVRM.kext/Contents/MacOS/NVRM Library/Extensions/NVRMFB.kext/Contents/MacOS/NVRMFB \
         Library/Extensions/NVAccel.kext/Contents/MacOS/NVAccel Library/GPUBundles/NVMTLDriver.bundle/Contents/MacOS/libnvencvt.dylib; do
  printf '  %-12s %s\n' "$(basename "$f")" "$(dwarfdump --uuid "$PKG/$f" | awk '{print $2; exit}')"
done
echo "package: $PKG"
echo "install: cd \"$PKG\" && sudo ./install.sh --dlss=yes --webkit-fixup=auto --efi-target disk0s1"
