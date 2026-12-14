#!/bin/sh
# dsomod 70-network: the module set of the kernel that runs (docs/kernel.md,
# "The firewall kernel").
# The firewall kernel (dso3kb_dsomod_kernel_fw.upk) has the same release
# (uname -r) as the network kernel, so Hantek's own modules load on both, but
# network modules must be built for it: netfilter changes structures they use.
# While it runs, its own set, /lib/modules/dsomod-fw/<release>, is mounted over
# /lib/modules/<release> (the network kernel's set from this mod). Without its
# set an empty folder is mounted there instead, so no module built for the
# network kernel is loaded into it. With any other kernel this does nothing.
# Runs before mdev (S10) loads drivers for devices already plugged in.
case "$1" in
  start) ;;
  *) exit 0 ;;
esac
if ! grep -q '@dsomod-fw)' /proc/version 2>/dev/null; then
  # The first network kernel (6 Dec 2026, builds before #7) shows snow where the
  # boot logo belongs (docs/kernel.md, patch 0002): black until the splash, so
  # it is seen for a moment only. The network kernel package of any later
  # version ends it for good.
  grep -q 'gcc version 12\..* #[1-6] .* 2026$' /proc/version 2>/dev/null &&
    dd if=/dev/zero of=/dev/fb0 bs=8192 count=94 2>/dev/null
  exit 0
fi
kv=$(uname -r)
d=/lib/modules/$kv
s=/lib/modules/dsomod-fw/$kv
# a bind mount on the same file system: busybox's mountpoint does not see it
grep -q " $d " /proc/mounts && exit 0
mkdir -p "$d"
if [ -f "$s/modules.dep" ] && mount -o bind "$s" "$d"; then
  echo "dsomod: firewall kernel, modules from $s" > /dev/kmsg
elif mount -t tmpfs -o size=64k,mode=755 dsomod-nomodules "$d"; then
  echo "dsomod: firewall kernel without its modules ($s): none are loaded" > /dev/kmsg
else
  echo "dsomod: firewall kernel: $d could not be covered; its modules are for another kernel" > /dev/kmsg
fi
exit 0
