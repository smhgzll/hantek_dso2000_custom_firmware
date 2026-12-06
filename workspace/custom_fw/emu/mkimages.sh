#!/usr/bin/env bash
# Build the emulator disk images (runs in dsomod-env):
#   build/rootfs.ext4  - the scope's real NAND filesystems (rootfs + /cache + /data)
#                        from a full flash dump, plus small emulator patches
#   build/usb.img      - "USB stick" (MBR + FAT32 partition) holding out/*.upk
#
#   mkimages.sh [rootfs] [usb]     (default: both; rootfs is kept if it exists
#                                   unless FRESH=1, so installed mods persist)
set -euo pipefail
cd "$(dirname "$0")"
EMU="$PWD"; FW="$(cd .. && pwd)"; WS="$(cd ../.. && pwd)"
B="$EMU/build"; mkdir -p "$B"
DUMP="${DUMP:-$WS/extracted/dumps/DSO2C10_DUMP_ORIGINAL/parts}"
ROOT_MB="${ROOT_MB:-256}"; USB_MB="${USB_MB:-512}"
WHAT="${*:-rootfs usb}"

if [[ " $WHAT " == *" rootfs "* ]] && { [ ! -f "$B/rootfs.ext4" ] || [ "${FRESH:-0}" = 1 ]; }; then
  [ -d "$DUMP/rootfs_fs/0/rootfs" ] || { echo "no extracted dump at $DUMP (run tools/extract_dumps.sh)" >&2; exit 1; }
  S="$B/rootfs_stage"; rm -rf "$S"
  echo "[rootfs] staging from ${DUMP#$WS/}"
  cp -a "$DUMP/rootfs_fs/0/rootfs" "$S"
  mkdir -p "$S/cache" "$S/data"
  cp -a "$DUMP/cache_fs/0/cache/." "$S/cache/" 2>/dev/null || true
  cp -a "$DUMP/data_fs/0/data/."   "$S/data/"  2>/dev/null || true
  # ---- emulator patches (kept minimal; nothing here exists on a real scope)
  rm -f "$S/dev/console"                         # devtmpfs provides /dev
  cp -a "$EMU/guest/." "$S/"
  # emulator kernel modules (mac80211_hwsim = virtual WiFi, nandsim = virtual NAND)
  [ -d "$B/modules/lib/modules" ] && { mkdir -p "$S/lib/modules"; cp -a "$B/modules/lib/modules/." "$S/lib/modules/"; \
    rm -f "$S"/lib/modules/*/build "$S"/lib/modules/*/source; }
  chmod 755 "$S/usr/bin/emu-update" "$S/etc/init.d/S00emu"
  echo "dsomod emulator (QEMU versatilepb)" > "$S/etc/dsomod_emu"
  # 2nd UART = clean root shell (the console is flooded by phoenix's GPIO errors)
  grep -q ttyAMA1 "$S/etc/inittab" || echo 'ttyAMA1::respawn:/sbin/getty -n -l /bin/sh -L ttyAMA1 115200 vt100' >> "$S/etc/inittab"
  rm -f "$B/rootfs.ext4"
  mke2fs -q -t ext4 -L dsoroot -E root_owner=0:0 -d "$S" "$B/rootfs.ext4" "${ROOT_MB}M"
  rm -rf "$S"
  echo "[rootfs] $B/rootfs.ext4"
fi

if [[ " $WHAT " == *" usb "* ]]; then
  echo "[usb] FAT32 stick with $(ls "$FW"/out/*.upk 2>/dev/null | wc -l) upk(s)"
  P="$B/usb_part.img"; rm -f "$P"
  truncate -s $(( (USB_MB - 1) * 1024 * 1024 )) "$P"
  mkfs.vfat -F 32 -n DSOUSB "$P" >/dev/null
  for f in "$FW"/out/*.upk; do [ -f "$f" ] && mcopy -i "$P" "$f" ::/; done
  UX="${USB_EXTRA:-$EMU/usb_extra}"
  [ -d "$UX" ] && mcopy -s -i "$P" "$UX"/* ::/ 2>/dev/null || true
  # MBR with one FAT32-LBA partition at 1MiB
  python3 - "$B/usb.img" "$P" <<'EOF'
import struct, sys
out, part = sys.argv[1], sys.argv[2]
import os
n = os.path.getsize(part) // 512
mbr = bytearray(512)
mbr[446:462] = struct.pack('<B3sB3sII', 0, b'\xfe\xff\xff', 0x0c, b'\xfe\xff\xff', 2048, n)
mbr[510:512] = b'\x55\xaa'
with open(out, 'wb') as o:
    o.write(mbr); o.write(b'\0' * (2048 * 512 - 512))
    with open(part, 'rb') as p:
        while (b := p.read(1 << 20)): o.write(b)
EOF
  rm -f "$P"
  echo "[usb] $B/usb.img"
fi
