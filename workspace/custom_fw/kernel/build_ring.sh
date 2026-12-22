#!/usr/bin/env bash
# dsomod_ring.ko, the receiver's lists of short reads (ring/), built against
# the tree that "./build.sh net" left (runs in dsomod-env after it):
#   ./build_ring.sh [net|fw]  -> build/ring-<flavor>/dsomod_ring.ko
# The kernel itself is not built again and does not change.
set -euo pipefail
cd "$(dirname "$0")"
FL=${1:-net}
case "$FL" in net|fw) ;; *) echo "usage: build_ring.sh [net|fw]" >&2; exit 1 ;; esac
O=build/out-$FL; W=build/ring-$FL
[ -f "$O/Module.symvers" ] || { echo "$FL kernel not built: run 'kernel/build.sh $FL'" >&2; exit 1; }
rm -rf "$W"; mkdir -p "$W"
cp ring/Kbuild ring/*.[ch] "$W/"
make -s -C build/linux ARCH=arm CROSS_COMPILE=arm-linux-gnueabi- O="$PWD/$O" M="$PWD/$W" modules 2>&1 | tee "$W/build.log"
if grep -q "undefined!" "$W/build.log"; then echo "symbols missing in the $FL kernel" >&2; exit 1; fi
arm-linux-gnueabi-strip --strip-debug "$W"/*.ko
ls -la "$W"/*.ko
modinfo -F vermagic "$W/dsomod_ring.ko"
