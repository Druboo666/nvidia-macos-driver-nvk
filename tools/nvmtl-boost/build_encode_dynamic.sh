#!/bin/bash
set -euo pipefail
OGKM=${1:?NVIDIA headers directory}
SPI=${2:?WebKit SPI headers directory}
OUT=${3:?output file}
HERE=$(cd "$(dirname "$0")" && pwd)
test "$(shasum -a 256 "$SPI/CMBaseObjectSPI.h" | awk '{print $1}')" = 2e30b39dadff06145a1dfc29f735b9067eb99d08151a7fe8b9464803df784a62
xcrun clang -arch x86_64 -fvisibility=hidden -dynamiclib -install_name @rpath/libnvenc_dynamic_boost.dylib -O2 -Wall -Wextra -Werror -Wno-unused-parameter   -mmacosx-version-min=15.0 -I"$SPI" -I"$OGKM/src/nvidia/arch/nvalloc/common/inc"   -I"$OGKM/src/nvidia/arch/nvalloc/unix/include" -I"$OGKM/src/common/sdk/nvidia/inc"   -I"$OGKM/src/nvidia/inc/kernel" "$HERE/nvenc_dynamic.c"   -framework CoreFoundation -framework CoreMedia -framework CoreVideo -framework VideoToolbox -o "$OUT"
codesign --force --sign - "$OUT"
codesign --verify --strict "$OUT"
test "$(otool -D "$OUT" | sed -n '2p')" = @rpath/libnvenc_dynamic_boost.dylib
