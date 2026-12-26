#!/bin/sh
# The composite video decoder's ARM loops (src/dsomod/cvbs.c) against the same in C:
# built for the scope's processor in the build container, run here by qemu-arm-static.
set -e
T=$(cd "$(dirname "$0")/../.." && pwd)
OUT=${1:-$T/build/tv}
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)
CCA="arm-linux-gnueabi-gcc -march=armv5te -mtune=arm926ej-s -mfloat-abi=soft -O2 -static"
if command -v arm-linux-gnueabi-gcc > /dev/null 2>&1; then
    $CCA -o "$OUT/cv_arm" "$T/tests/tv/cv_arm.c" -lm
else
    podman run --rm --network=none --security-opt label=disable -v "$T:/w:ro" -v "$OUT:/o" localhost/dsomod-env:latest \
        $CCA -o /o/cv_arm /w/tests/tv/cv_arm.c -lm
fi
qemu-arm-static "$OUT/cv_arm"
