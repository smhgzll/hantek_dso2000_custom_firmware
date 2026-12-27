#!/usr/bin/env bash
# The drivers for network adapters and phones at the USB port that Linux 5.2
# has too old or does not have at all (netdrv/), and those of its own that the
# kernel's configuration leaves out. Built against the tree that "./build.sh
# net" left (runs in dsomod-env after it):
#   ./build_netdrv.sh [net|fw]  -> build/netdrv-<flavor>/ko/*.ko
# The kernel itself is not built again and does not change.
#   netdrv/src/*.tar.xz  the files as their authors published them
#   netdrv/patches/      what makes them fit Linux 5.2
#   netdrv/kbuild/       what is built of them; netdrv/README.md: where from
set -euo pipefail
cd "$(dirname "$0")"
FL=${1:-net}
case "$FL" in net|fw) ;; *) echo "usage: build_netdrv.sh [net|fw]" >&2; exit 1 ;; esac
O=build/out-$FL; W=build/netdrv-$FL; L=build/linux/drivers/net
[ -f "$O/Module.symvers" ] || { echo "$FL kernel not built: run 'kernel/build.sh $FL'" >&2; exit 1; }
rm -rf "$W"; mkdir -p "$W/ko"
cp netdrv/compat.h "$W/"
for t in netdrv/src/*.tar.xz; do
  d=$(basename "$t" .tar.xz)
  tar -xJf "$t" -C "$W"
  [ -f "netdrv/patches/$d.patch" ] && patch -s -d "$W" -p1 < "netdrv/patches/$d.patch"
  cp "netdrv/kbuild/$d" "$W/$d/Kbuild"
done
# Linux 5.2's own: USB Ethernet chips and phones ...
# (cdc_ether is in the kernel's own set too, but without the RNDIS half that
# rndis_host, an Android phone, needs from it: "bad CDC descriptors")
OWN="aqc111 cdc_eem cdc_ether cdc_ncm ch9200 dm9601 lan78xx mcs7830 pegasus rndis_host
     rtl8150 smsc75xx smsc95xx sr9700 sr9800"
mkdir -p "$W/usbnet"
for m in $OWN; do
  cp "$L/usb/$m.c" "$W/usbnet/"; [ -f "$L/usb/$m.h" ] && cp "$L/usb/$m.h" "$W/usbnet/"
  echo "obj-m += $m.o"
done > "$W/usbnet/Kbuild"
echo "ccflags-y += -DCONFIG_USB_NET_RNDIS_HOST_MODULE=1" >> "$W/usbnet/Kbuild"
cp "$L/phy/microchip.c" "$W/usbnet/"; echo "obj-m += microchip.o" >> "$W/usbnet/Kbuild"   # LAN78xx: its own PHY
# ... and MediaTek's WiFi 5 chips (MT7610U, MT7612U)
cp -r "$L/wireless/mediatek/mt76" "$W/mt76"
MT76="CONFIG_MT76_CORE=m CONFIG_MT76_USB=m CONFIG_MT76x02_LIB=m CONFIG_MT76x02_USB=m
      CONFIG_MT76x0_COMMON=m CONFIG_MT76x0U=m CONFIG_MT76x2_COMMON=m CONFIG_MT76x2U=m"
# one after the other: each uses all processors by itself
for d in $(cd "$W"; ls -d */); do
  d=${d%/}; [ "$d" = ko ] && continue
  v=""; [ "$d" = mt76 ] && v=$MT76
  make -s -j"$(nproc)" -C build/linux ARCH=arm CROSS_COMPILE=arm-linux-gnueabi- \
       O="$PWD/$O" M="$PWD/$W/$d" $v modules > "$W/$d.log" 2>&1 || { tail -n 30 "$W/$d.log" >&2; exit 1; }
  if grep -q "undefined!" "$W/$d.log"; then grep "undefined!" "$W/$d.log" >&2; echo "$d: symbols missing in the $FL kernel" >&2; exit 1; fi
  find "$W/$d" -name '*.ko' -exec cp {} "$W/ko/" \;
done
arm-linux-gnueabi-strip --strip-debug "$W"/ko/*.ko
echo "[$FL] $(ls "$W"/ko/*.ko | wc -l) modules, $(du -ch "$W"/ko/*.ko | tail -n 1 | cut -f1); $(modinfo -F vermagic "$W/ko/r92su.ko")"
