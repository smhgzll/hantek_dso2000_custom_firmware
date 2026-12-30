#!/bin/sh
# run.sh [ROUNDS] - make test-math: Math's integer arithmetic (src/dsomod/imath.h).
# The comparison with phoenix's own function needs phoenix's file, which is not
# part of the repository, qemu-arm and an ARM compiler (the podman image of
# scripts/env.sh has one); without them it is left out, and said so.
set -e
cd "$(dirname "$0")/../.."
mkdir -p build/tests-math
cc -O2 -Wall -Wextra -Wno-unused-function -Isrc/dsomod -o build/tests-math/mean_test tests/math/mean_test.c src/dsomod/sfft.c -lm
build/tests-math/mean_test
P=${PHOENIX:-../extracted/decomp/bin/phoenix}
Q=$(command -v qemu-arm-static || command -v qemu-arm || :)
A="arm-linux-gnueabi-gcc -O2 -Wall -Wextra -Wno-unused-function -marm -mcpu=arm926ej-s -static -Wl,-Ttext-segment=0x40000000 -Isrc/dsomod -o build/tests-math/math_ref tests/math/math_ref.c src/dsomod/sfft.c -lm"
[ -f "$P" ] || { echo "left out: no $P to compare with"; exit 0; }
[ -n "$Q" ] || { echo "left out: no qemu-arm"; exit 0; }
if command -v arm-linux-gnueabi-gcc > /dev/null; then $A
elif command -v podman > /dev/null; then podman run --rm --network=none --security-opt label=disable -v "$PWD/..:/work" -w /work/custom_fw localhost/dsomod-env:latest $A
else echo "left out: no ARM compiler"; exit 0; fi
"$Q" build/tests-math/math_ref "$P" "${1:-60}"
