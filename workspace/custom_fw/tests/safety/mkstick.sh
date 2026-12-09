#!/bin/sh
# mkstick.sh IMG SIZE_MB [FILE...]  - a USB stick image for the suniv emulator:
# MBR with one FAT32 partition at 1 MiB (the scope's mdev rule mounts sdX1
# only), holding FILEs in its root. Host tools: mkfs.vfat, mcopy, python3.
set -e
IMG=$1; MB=${2:-64}; shift 2
P=$IMG.part
rm -f "$P"
truncate -s $(( (MB - 1) * 1024 * 1024 )) "$P"
mkfs.vfat -F 32 -n DSOSTICK "$P" >/dev/null
for f in "$@"; do mcopy -o -i "$P" "$f" ::/; done
python3 -I - "$IMG" "$P" <<'PY'
import os, struct, sys
out, part = sys.argv[1], sys.argv[2]
n = os.path.getsize(part) // 512
mbr = bytearray(512)
mbr[446:462] = struct.pack('<B3sB3sII', 0, b'\xfe\xff\xff', 0x0c, b'\xfe\xff\xff', 2048, n)
mbr[510:512] = b'\x55\xaa'
with open(out, 'wb') as o:
    o.write(mbr); o.write(b'\0' * (2048 * 512 - 512))
    with open(part, 'rb') as p:
        while True:
            b = p.read(1 << 20)
            if not b: break
            o.write(b)
PY
rm -f "$P"
