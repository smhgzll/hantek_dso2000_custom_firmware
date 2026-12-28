#!/usr/bin/env bash
# Boot the scope's own firmware on the hantek-dso2c10 machine (Allwinner
# F1C200s model): stock kernel and DTB straight from the NAND image, the way
# the scope's U-Boot loads them, rootfs from UBI on the emulated SPI NAND.
#
#   suniv/run.sh                serial console on this terminal (Ctrl-A X quits)
#   suniv/run.sh --headless     background container; console in
#                               build/suniv/console.log, monitor/QMP sockets
#
#   NAND=<file>   NAND image (default build/suniv/nand.bin, a copy of the
#                 DSO2C10 flash dump made on first use). The guest writes to it.
#   FRESH=1       re-create the default NAND image from the dump
#   KERNEL=<uImage>  erase the NAND image's kernel partition and write this
#                 uImage there first (what 'dsomod kernel' does on the scope).
#                 U-Boot reads only 3 MiB of it; FRESH=1 brings back stock.
#   EEPROM=<file> 256-byte 24C02 dump (e.g. from the backup UPK) on TWI0 0x50;
#                 copied to build/suniv/eeprom.bin (guest writes stay in
#                 QEMU's memory). EEPROM=1 reuses that copy. Default: none.
#   RTC=1         an RTC module (DS1338, read like a DS1307) on TWI0 0x68, with
#                 the PC's time
#   USB=<img>     USB stick on the OTG port (usb-storage, a raw disk image
#                 inside the workspace; USB=1: build/usb.img, the FAT32 stick
#                 with ../out/*.upk that "make usb" writes). The guest writes
#                 to it. sunivctl usb-unplug / usb-plug pull it and put it back.
#   USBNET=1      USB-ethernet adapter (QEMU usb-net, CDC ECM: cdc_ether in the
#                 dsomod network kernel) on QEMU user networking: DHCP 10.0.2.15,
#                 guest port 22 on host 127.0.0.1:2223 (SSH=<port> changes it),
#                 port 80 (dsomod web) on 127.0.0.1:8080 (WEB=<port>),
#                 SCPI port 5025 on 127.0.0.1:5025 (SCPI=<port>).
#                 With USB too, both sit behind a usb-hub (full speed).
#   FX2LA=1       virtual FX2 logic analyzer for "dsomod la" (usb-fx2la: a bare
#                 FX2 that takes fx2lafw and then sends a test pattern, see
#                 suniv/qemu/hw/usb/dev-fx2la.c). FX2LA=realtime: samples are
#                 made at the sample rate, and a guest that reads too slowly
#                 stops the acquisition (FIFO overflow), as on a real
#                 analyzer. Alone it is on root port 1 (high speed); with USB
#                 or USBNET on hub port 1.5.
#   KINGSTLA=1    virtual Kingst LA1010 (usb-kingstla, written from libsigrok's
#                 driver, not from a real one: suniv/qemu/hw/usb/dev-kingstla.c).
#                 It takes any firmware and FPGA file. KINGSTLA=0x04 or 0x07:
#                 the other LA1010 versions. Same ports as FX2LA, not with it.
#   SLOGICLA=1    virtual Sipeed SLogic8 U2 (usb-slogicla, written from Sipeed's
#                 protocol notes, not from a real one:
#                 suniv/qemu/hw/usb/dev-slogicla.c). SLOGICLA=realtime: what the
#                 guest reads too late is lost, silently. SLOGICLA=OPTIONS: the
#                 device's own, e.g. pid=0x0300 or realtime=on,deaf=1. Same
#                 ports as FX2LA, not with it.
#   EXTSERIAL=<port>  an FTDI USB serial adapter (QEMU usb-serial, 0403:6001)
#                 whose other end is a socket on 127.0.0.1:<port> inside the
#                 container, for dsomod's external module (docs/EXT_MODULE.md):
#                 podman exec dsomod-suniv python3 ../../ext/sim/dsomod_ext_sim.py
#                 --connect 127.0.0.1:<port> is the module. Alone on root port 1,
#                 with USB/USBNET/FX2LA on hub port 1.6.
#   UVCCAM=FILE   virtual USB microscope camera (usb-uvccam) that sends the
#                 JPEGs in FILE (ffmpeg -c copy -f mjpeg); alone on the port
#   HOSTUSB=<vid:pid>  a real USB device of this PC on the OTG port, through
#                 QEMU usb-host (libusb), e.g. the WiFi dongles 0cf3:9271
#                 (AR9271) and 148f:5370 (RT5370). It takes root port 1, so not
#                 with USB/USBNET (QEMU's usb-hub is full speed, the dongles
#                 high speed only). The PC loses the device while QEMU runs:
#                 its driver is detached, and attached again when QEMU exits.
#                 Needs a writable /dev/bus/usb node: suniv/70-dsomod-usb.rules.
#                 Unplugging it means restarting the emulator (new node).
#   GEN_TO=1|2|0  a cable from the D models' signal generator to CH1 (default)
#                 or CH2: while the generator's output is on, that input sees
#                 it instead of its test signal; 0 = no cable
#                 (hantek-dso-fpga gen-to; also qom-set at run time)
#   DUT_FC=<Hz>   a device under test on the D models' signal generator, for
#                 a Bode plot: CH1 sees the generator's sine, CH2 the same
#                 through an RC low-pass with this corner frequency
#                 (hantek-dso-fpga dut-fc-hz; also qom-set at run time)
#   DUT_DIODE=<ohm>  with DUT_FC: CH2 sees the voltage across a resistor of
#                 this many ohms in series with a silicon diode from the
#                 generator, for the curve tracer (dut-diode-ohm; qom-set too)
#   USB_DEBUG=1   log the MUSB model's USB transactions (podman logs);
#                 USB_DEBUG=2 also NAK retries and CSR0 writes
#   USB_BUSY=<N>  after every N bulk packets the USB devices are sent they take
#                 none for 40 ms, as a WiFi adapter with full buffers: longer
#                 than the 16 ms the kernel's driver gives them
#   GDB=<port>    QEMU gdbstub on host 127.0.0.1:<port> (gdb: set architecture
#                 arm; target remote ...). Breakpoints are by virtual address
#                 and do not patch guest memory.
#   QEMU_EXTRA=.. extra QEMU arguments (word-split), e.g. "-trace usb_msd_*"
#   APPEND=...    replace the kernel command line (U-Boot bootargs)
#   INSTANCE=2    a second emulator beside the first: its files in
#                 build/suniv2 (copy build/suniv/nand.bin there first to start
#                 from the first one's flash), container dsomod-suniv2, default
#                 host ports +1 (VNC) and +10 (SSH, WEB, SCPI), USB=1 is
#                 build/usb2.img. sunivctl.py and the tools: SUNIV_B=build/suniv2.
#   VNC=<port>    host port for the LCD (VNC, localhost only; default 5901,
#                 VNC=0 turns it off). Also: QMP screendump in headless mode.
#   QEMU_BIN=<path>  another qemu-system-arm build (relative to emu/), e.g. one
#                 made from an overlay under test; default build/qemu-suniv/
#
# Runs inside the dsomod-env container (the binary is built there).
set -euo pipefail
[ -n "${KERNEL:-}" ] && KERNEL=$(realpath "$KERNEL")
[ -n "${EEPROM:-}" ] && [ "$EEPROM" != 1 ] && EEPROM=$(realpath "$EEPROM")
[ -n "${USB:-}" ] && [ "$USB" != 1 ] && USB=$(realpath "$USB")
cd "$(dirname "$0")/.."          # emu/
SFX=""; [ "${INSTANCE:-1}" != 1 ] && SFX="$INSTANCE"
IOFF=$(( ${INSTANCE:-1} - 1 ))
B=build/suniv$SFX
Q=${QEMU_BIN:-build/qemu-suniv/qemu-system-arm}
DUMP=../../extracted/dumps/DSO2C10_DUMP_ORIGINAL/DSO2C10_DUMP_ORIGINAL.bin
MODE="${1:-}"

