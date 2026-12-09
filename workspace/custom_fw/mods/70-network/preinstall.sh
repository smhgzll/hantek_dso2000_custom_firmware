# runs on the scope before rootfs.tar is unpacked (sourced, cwd = this mod's package dir)
# While the firewall kernel runs, its own module set is mounted over
# /lib/modules/<release> (S01kmodset.sh). Unmount it first, or this mod's
# modules (built for the network kernel) would be unpacked into that set.
kv=$(uname -r)
if grep -q " /lib/modules/$kv " /proc/mounts; then
  umount "/lib/modules/$kv" 2>/dev/null || umount -l "/lib/modules/$kv"
  echo "    unmounted the firewall kernel's module set from /lib/modules/$kv"
fi
true
