#!/bin/sh
# Copy the suniv machine sources into a QEMU source tree and hook them into
# Kconfig / meson. Idempotent: run it again after editing files in qemu/.
#
#   ./apply-overlay.sh <qemu-src-dir>
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
SRC=${1:?usage: $0 <qemu-src-dir>}
[ -f "$SRC/hw/arm/meson.build" ] || { echo "not a QEMU tree: $SRC" >&2; exit 1; }

# 1. sources (cp -u keeps timestamps sane for ninja)
(cd "$HERE/qemu" && find . -type f) | while read -r f; do
  mkdir -p "$SRC/$(dirname "$f")"
  cmp -s "$HERE/qemu/$f" "$SRC/$f" || cp "$HERE/qemu/$f" "$SRC/$f"
done
# the made-up DAB transmitter of the tests (air kind dab)
for f in tests/dab/dabgen.h src/dsomod/dabtab.h; do
  cmp -s "$HERE/../../$f" "$SRC/include/hw/misc/$(basename "$f")" || cp "$HERE/../../$f" "$SRC/include/hw/misc/"
done

# 2. build glue: one block per file, appended at its end after a marker line.
#    Re-running replaces a block whose text changed (marker line .. EOF) and
#    leaves an unchanged one alone (no needless meson reconfigure).
add() {  # add <file> <marker> <text>
  f="$SRC/$1"
  if grep -qxF "$2" "$f"; then
    have=$(awk -v m="$2" '$0 == m { p = 1 } p' "$f")
    want=$(printf '%s\n%s' "$2" "$3")
    [ "$have" = "$want" ] && return 0
    awk -v m="$2" '$0 == m { exit } { print }' "$f" > "$f.dsomod"
    mv "$f.dsomod" "$f"
    printf '%s\n%s\n' "$2" "$3" >> "$f"
  else
    printf '\n%s\n%s\n' "$2" "$3" >> "$f"
  fi
}
M='# dsomod: suniv machine'
add hw/arm/Kconfig "$M" 'config ALLWINNER_SUNIV
    bool
    select ALLWINNER_A10_PIT
    select ALLWINNER_WDT
    select ALLWINNER_I2C
    select SERIAL_MM
    select UNIMP
    select SSI
    select USB

config HANTEK_DSO
    bool
    default y
    depends on TCG && ARM
    select ALLWINNER_SUNIV
    select SPI_NAND
    select AT24C
    select DS1338'
add hw/block/Kconfig "$M" 'config SPI_NAND
    bool
    select SSI'
add hw/arm/meson.build "$M" "arm_common_ss.add(when: 'CONFIG_ALLWINNER_SUNIV', if_true: files('allwinner-suniv.c'))
arm_common_ss.add(when: 'CONFIG_HANTEK_DSO', if_true: [files('hantek-dso.c'), fdt, zlib])"
add hw/intc/meson.build "$M" "system_ss.add(when: 'CONFIG_ALLWINNER_SUNIV', if_true: files('allwinner-suniv-intc.c'))"
add hw/misc/meson.build "$M" "system_ss.add(when: 'CONFIG_ALLWINNER_SUNIV', if_true: files('allwinner-suniv-ccu.c'))
system_ss.add(when: 'CONFIG_HANTEK_DSO', if_true: files('hantek-dso-fpga.c'))"
add hw/ssi/meson.build "$M" "system_ss.add(when: 'CONFIG_ALLWINNER_SUNIV', if_true: files('allwinner-sun6i-spi.c'))"
add hw/display/meson.build "$M" "system_ss.add(when: 'CONFIG_ALLWINNER_SUNIV', if_true: [files('allwinner-suniv-lcd.c'), pixman])"
add hw/block/meson.build "$M" "system_ss.add(when: 'CONFIG_SPI_NAND', if_true: files('spi-nand.c'))"
add hw/input/meson.build "$M" "system_ss.add(when: 'CONFIG_HANTEK_DSO', if_true: files('hantek-dso-kbd.c'))"
add hw/usb/meson.build "$M" "system_ss.add(when: 'CONFIG_ALLWINNER_SUNIV', if_true: files('allwinner-suniv-musb.c'))
system_ss.add(when: 'CONFIG_HANTEK_DSO', if_true: files('dev-fx2la.c', 'dev-kingstla.c', 'dev-slogicla.c', 'dev-uvccam.c'))"

# 3. device set: only this board (keeps the build small)
cat > "$SRC/configs/devices/arm-softmmu/suniv.mak" <<'EOF'
# dsomod: build only the Hantek DSO (Allwinner suniv) machine
CONFIG_HANTEK_DSO=y
# QEMU 11.1: target/arm/tcg/gicv5-cpuif.c is always built and needs the
# GICv5 model, which no selected board pulls in otherwise
CONFIG_ARM_GICV5=y
# USB stick (-device usb-storage), hub and USB-ethernet (usb-net: CDC ECM /
# RNDIS) on the OTG port
CONFIG_USB_STORAGE_CLASSIC=y
CONFIG_USB_HUB=y
CONFIG_USB_NETWORK=y
# USB keyboard and mouse (-device usb-kbd / usb-mouse) for dsomod usbkeys
CONFIG_USB_HID=y
# FTDI USB serial adapter (-device usb-serial) for dsomod's external module
# (run.sh EXTSERIAL=)
CONFIG_USB_SERIAL=y
EOF
# 4. fixes to QEMU's own files, each applied once (a patch that reverses
#    cleanly is already in)
for p in "$HERE"/patches/*.patch; do
  [ -f "$p" ] || continue
  patch -d "$SRC" -p1 -R -f -s --dry-run < "$p" >/dev/null 2>&1 && continue
  patch -d "$SRC" -p1 -f -s --no-backup-if-mismatch < "$p"
  echo "patched: $(basename "$p")"
done
echo "overlay applied to $SRC"