[ -x "$Q" ] || { echo "missing $Q - run 'make suniv-qemu' in emu/" >&2; exit 1; }
mkdir -p "$B"
NANDIMG="${NAND:-$B/nand.bin}"
if [ -z "${NAND:-}" ] && { [ ! -f "$NANDIMG" ] || [ "${FRESH:-0}" = 1 ]; }; then
  cp "$DUMP" "$NANDIMG"
  echo "NAND image: fresh copy of $(basename "$DUMP")"
fi

if [ -n "${KERNEL:-}" ]; then
  KSZ=$(stat -c %s "$KERNEL")
  [ "$KSZ" -le $((0x300000)) ] || \
    echo "WARNING: $KERNEL is $KSZ bytes > 3 MiB: U-Boot will not boot it" >&2
  # kernel partition: 0xf00000..0x1500000 (6 MiB)
  head -c $((0x600000)) /dev/zero | tr '\0' '\377' |
    dd of="$NANDIMG" bs=1M seek=15 conv=notrunc status=none
  dd if="$KERNEL" of="$NANDIMG" bs=1M seek=15 conv=notrunc status=none
  echo "NAND image: kernel partition <- $KERNEL ($KSZ bytes)"
fi

ARGS=(-M hantek-dso2c10 -m 64
      -drive "if=mtd,format=raw,file=$NANDIMG"
      -display none)
