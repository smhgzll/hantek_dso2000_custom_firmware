#!/usr/bin/env bash
# Build a Linux kernel for QEMU versatilepb (ARM926EJ-S). Runs in dsomod-env.
set -euo pipefail
cd "$(dirname "$0")"
KVER="${KVER:-6.6.163}"
DL=dl; B=build
mkdir -p "$DL" "$B"
TARBALL="$DL/linux-$KVER.tar.xz"
SRC="$B/linux-$KVER"

if [ ! -f "$TARBALL" ]; then
  echo "[kernel] downloading linux-$KVER"
  wget -q --show-progress -O "$TARBALL.part" "https://cdn.kernel.org/pub/linux/kernel/v${KVER%%.*}.x/linux-$KVER.tar.xz"
  mv "$TARBALL.part" "$TARBALL"
fi
[ -d "$SRC" ] || { echo "[kernel] unpacking"; tar -xf "$TARBALL" -C "$B"; }

export ARCH=arm CROSS_COMPILE=arm-linux-gnueabi-
make -C "$SRC" -s versatile_defconfig
"$SRC/scripts/kconfig/merge_config.sh" -m -O "$SRC" "$SRC/.config" kernel.config >/dev/null
make -C "$SRC" -s olddefconfig
# report fragment options that did not stick
while IFS= read -r l; do
  case "$l" in CONFIG_*=*) grep -qx "$l" "$SRC/.config" || echo "  note: '$l' not set in final config";; esac
done < kernel.config
J="${JOBS:-4}"
echo "[kernel] building zImage + dtbs + modules ($J jobs)"
make -C "$SRC" -s -j"$J" zImage dtbs modules
rm -rf "$B/modules"
make -C "$SRC" -s INSTALL_MOD_PATH="$PWD/$B/modules" INSTALL_MOD_STRIP=1 modules_install
cp "$SRC/arch/arm/boot/zImage" "$B/zImage"
cp "$SRC/arch/arm/boot/dts/arm/versatile-pb.dtb" "$B/versatile-pb.dtb" 2>/dev/null \
  || cp "$SRC/arch/arm/boot/dts/versatile-pb.dtb" "$B/versatile-pb.dtb"
ls -la "$B/zImage" "$B/versatile-pb.dtb"
