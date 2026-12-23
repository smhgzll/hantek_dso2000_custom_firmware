#!/usr/bin/env bash
# dsomod_usbhub.ko, room for a USB hub (hub/), built against
# the tree that "./build.sh net" left (runs in dsomod-env after it):
#   ./build_hub.sh [net|fw]  -> build/hub-<flavor>/dsomod_usbhub.ko
# The kernel itself is not built again and does not change.
set -euo pipefail
cd "$(dirname "$0")"
FL=${1:-net}
case "$FL" in net|fw) ;; *) echo "usage: build_hub.sh [net|fw]" >&2; exit 1 ;; esac
O=build/out-$FL; W=build/hub-$FL
[ -f "$O/Module.symvers" ] || { echo "$FL kernel not built: run 'kernel/build.sh $FL'" >&2; exit 1; }
rm -rf "$W"; mkdir -p "$W"
cp hub/Kbuild hub/*.[ch] "$W/"
make -s -C build/linux ARCH=arm CROSS_COMPILE=arm-linux-gnueabi- O="$PWD/$O" M="$PWD/$W" modules 2>&1 | tee "$W/build.log"
if grep -q "undefined!" "$W/build.log"; then echo "symbols missing in the $FL kernel" >&2; exit 1; fi
arm-linux-gnueabi-strip --strip-debug "$W"/*.ko
ls -la "$W"/*.ko
modinfo -F vermagic "$W/dsomod_usbhub.ko"
