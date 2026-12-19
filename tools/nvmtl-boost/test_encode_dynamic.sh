#!/bin/bash
set -euo pipefail
OGKM=${1:?NVIDIA headers directory}
SPI=${2:?WebKit SPI headers directory}
HERE=$(cd "$(dirname "$0")" && pwd)
DIR=$(mktemp -d)
trap 'rm -rf "$DIR"' EXIT
test "$(shasum -a 256 "$SPI/CMBaseObjectSPI.h" | awk '{print $1}')" = 2e30b39dadff06145a1dfc29f735b9067eb99d08151a7fe8b9464803df784a62
for san in address,undefined thread; do
  xcrun clang -arch x86_64 -fsanitize="$san" -fno-sanitize-recover=all -O1 -Wall -Wextra -Werror -Wno-unused-parameter \
    -I"$SPI" -I"$OGKM/src/nvidia/arch/nvalloc/common/inc" -I"$OGKM/src/nvidia/arch/nvalloc/unix/include" \
    -I"$OGKM/src/common/sdk/nvidia/inc" -I"$OGKM/src/nvidia/inc/kernel" \
    "$HERE/test_encode_dynamic.c" -framework CoreFoundation -framework CoreMedia -framework CoreVideo -framework VideoToolbox -o "$DIR/probe"
  "$DIR/probe"
done