VNCPORT="${VNC:-$((5901 + IOFF))}"
PUB=()
if [ "$VNCPORT" != 0 ]; then
  ARGS+=(-vnc 0.0.0.0:1)
  PUB=(-p "127.0.0.1:$VNCPORT:5901")
  echo "LCD: vnc://127.0.0.1:$VNCPORT"
fi
[ -n "${APPEND:-}" ] && ARGS+=(-append "$APPEND")
if [ -n "${EEPROM:-}" ]; then
  if [ "$EEPROM" != 1 ]; then
    [ "$(stat -c %s "$EEPROM")" = 256 ] || { echo "EEPROM: $EEPROM is not 256 bytes" >&2; exit 1; }
    cp "$EEPROM" "$B/eeprom.bin"
  fi
  [ -f "$B/eeprom.bin" ] || { echo "EEPROM=1: no $B/eeprom.bin yet" >&2; exit 1; }
  ARGS[1]="hantek-dso2c10,eeprom=$B/eeprom.bin"
  echo "EEPROM: $B/eeprom.bin"
fi
[ -n "${RTC:-}" ] && ARGS[1]="${ARGS[1]},rtc=on"
# root port 1: the stick, the adapter, or a hub with both (QEMU's own
# automatic hub would take the port otherwise). sunivctl usb-plug reads the
# stick's port path from $B/usbstick.port.
STICKPORT=1; NETPORT=1; LAPORT=1; EXTPORT=1
[ "${FX2LA:-0}" = 0 ] && FX2LA=""
[ "${KINGSTLA:-0}" = 0 ] && KINGSTLA=""
[ "${SLOGICLA:-0}" = 0 ] && SLOGICLA=""
case "${FX2LA:+x}${KINGSTLA:+x}${SLOGICLA:+x}" in xx*) echo "one of FX2LA, KINGSTLA and SLOGICLA" >&2; exit 1 ;; esac
NUSB=0
[ -n "${USB:-}" ] && NUSB=$((NUSB + 1))
[ "${USBNET:-0}" = 1 ] && NUSB=$((NUSB + 1))
[ -n "$FX2LA$KINGSTLA$SLOGICLA" ] && NUSB=$((NUSB + 1))
[ -n "${EXTSERIAL:-}" ] && NUSB=$((NUSB + 1))
if [ "$NUSB" -ge 2 ]; then
  # 1.3 and 1.4 stay free for suniv/tools/usbinput.py (keyboard, mouse)
  ARGS+=(-device usb-hub,port=1,id=usbhub0)
  STICKPORT=1.1; NETPORT=1.2; LAPORT=1.5; EXTPORT=1.6
