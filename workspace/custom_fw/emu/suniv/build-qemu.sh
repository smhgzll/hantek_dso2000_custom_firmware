#!/bin/sh
# Build qemu-system-arm with the hantek-dso2c10 (Allwinner suniv) machine.
# Runs inside the dsomod-env container (see emu/Makefile: suniv-qemu).
#
#   JOBS=3 ./build-qemu.sh      (keep JOBS low: the host is short on RAM)
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
EMU=$(dirname "$HERE")
VER=11.1.4
SRC="$EMU/build/qemu-$VER"
OUT="$EMU/build/qemu-suniv"
JOBS=${JOBS:-3}

if [ ! -d "$SRC" ]; then
  [ -f "$EMU/dl/qemu-$VER.tar.xz" ] || \
    wget -q -O "$EMU/dl/qemu-$VER.tar.xz" "https://download.qemu.org/qemu-$VER.tar.xz"
  tar -C "$EMU/build" -xJf "$EMU/dl/qemu-$VER.tar.xz"
fi
"$HERE/apply-overlay.sh" "$SRC"

mkdir -p "$OUT"
cd "$OUT"
# libusb: usb-host, real USB devices (WiFi dongles) on the scope's port
OPTS="--target-list=arm-softmmu \
      --without-default-devices --with-devices-arm=suniv \
      --enable-fdt=system --enable-slirp --enable-vnc --enable-libusb \
      --disable-docs --disable-gtk --disable-sdl --disable-opengl \
      --disable-guest-agent --disable-tools --disable-xen \
      --disable-spice --disable-capstone --disable-werror"
# configure again when the options change (it resets meson's state itself)
if [ ! -f build.ninja ] || [ "$(cat .dsomod-configure 2>/dev/null)" != "$OPTS" ]; then
  # shellcheck disable=SC2086
  "$SRC/configure" $OPTS
  printf '%s' "$OPTS" > .dsomod-configure
fi
ninja -j"$JOBS" qemu-system-arm
ls -la "$OUT/qemu-system-arm"
./qemu-system-arm -M help | grep -i hantek
