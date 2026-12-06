#!/usr/bin/env bash
# Boot the scope's userspace on QEMU versatilepb (ARM926EJ-S).
#
#   ./run.sh                interactive: root shell (ttyAMA1) on this terminal,
#                           kernel console/phoenix log in build/console.log,
#                           screen on VNC 127.0.0.1:5900   (Ctrl-A X quits)
#   ./run.sh --headless     background: serial/monitor/QMP on unix sockets in
#                           build/ (driven by emuctl.py)
#
# Uses qemu-system-arm from the host if installed, otherwise runs inside the
# dsomod-env podman container.
set -euo pipefail
cd "$(dirname "$0")"
B=build
MEM="${MEM:-64M}"            # the real scope has 64MB (55MB usable)
MODE="${1:-}"

for f in "$B/zImage" "$B/versatile-pb.dtb" "$B/rootfs.ext4" "$B/usb.img"; do
  [ -f "$f" ] || { echo "missing $f - run 'make' in emu/" >&2; exit 1; }
done

export QEMU_AUDIO_DRV=none   # versatilepb has an AC97-ish codec; no host audio needed
ARGS=(-M versatilepb -cpu arm926 -m "$MEM"
      -kernel "$B/zImage" -dtb "$B/versatile-pb.dtb"
      -drive "file=$B/rootfs.ext4,if=scsi,format=raw,index=0"
      -drive "file=$B/usb.img,if=scsi,format=raw,index=1"
      -append "root=/dev/sda rw rootwait console=ttyAMA0,115200 loglevel=7")
# NAND=1: name the partitions of a nandsim flash like the scope's SPI-NAND
# (load it in the guest with: modprobe nandsim first_id_byte=0xec second_id_byte=0xf1)
[ "${NAND:-0}" = 1 ] && ARGS[${#ARGS[@]}-1]="${ARGS[${#ARGS[@]}-1]} \"mtdparts=NAND 128MiB 3,3V 8-bit:3M(boot),10M(cache),2M(dtb),6M(kernel),79M(rootfs),-(data)\""
# on-board SMC91C111 = stand-in for a USB-ethernet adapter (70-network mod);
# QEMU user net: DHCP 10.0.2.15, guest ssh reachable on host 127.0.0.1:2222
[ "${NET:-1}" = 1 ] && ARGS+=(-nic "user,model=smc91c111,hostfwd=tcp::2222-:22")

if [ "$MODE" = "--headless" ]; then
  rm -f "$B"/*.sock "$B"/*.log
  ARGS+=(-display none -vnc 0.0.0.0:0
         -serial "file:$B/console.log"
         -chardev "socket,id=ser1,path=$B/serial.sock,server=on,wait=off,logfile=$B/shell.log"
         -serial chardev:ser1
         -monitor "unix:$B/monitor.sock,server=on,wait=off"
         -qmp "unix:$B/qmp.sock,server=on,wait=off")
else
  # kernel console + phoenix noise -> build/console.log, clean root shell here
  ARGS+=(-serial "file:$B/console.log" -serial mon:stdio -display none -vnc 0.0.0.0:0)
fi

if command -v qemu-system-arm >/dev/null; then
  exec qemu-system-arm "${ARGS[@]}"
fi
WS="$(cd ../.. && pwd)"
IT=-it; [ "$MODE" = "--headless" ] && IT=-d
NAME=dsomod-emu
podman rm -f "$NAME" >/dev/null 2>&1 || true
echo "VNC: 127.0.0.1:5900   (container $NAME)"
exec podman run $IT --rm --name "$NAME" -p 127.0.0.1:5900:5900 -p 127.0.0.1:2222:2222 \
  -e QEMU_AUDIO_DRV=none -v "$WS":/work:Z -w /work/custom_fw/emu dsomod-env qemu-system-arm "${ARGS[@]}"
