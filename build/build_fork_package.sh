#!/bin/bash
# build_fork_package.sh <base pkgroot> <clean ogkm-620.70.06> <out dir>
#
# Builds this fork's driver package on one Intel Mac, from this checkout's HEAD:
#   NVRM.kext   build_rm620.sh + build_kms620.sh + build_nvrm.sh (NVIDIA 620.70.06 + kexts/NVRM)
# and puts it into GeekAudio's v3.4.1-geekaudio.13-stable package. NVRM is the only shipped component whose source this
# branch changes relative to that release (see docs/FORK-3.4.1.md), so every other part stays exactly as released.
# The result installs like the original package.
#
# <base pkgroot>   nvidia-macos-driver-3.4.1-nvk.tar.gz from that release, extracted (its pkgroot/).
#                  Tarball sha256: 02b3ae4048d15a7f53fed190fce948b575a77bedc6f304475a0a571bb246b030
# <clean ogkm>     git clone https://github.com/NVIDIA/open-gpu-kernel-modules at e6a2e01579fbbd1ca2ed43fef2ee2589e9bd8bd9
#                  (tag 620.70.06), with no local changes: build_rm620.sh copies it and applies kexts/NVRM's patches.
# <out dir>        work files under <out dir>/work, the package in <out dir>/pkgroot (both replaced).
#
# Needs Xcode or the Command Line Tools, git and python3. FORK_SKIP_RM=1 reuses the RM objects in <out dir>/work.
# A changed NVRMFB or NVAccel must be built with the r13 definitions, or the release's display defaults are lost:
#   FB_DEFS="-DNVRM_COPY_GPU_DEFAULT=1 -DNVRMFB_VBL_REQUESTS=3 -DNVRMFB_PREZERO_DISPLAY_RESERVE=2"
#   NVACCEL_BUFFERED_RETRY_DEFAULT=5 NVACCEL_SURFACE_WAKE_DEFAULT=1
set -euo pipefail
BASE=$(cd "${1:?base pkgroot}" && pwd); OGKM_CLEAN=$(cd "${2:?clean open-gpu-kernel-modules 620.70.06}" && pwd)
mkdir -p "${3:?out dir}"; OUT=$(cd "$3" && pwd)
HERE=$(cd "$(dirname "$0")/.." && pwd); W=$OUT/work; PKG=$OUT/pkgroot
REV=$(git -C "$HERE" rev-parse --short HEAD)
die() { echo "STOP: $*" >&2; exit 1; }
step() { echo; echo "== $*"; }

[ -f "$BASE/install.sh" ] && [ -f "$BASE/SHA256SUMS" ] && [ -d "$BASE/Library/Extensions/NVRM.kext" ] \
  || die "$BASE is not an extracted driver package (no install.sh, SHA256SUMS or NVRM.kext)"
grep -q '"release_tag": "v3.4.1-geekaudio.13-stable"' "$BASE/PACKAGE-IDENTITY.json" \
  || die "$BASE is not GeekAudio's v3.4.1-geekaudio.13-stable package"
[ -z "$(git -C "$HERE" diff --name-only 28037681 HEAD -- kexts/NVRMFB kexts/NVRM/accel plugin nvk vendor translator video package)" ] \
  || die "this branch changes more than NVRM; those parts must be rebuilt and staged too"
[ "$(git -C "$OGKM_CLEAN" rev-parse HEAD)" = e6a2e01579fbbd1ca2ed43fef2ee2589e9bd8bd9 ] \
  || die "$OGKM_CLEAN is not open-gpu-kernel-modules 620.70.06 (e6a2e015)"
[ -z "$(git -C "$OGKM_CLEAN" status --porcelain)" ] || die "$OGKM_CLEAN has local changes; build_rm620.sh needs a clean tree"
[ -z "$(git -C "$HERE" status --porcelain -- kexts vendor build package)" ] || echo "note: building with uncommitted changes in this checkout"

# The kexts are built from a copy of HEAD, so stray files in the checkout cannot leak in.
SRC=$W/src; mkdir -p "$W"
for d in src nvrm; do [ ! -e "$W/$d" ] || /bin/rm -rf "${W:?}/$d"; done   # outputs of an earlier run
mkdir -p "$SRC"
git -C "$HERE" archive HEAD kexts | tar x -C "$SRC"

step "NVRM.kext (NVIDIA RM + NVKMS 620.70.06 and kexts/NVRM)"
if [ "${FORK_SKIP_RM:-0}" != 1 ]; then
  bash "$HERE/build/build_rm620.sh" "$W" "$OGKM_CLEAN"
  bash "$HERE/build/build_kms620.sh" "$W"
fi
OGKM=$W/ogkm-620.70.06; [ -f "$OGKM/.nm-source.json" ] || die "no patched NVIDIA tree in $OGKM (run without FORK_SKIP_RM)"
bash "$HERE/build/build_nvrm.sh" "$SRC/kexts/NVRM" "$OGKM" "$W/nvrm"

step "package: the r13 package with NVRM.kext replaced"
[ ! -e "$PKG" ] || /bin/rm -rf "${PKG:?}"
ditto "$BASE" "$PKG"
put() { # put <built file> <path in the package>: the binary only; the package's Info.plist stays
  [ -f "$PKG/$2" ] || die "the base package has no $2"; cp "$1" "$PKG/$2"; }
put "$W/nvrm/NVRM.kext/Contents/MacOS/NVRM"           Library/Extensions/NVRM.kext/Contents/MacOS/NVRM
codesign --force -s - "$PKG/Library/Extensions/NVRM.kext" >/dev/null 2>&1 \
  && codesign --verify --strict "$PKG/Library/Extensions/NVRM.kext" || die "cannot sign NVRM.kext"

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
step "package check"
bash "$HERE/package/check_package.sh" "$PKG" --nvk 2>&1 | grep -E "STOP|FAIL" || true

step "built from $REV: NVRM $(dwarfdump --uuid "$PKG/Library/Extensions/NVRM.kext/Contents/MacOS/NVRM" | awk '{print $2; exit}')"
echo "package: $PKG"
echo "install: cd \"$PKG\" && sudo ./install.sh --dlss=yes --webkit-fixup=auto --efi-target disk0s1"
