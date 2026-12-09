#!/usr/bin/env bash
# Prove the stock Hantek out-of-tree modules stay ABI compatible with the
# network kernel: build each driver source against out-stock and out-net and
# compare the generated code (all sections except .modinfo/.note/.comment).
# "./abi_check.sh fw" compares out-stock with the firewall kernel's out-fw.
set -uo pipefail
cd "$(dirname "$0")"
D=build/drive; S=build/linux
[ -d "$D" ] || { mkdir -p "$D"; tar -xzf ../../extracted/sources/SourceCode/drive.tar.gz -C "$D" --strip-components=1; }
export ARCH=arm CROSS_COMPILE=arm-linux-gnueabi-
mkmod() { # flavor srcdir objs...
  local fl=$1 src=$2; shift 2
  local w=build/abi-$fl/$(basename "$src"); rm -rf "$w"; mkdir -p "$w"
  cp "$src"/*.c "$w"/ 2>/dev/null
  printf 'obj-m := %s\n' "$*" > "$w/Makefile"
  make -s -C "$S" ARCH=arm CROSS_COMPILE=arm-linux-gnueabi- O="$PWD/build/out-$fl" M="$PWD/$w" modules >/dev/null 2>"$w/build.err" || { echo "  build failed ($fl): $(tail -2 "$w/build.err")"; return 1; }
}
FL=${1:-net}
case "$FL" in net|fw) ;; *) echo "usage: abi_check.sh [net|fw]" >&2; exit 1 ;; esac
cmp_mod() { # name relpath-of-.o
  local a=build/abi-stock/$2 b=build/abi-$FL/$2 ok=1
  for f in "$a" "$b"; do
    arm-linux-gnueabi-objcopy -R .modinfo -R .comment -R '.note*' "$f" "$f.strip"
  done
  cmp -s "$a.strip" "$b.strip" || ok=0
  # struct module (.gnu.linkonce.this_module in the .ko) must keep its size
  sa=$(arm-linux-gnueabi-readelf -SW "${a%.o}.ko" | awk '/this_module/{for(i=1;i<=NF;i++) if($i=="PROGBITS"){print $(i+3); exit}}')
  sb=$(arm-linux-gnueabi-readelf -SW "${b%.o}.ko" | awk '/this_module/{for(i=1;i<=NF;i++) if($i=="PROGBITS"){print $(i+3); exit}}')
  [ "$sa" = "$sb" ] || ok=0
  if [ $ok = 1 ]; then echo "[SAME] $1: identical object code, struct module size 0x$sa"
  else echo "[DIFF] $1 (struct module 0x$sa vs 0x$sb) -> rebuild/ship it for the $FL kernel"
       diff <(arm-linux-gnueabi-objdump -dr "$a.strip" | tail -n +3) <(arm-linux-gnueabi-objdump -dr "$b.strip" | tail -n +3) | head -8; fi
}
for fl in stock $FL; do
  mkmod $fl "$D/fpga_spi_drive" spi-fpga-tn652.o
  mkmod $fl "$D/fpga_iic_drive" fpga_i2c_kb.o
  # usbtmc.ko on the scope is the mainline class driver
  w=build/abi-$fl/usbtmc; rm -rf "$w"; mkdir -p "$w"; cp "$S/drivers/usb/class/usbtmc.c" "$w/"; echo 'obj-m := usbtmc.o' > "$w/Makefile"
  make -s -C "$S" ARCH=arm CROSS_COMPILE=arm-linux-gnueabi- O="$PWD/build/out-$fl" M="$PWD/$w" modules >/dev/null 2>"$w/build.err" || echo "  usbtmc build failed ($fl)"
done
cmp_mod spi-fpga-tn652 fpga_spi_drive/spi-fpga-tn652.o
cmp_mod fpga_i2c_kb    fpga_iic_drive/fpga_i2c_kb.o
cmp_mod usbtmc         usbtmc/usbtmc.o
