#!/bin/bash
# sudo ./nvdec.sh on|off|add APP|remove APP|list   (APP: /Applications/Name.app, or the exact process name)
#   Changes only the list of apps in nvrm610.conf, never the driver.  on: add Stremio.  off: list no app.
set -euo pipefail
die() { echo "STOP: $*" >&2; exit 1; }
GB=/Library/GPUBundles; C=${NVDEC_CONF:-$GB/nvmtl/nvrm610.conf}
[ "${1:-}" = list ] || [ -n "${NVDEC_CONF:-}" ] || [ "$(id -u)" = 0 ] || die "run with sudo"
cur() { sed -n 's/^NVMTL_SANDBOX_NVDEC=//p' "$C" | tail -1; }   # the last line wins, as in the driver
name_of() { # the process name of an app bundle, or the name as given
  case "$1" in
    *.app|*.app/) local a=${1%/} n; [ -d "$a" ] || die "no such app: $a"
      n=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleExecutable' "$a/Contents/Info.plist" 2>/dev/null) || die "no executable name in $a"
      codesign -d --entitlements - --xml "$a" 2>/dev/null | plutil -convert xml1 -o - - 2>/dev/null | tr -d '\n\t ' \
        | grep -q 'com.apple.security.app-sandbox</key><true/>' || echo "note: $n is not sandboxed, so it does not need to be listed" >&2
      echo "$n";;
    */*) die "give an .app or a process name";;
    *) echo "$1";;
  esac
}
save() { # save LIST
  [[ "$1" =~ ^[A-Za-z0-9.,_-]{0,64}$ ]] || die "only letters, digits . _ - and at most 64 characters survive an update: $1"
  grep -q '^# --- my settings, kept on update ---$' "$C" || die "no settings block in nvrm610.conf"
  awk -v v="NVMTL_SANDBOX_NVDEC=$1" '/^NVMTL_SANDBOX_NVDEC=/{next} {print} /^# --- my settings, kept on update ---$/{print v}' "$C" > "$C.new"
  [ "$(id -u)" != 0 ] || chown root:wheel "$C.new"; chmod 644 "$C.new"; mv "$C.new" "$C"
  echo "listed: ${1:-none}. Quit the app completely and open it again."
}
case "${1:-}" in
  list) l=$(cur); echo "listed: ${l:-none}"; exit;;
  add|remove|on)
    [ "$1" != on ] || set -- add Stremio
    [ -n "${2:-}" ] || die "which app?"
    strings -a $GB/NVMTLDriver.bundle/Contents/MacOS/NVMTLDriver | grep -x NVMTL_SANDBOX_NVDEC >/dev/null || die "the installed plugin does not have this setting (it came with driver 3.2)"
    n=$(name_of "$2"); case "$n" in "QuickTime Player") die "QuickTime's picture freezes with this";; esac
    rest=$(cur | tr ',' '\n' | sed 's/^ *//; s/ *$//' | awk -v n="$n" 'NF && $0 != n' | paste -sd, -)
    if [ "$1" = add ]; then save "${rest:+$rest,}$n"; else save "$rest"; fi; exit;;
esac
case "${1:-}" in
  off) save "";;   # an empty value, not a missing line, so a driver update does not put Stremio back
  *) die "usage: sudo ./nvdec.sh on|off|add APP|remove APP|list";;
esac
