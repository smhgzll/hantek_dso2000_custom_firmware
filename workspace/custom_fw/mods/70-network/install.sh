# runs on the scope (sourced, cwd = this mod's package dir)
# put_file FILE PATTERN: FILE.new replaces FILE only when it still holds
# PATTERN and is on the flash, so a power cut leaves the old or the new file,
# never an empty one (docs/RECOVERY.md U8, B4)
put_file() {
  if [ -s "$1.new" ] && grep -q "$2" "$1.new"; then
    sync && mv -f "$1.new" "$1" && sync
  else
    rm -f "$1.new"; echo "    $1: the new version looked wrong, the old one stays"; return 1
  fi
}
chmod 755 /usr/sbin/dsomod-net /usr/sbin/dsomod-firewall /usr/share/dsomod-net/udhcpc.script \
          /etc/init.d/S98network.sh /etc/init.d/S30usbnet.sh /etc/init.d/S01kmodset.sh
# Stock mdev rule "wlan[0-9] ... @(/etc/mdev/mount.sh $INTERFACE)" calls mount.sh
# without a mount point, which then loops forever (mount + dbus_snd every second)
# for every WiFi interface. Shadow it with a plain rule (mdev uses the first match).
if [ -f /etc/mdev.conf ] && ! grep -q '^# dsomod 70-network' /etc/mdev.conf; then
  cp -p /etc/mdev.conf /etc/mdev.conf.new
  { printf '# dsomod 70-network: stock wlan rule below would loop forever in mount.sh\n'
    printf 'wlan[0-9]*\t0:0\t0660\n'
    cat /etc/mdev.conf; } > /etc/mdev.conf.new && put_file /etc/mdev.conf '^# dsomod 70-network'
fi
# Newer Hantek factory images ship OpenSSH sshd and rpcbind init scripts (seen on a
# DSO2D15 with kernel #156). They are inert on the stock kernel (no TCP/IP). With the
# network kernel, sshd would take port 22 from dsomod's dropbear (and ignore the SSH
# on/off setting) and rpcbind would listen on port 111. Park them while this mod is
# installed; uninstall.sh puts them back.
for s in S50sshd S30rpcbind; do
  if [ -f /etc/init.d/$s ]; then
    mkdir -p /etc/dsomod/parked-init && mv /etc/init.d/$s /etc/dsomod/parked-init/$s \
      && echo "    parked /etc/init.d/$s (restored on uninstall)"
  fi
done
killall sshd rpcbind 2>/dev/null
# Hantek's avahi service files announce ssh and sftp-ssh on port 22, but there
# is no sftp server. dsomod-net writes its own (dsomod-*.service: web, ssh,
# SCPI) for what really runs; park the stock ones, uninstall.sh puts them back.
for f in /etc/avahi/services/ssh.service /etc/avahi/services/sftp-ssh.service; do
  if [ -f "$f" ]; then
    mkdir -p /etc/dsomod/parked-avahi && mv "$f" /etc/dsomod/parked-avahi/ \
      && echo "    parked $f (restored on uninstall)"
  fi
done
kv=$(cat /usr/share/dsomod-net/kernel_release 2>/dev/null)
[ -n "$kv" ] && echo "    network modules for kernel $kv; running kernel $(uname -r)"
[ -d /proc/sys/net/ipv4 ] || echo "    NOTE: running kernel has no TCP/IP - install the dsomod network kernel package"
true
