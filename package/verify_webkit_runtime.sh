#!/bin/bash
set -euo pipefail
export PATH=/usr/bin:/bin:/usr/sbin:/sbin
here=$(cd "$(dirname "$0")" && pwd -P)
root=/Library/GPUBundles
mode=${1:-loaded}
case "$mode" in
  installed) ;;
  loaded)
    state=$(/usr/sbin/sysctl -n debug.nvwkfixup 2>/dev/null || true)
    case "$state" in
      ready:*) ;;
      *) echo "WebKit runtime: NVWebKitFixup is not ready." >&2; exit 1;;
    esac ;;
  *) exit 2 ;;
esac
check_metadata() {
  local file=$1 uid perm flags info
  [ ! -L "$file" ] && [ -f "$file" ] || return 1
  info=$(/usr/bin/stat -f '%u %Lp %f' "$file") || return 1
  read -r uid perm flags <<< "$info"
  [[ "$uid" = 0 && "$perm" =~ ^[0-7]{3,4}$ && "$flags" =~ ^[0-9]+$ ]] || return 1
  (( (8#$perm & 022) == 0 && (flags & 0x80000) != 0 ))
}
plugin=NVMTLDriver.bundle/Contents/MacOS
files=(
  "$plugin/NVMTLDriver"
  "$plugin/libnvmtl_translate.dylib"
  "$plugin/libnvdec_h264.dylib"
  "$plugin/libnvdec_h264_t2d.dylib"
  "$plugin/libnvdec_hevc.dylib"
  "$plugin/libnvencvt.dylib"
  "$plugin/air-runtime/libLLVM.dylib"
  "$plugin/air-runtime/libzstd.1.dylib"
  nvmtl/libvulkan_nouveau.dylib
  nvmtl/libnvmtl_translate.dylib
)
for directory in "$root" "$root/NVMTLDriver.bundle" "$root/NVMTLDriver.bundle/Contents" "$root/$plugin" "$root/nvmtl"; do
  if [ -L "$directory" ] || [ ! -d "$directory" ]; then
    echo "WebKit runtime: invalid installation directory $directory" >&2
    exit 1
  fi
done
count=0
for name in "${files[@]}"; do
  source="$here/Library/GPUBundles/$name"
  target="$root/$name"
  if [ ! -e "$source" ] && [ ! -L "$source" ]; then
    case "$name" in "$plugin"/air-runtime/*|"$plugin"/libnvencvt.dylib) continue;; esac
  fi
  if [ -L "${target%/*}" ] || ! check_metadata "$target"; then
    echo "WebKit runtime: expected a protected, root-owned regular file without group or other write access at $target" >&2
    exit 1
  fi
  if [ ! -f "$source" ] || [ -L "$source" ] || ! /usr/bin/cmp -s "$source" "$target"; then
    echo "WebKit runtime: the installed file differs from the package at $target" >&2
    exit 1
  fi
  count=$((count + 1))
done
/usr/bin/codesign --verify --strict --deep "$root/NVMTLDriver.bundle"
echo "WebKit runtime files verified ($count). Check a newly started WebKit GPU process for hardware rendering."
