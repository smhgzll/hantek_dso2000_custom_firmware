#!/usr/bin/env bash
# Split full 128MiB SPI-NAND dumps into MTD partitions and unpack UBI/UBIFS,
# plus unpack the platform-tools UBIFS images.
# Must run inside the dsomod-env container (needs ubireader):
#   podman run --rm -v "$PWD":/work:Z -w /work dsomod-env tools/extract_dumps.sh
#
# MTD layout (from the scope's dmesg, spi0.0 W25N01GV / GD5F1GQ5, 128MiB,
# 128KiB eraseblocks, 2KiB pages):
#   boot   0x0000000-0x0300000  SPL + u-boot
#   cache  0x0300000-0x0D00000  UBI  (/cache: system.inf, cali)
#   dtb    0x0D00000-0x0F00000  device tree (+ boot logos)
#   kernel 0x0F00000-0x1500000  uImage
#   rootfs 0x1500000-0x6400000  UBI  (/)
#   data   0x6400000-0x8000000  UBI  (/data: user settings, waves)
set -uo pipefail
WS="$(cd "$(dirname "$0")/.." && pwd)"
D="$WS/extracted/dumps"
PROJ="$(cd "$WS/.." && pwd)"

PARTS="boot:0x0:0x300000 cache:0x300000:0xA00000 dtb:0xD00000:0x200000 kernel:0xF00000:0x600000 rootfs:0x1500000:0x4F00000 data:0x6400000:0x1C00000"

ubi_unpack() {   # image outdir
  local img="$1" out="$2"
  rm -rf "$out"; mkdir -p "$out"
  ubireader_extract_files -k -o "$out" "$img" >"$out.log" 2>&1 \
    && echo "    files -> ${out#$WS/}" || echo "    (ubireader failed, see ${out#$WS/}.log)"
}

for dump in "$D"/DSO2C10_DUMP_ORIGINAL/*.bin "$D"/DSO2XXX_GD5F1GQ5UEYIG/*.bin; do
  [ -f "$dump" ] || continue
  dir="$(dirname "$dump")/parts"
  echo "[dump] ${dump#$WS/}"
  mkdir -p "$dir"
  for p in $PARTS; do
    IFS=: read name off len <<<"$p"
    dd if="$dump" of="$dir/$name.bin" bs=128K skip=$((off / 131072)) count=$((len / 131072)) status=none
    echo "  $name.bin $((len / 1024))KB"
  done
  for u in cache rootfs data; do ubi_unpack "$dir/$u.bin" "$dir/${u}_fs"; done
done

PT="$PROJ/resources/tools/FlashTools/platform-tools_2D1XX/images"
if [ -d "$PT" ]; then
  echo "[platform-tools] $PT"
  O="$D/platform-tools"; mkdir -p "$O"
  for u in rootfs cache data; do ubi_unpack "$PT/$u.ubifs" "$O/${u}_fs"; done
  cp -f "$PT/uImage" "$PT/suniv-f1c100s-licheepi-nano.dtb" "$O/" 2>/dev/null
  dumpimage -l "$O/uImage" > "$O/uImage.info" 2>&1 || true
  dtc -I dtb -O dts -o "$O/suniv-f1c100s-licheepi-nano.dts" "$O/suniv-f1c100s-licheepi-nano.dtb" 2>/dev/null || true
fi
echo done