fi
echo "$STICKPORT" > "$B/usbstick.port"
if [ -n "${USB:-}" ]; then
  [ "$USB" = 1 ] && USB=$(realpath "build/usb$SFX.img")
  case "$USB" in
    "$(cd ../.. && pwd)"/*) ;;
    *) echo "USB: $USB must be inside the workspace (the container sees only that)" >&2; exit 1 ;;
  esac
  [ -f "$USB" ] || { echo "USB: no $USB (make usb)" >&2; exit 1; }
  ARGS+=(-blockdev "driver=file,filename=$(realpath --relative-to=. "$USB"),node-name=usbfile"
         -blockdev "driver=raw,file=usbfile,node-name=usbstick"
         -device "usb-storage,drive=usbstick,id=usbstick0,removable=on,port=$STICKPORT")
  echo "USB stick: $USB"
fi
if [ "${USBNET:-0}" = 1 ]; then
  SSHPORT="${SSH:-$((2223 + 10 * IOFF))}"
  WEBPORT="${WEB:-$((8080 + 10 * IOFF))}"
  SCPIPORT="${SCPI:-$((5025 + 10 * IOFF))}"
  ARGS+=(-netdev "user,id=usbnet,hostfwd=tcp::2223-:22,hostfwd=tcp::2280-:80,hostfwd=tcp::2225-:5025"
         -device "usb-net,netdev=usbnet,id=usbnet0,port=$NETPORT")
  PUB+=(-p "127.0.0.1:$SSHPORT:2223" -p "127.0.0.1:$WEBPORT:2280" -p "127.0.0.1:$SCPIPORT:2225")
  echo "USB ethernet: guest ssh on 127.0.0.1:$SSHPORT, web on http://127.0.0.1:$WEBPORT/, SCPI on 127.0.0.1:$SCPIPORT"
fi
if [ -n "$FX2LA" ]; then
  case "$FX2LA" in
    1) ARGS+=(-device "usb-fx2la,id=fx2la0,port=$LAPORT") ;;
    realtime) ARGS+=(-device "usb-fx2la,id=fx2la0,port=$LAPORT,realtime=on") ;;
    *) echo "FX2LA: want 1 or realtime" >&2; exit 1 ;;
  esac
  echo "FX2 logic analyzer (virtual, FX2LA=$FX2LA): port $LAPORT"
fi
if [ -n "$KINGSTLA" ]; then
  case "$KINGSTLA" in
    1) ARGS+=(-device "usb-kingstla,id=kingstla0,port=$LAPORT") ;;
    0x[0-9a-fA-F]*) ARGS+=(-device "usb-kingstla,id=kingstla0,port=$LAPORT,magic=$KINGSTLA") ;;
    *) echo "KINGSTLA: want 1 or the model's EEPROM byte (0x04, 0x07, 0x0a)" >&2; exit 1 ;;
  esac
  echo "Kingst LA1010 (virtual, KINGSTLA=$KINGSTLA): port $LAPORT"
fi
if [ -n "$SLOGICLA" ]; then
  case "$SLOGICLA" in
    1) SLOGICLA="" ;;
    realtime) SLOGICLA=",realtime=on" ;;
    *=*) SLOGICLA=",$SLOGICLA" ;;
    *) echo "SLOGICLA: want 1, realtime or OPTION=VALUE[,...]" >&2; exit 1 ;;
  esac
  ARGS+=(-device "usb-slogicla,id=slogicla0,port=$LAPORT$SLOGICLA")
  echo "Sipeed SLogic8 U2 (virtual$SLOGICLA): port $LAPORT"
fi
if [ -n "${EXTSERIAL:-}" ]; then
  [[ "$EXTSERIAL" =~ ^[0-9]+$ ]] || { echo "EXTSERIAL: want a TCP port, e.g. 5556" >&2; exit 1; }
  ARGS+=(-chardev "socket,id=extser,host=127.0.0.1,port=$EXTSERIAL,server=on,wait=off"
         -device "usb-serial,chardev=extser,id=extser0,port=$EXTPORT")
  echo "FTDI serial adapter (external module): port $EXTPORT, other end 127.0.0.1:$EXTSERIAL in the container"
fi
if [ -n "${UVCCAM:-}" ]; then
  { [ -z "${USB:-}" ] && [ "${USBNET:-0}" != 1 ] && [ -z "$FX2LA$KINGSTLA$SLOGICLA" ] && [ -z "${EXTSERIAL:-}${HOSTUSB:-}" ]; } || \
    { echo "UVCCAM: alone on the port (it needs high speed); or swap it in later, see suniv/README.md" >&2; exit 1; }
  UVCCAM=$(realpath "$UVCCAM")
  case "$UVCCAM" in "$(cd ../.. && pwd)"/*) ;; *) echo "UVCCAM: $UVCCAM must be inside the workspace" >&2; exit 1 ;; esac
  ARGS+=(-device "usb-uvccam,id=uvccam0,port=1,file=$(realpath --relative-to=. "$UVCCAM")")
  echo "USB camera (virtual): $UVCCAM"
fi
DEV=()
if [ -n "${HOSTUSB:-}" ]; then
  { [ -z "${USB:-}" ] && [ "${USBNET:-0}" != 1 ] && [ -z "$FX2LA$KINGSTLA$SLOGICLA" ] && [ -z "${EXTSERIAL:-}" ]; } || \
    { echo "HOSTUSB: not with USB/USBNET/FX2LA/EXTSERIAL (one high-speed root port)" >&2; exit 1; }
  [[ "$HOSTUSB" =~ ^[0-9a-fA-F]{4}:[0-9a-fA-F]{4}$ ]] || \
    { echo "HOSTUSB: want vid:pid, e.g. 0cf3:9271" >&2; exit 1; }
  HVID=${HOSTUSB%:*}; HVID=${HVID,,}; HPID=${HOSTUSB#*:}; HPID=${HPID,,}
  NODE=
  for d in /sys/bus/usb/devices/*; do
    [ "$(cat "$d/idVendor" 2>/dev/null)" = "$HVID" ] &&
      [ "$(cat "$d/idProduct" 2>/dev/null)" = "$HPID" ] || continue
    NODE=$(printf '/dev/bus/usb/%03d/%03d' "$(cat "$d/busnum")" "$(cat "$d/devnum")")
    break
  done
  [ -n "$NODE" ] || { echo "HOSTUSB: no $HVID:$HPID plugged in" >&2; exit 1; }
  [ -w "$NODE" ] || { echo "HOSTUSB: $NODE is not writable for you:" \
    "install suniv/70-dsomod-usb.rules (see the file), then replug it" >&2; exit 1; }
  ARGS+=(-device "usb-host,vendorid=0x$HVID,productid=0x$HPID,id=hostusb0,port=1")
  DEV=(--device "$NODE")
  echo "USB host device: $HVID:$HPID ($NODE)"
fi
[ "${USB_DEBUG:-0}" != 0 ] && ARGS+=(-global "allwinner-suniv-musb.debug=$USB_DEBUG")
[ "${USB_BUSY:-0}" != 0 ] && ARGS+=(-global "allwinner-suniv-musb.busyout=$USB_BUSY")
ARGS+=(-global "hantek-dso-fpga.gen-to=${GEN_TO:-1}")
[ "${DUT_FC:-0}" != 0 ] && ARGS+=(-global "hantek-dso-fpga.dut-fc-hz=$DUT_FC")
[ "${DUT_DIODE:-0}" != 0 ] && ARGS+=(-global "hantek-dso-fpga.dut-diode-ohm=$DUT_DIODE")
if [ -n "${GDB:-}" ]; then
  ARGS+=(-gdb tcp::1234)
  PUB+=(-p "127.0.0.1:$GDB:1234")
  echo "gdbstub: 127.0.0.1:$GDB"
fi
# shellcheck disable=SC2206
[ -n "${QEMU_EXTRA:-}" ] && ARGS+=($QEMU_EXTRA)

if [ "$MODE" = "--headless" ]; then
  rm -f "$B"/*.sock "$B"/console.log
  ARGS+=(-chardev "socket,id=ser0,path=$B/console.sock,server=on,wait=off,logfile=$B/console.log"
         -serial chardev:ser0
         -monitor "unix:$B/monitor.sock,server=on,wait=off"
         -qmp "unix:$B/qmp.sock,server=on,wait=off")
else
  ARGS+=(-serial mon:stdio)
fi

WS="$(cd ../.. && pwd)"
NAME=dsomod-suniv$SFX
IT=-it; [ "$MODE" = "--headless" ] && IT=-d
podman rm -f "$NAME" >/dev/null 2>&1 || true
exec podman run $IT --rm --name "$NAME" --memory=1g "${PUB[@]}" "${DEV[@]}" \
  -v "$WS":/work:Z -w /work/custom_fw/emu dsomod-env "$Q" "${ARGS[@]}"
