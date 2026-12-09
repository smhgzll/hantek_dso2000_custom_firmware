#!/bin/sh
# dsomod boot splash (docs/SPLASH.md): drawn once into the framebuffer while
# rcS goes on, long before phoenix (started by S31local.sh) draws anything;
# phoenix then draws over it. Nothing keeps running. SPLASH=0 in
# /etc/dsomod/dsomod.conf ("dsomod splash off") turns it off. In safe mode
# (/tmp/dsomod-safeboot) it says so at the bottom.
[ -f /tmp/dsomod-nomods ] && exit 0          # the "no mods" boot level (S04dsomod-boot.sh)
case "$1" in
  # in the background: loading the program from flash took 0.6-1 s at boot
  # in the emulator, and rcS must not wait for it (it ends itself within 5 s)
  start) [ -x /usr/bin/dsomod ] && /usr/bin/dsomod splash boot & ;;
esac
