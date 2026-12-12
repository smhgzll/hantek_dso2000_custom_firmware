#!/usr/bin/env bash
# Build Hantek's 5.2.0-licheepi-nano kernel (GPL source SourceCode.rar ->
# linux_220412.tar.gz) with network support. Runs in dsomod-env.
#   ./build.sh stock   : Hantek .config unchanged (toolchain sanity check)
#   ./build.sh net     : + net.config (INET, WiFi, USB-net)
#   ./build.sh fw      : + net.config + fw.config (packet filter, RTL8188EU);
#                        build host "dsomod-fw", so /proc/version tells it apart
#   LOGO=dsomod ./build.sh ... : with dsomod's boot picture instead of Hantek's
set -euo pipefail
cd "$(dirname "$0")"
FLAVOR="${1:-net}"
SRC_TGZ=../../extracted/sources/SourceCode/linux_220412.tar.gz
B=build; S="$B/linux"; O="$B/out-$FLAVOR"
mkdir -p "$B"
if [ ! -d "$S" ]; then
  echo "[kernel] unpacking Hantek source"; mkdir -p "$S"
  tar -xzf "$SRC_TGZ" -C "$S" --strip-components=1
  # Hantek tree ships build products; start clean but keep their .config
  cp "$S/.config" "$B/hantek.config"
  make -C "$S" ARCH=arm CROSS_COMPILE=arm-linux-gnueabi- -s mrproper
fi
# source patches (patches/*.patch, -p1 against the tree); a patch that is
# already in the tree (reverse-applies cleanly) is skipped
for p in patches/*.patch; do
  [ -f "$p" ] || continue
  patch -d "$S" -p1 -R -f -s --dry-run < "$p" >/dev/null 2>&1 && continue
  echo "[kernel] applying $(basename "$p")"
  patch -d "$S" -p1 -N -s < "$p"
done
# LOGO=dsomod: dsomod's picture instead of Hantek's (docs/BRAND.md)
case "${LOGO:-stock}" in stock) LOGO_PNG= ;; dsomod) LOGO_PNG=../assets/brand/dsomod-splash-800x480.png ;;
  *) echo "LOGO: stock or dsomod" >&2; exit 1 ;; esac
# boot logo Hantek's fb helper shows until phoenix starts: the scope's own
# 800x480 logo from the stock kernel (the tree's drm/logo.h is a blank
# 320x240 one, which showed as snow at boot)
python3 -I boot_logo.py ../../extracted/dumps/hantek-kernel-156/uImage \
  "$S/logo_hantek.h" "$S/drivers/gpu/drm/logo.h" $LOGO_PNG
# regdb signing keys cfg80211 trusts (net/wireless/certs/*.hex): Hantek's 5.2
# has only sforshee's; wireless-regdb is signed with Chen-Yu Tsai's key since
# 2024 (upstream commit "wifi: cfg80211: Add my certificate"). certs/wens.hex
# is that upstream file. cfg80211 is a module here, so only cfg80211.ko changes.
cp certs/*.hex "$S/net/wireless/certs/"
mkdir -p "$O"
cp "$B/hantek.config" "$O/.config"
export ARCH=arm CROSS_COMPILE=arm-linux-gnueabi-
# gcc>=10 defaults to -fno-common; 5.2's dtc relies on common symbols
MK=(make -C "$S" O="$PWD/$O" ARCH=arm CROSS_COMPILE=arm-linux-gnueabi- HOSTCFLAGS=-fcommon KCFLAGS="-Wno-error")
# the release (uname -r) must stay 5.2.0-licheepi-nano: Hantek's own modules
# check it. The build host shows in /proc/version and tells the fw kernel
# apart from the net kernel at run time (its own module set, docs/kernel.md).
[ "$FLAVOR" = fw ] && MK+=(KBUILD_BUILD_HOST=dsomod-fw)
case "$FLAVOR" in stock|net|fw) ;; *) echo "flavor: stock, net or fw" >&2; exit 1 ;; esac
FRAGS=device.config
[ "$FLAVOR" = net ] && FRAGS="$FRAGS net.config"
[ "$FLAVOR" = fw ] && FRAGS="$FRAGS net.config fw.config"
"$S/scripts/kconfig/merge_config.sh" -m -O "$O" "$O/.config" $FRAGS >/dev/null
"${MK[@]}" -s olddefconfig
for f in $FRAGS; do
  while IFS= read -r l; do
    case "$l" in
      CONFIG_*=[ym]) grep -qx "$l" "$O/.config" || echo "  note: '$l' not applied" ;;
      CONFIG_*=n)    ! grep -q "^${l%=n}=" "$O/.config" || { echo "  ERROR: '${l%=n}' still enabled" >&2; exit 1; } ;;
    esac
  done < "$f"
done
grep -E '^CONFIG_LOCALVERSION=' "$O/.config"
"${MK[@]}" -s -j"${JOBS:-6}" zImage modules dtbs
# uImage name: dsomod builds carry a "+<flavor>" suffix so the on-device
# flasher can tell them from the original kernel (it never stores a dsomod
# kernel as "the original" backup). The prefix stays Linux-<release>.
UNAME="Linux-$(cat "$O/include/config/kernel.release")"
[ "$FLAVOR" != stock ] && UNAME="$UNAME+$FLAVOR"
"${MK[@]}" -s uImage LOADADDR=0x80008000 UIMAGE_NAME="$UNAME"
ls -la "$O/arch/arm/boot/uImage"
# U-Boot: "spi_nand read 80500000 f00000 300000" -> anything past 3 MiB is never loaded
SZ=$(stat -c %s "$O/arch/arm/boot/uImage"); MAX=$((0x300000))
if [ "$SZ" -gt "$MAX" ]; then
  echo "ERROR: uImage is $SZ bytes, U-Boot loads only $MAX - this kernel would not boot" >&2; exit 1
fi
echo "uImage $SZ bytes, fits U-Boot's $MAX byte read ($((MAX - SZ)) bytes spare)"
echo "modules: $(find "$O" -name '*.ko' | wc -l)"
