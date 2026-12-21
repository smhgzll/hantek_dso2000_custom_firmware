#!/usr/bin/env bash
# The USB camera's drivers as modules for the network kernel, built against
# the tree that "./build.sh net" left (runs in dsomod-env after it):
#   ./build_cam.sh [net|fw]  -> build/cam-<flavor>/*.ko
# The kernel itself is not built again and does not change. Every symbol the
# modules need must be in it: modpost says so, and an unknown one is an error.
set -euo pipefail
cd "$(dirname "$0")"
FL=${1:-net}
case "$FL" in net|fw) ;; *) echo "usage: build_cam.sh [net|fw]" >&2; exit 1 ;; esac
S=build/linux; O=build/out-$FL; W=build/cam-$FL
[ -f "$O/Module.symvers" ] || { echo "$FL kernel not built: run 'kernel/build.sh $FL'" >&2; exit 1; }
rm -rf "$W"; mkdir -p "$W"
cp cam/Kbuild cam/*.c "$W/"
cp "$S"/drivers/media/v4l2-core/{v4l2-dev,v4l2-ioctl,v4l2-device,v4l2-fh,v4l2-event,v4l2-ctrls,v4l2-subdev,v4l2-clk,v4l2-async,v4l2-common}.c "$W/"
cp "$S"/drivers/media/common/videobuf2/videobuf2-{core,v4l2,memops,vmalloc}.c "$W/"
cp "$S"/drivers/media/usb/uvc/*.[ch] "$W/"
rm -f "$W/uvc_entity.c"
patch -s -p1 -d "$W" < cam/uvcvideo-pace.patch      # fewer packets, see its head
cp "$S"/mm/frame_vector.c "$W/"          # (CONFIG_FRAME_VECTOR, which only videobuf2 asks for)
echo '#include <linux/module.h>
MODULE_LICENSE("GPL v2");' >> "$W/frame_vector.c"
make -s -C "$S" ARCH=arm CROSS_COMPILE=arm-linux-gnueabi- O="$PWD/$O" M="$PWD/$W" KCFLAGS="-Wno-error" modules 2>&1 | tee "$W/build.log"
if grep -q "undefined!" "$W/build.log"; then echo "symbols missing in the $FL kernel" >&2; exit 1; fi
arm-linux-gnueabi-strip --strip-debug "$W"/*.ko
ls -la "$W"/*.ko
modinfo -F vermagic "$W/uvcvideo.ko"
