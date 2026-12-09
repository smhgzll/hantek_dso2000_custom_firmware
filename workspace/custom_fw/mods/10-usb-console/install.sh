# runs on the scope (sourced by do_update.sh). rootfs/ is already copied to /.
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
if [ -f /etc/dsomod/usb-console.off ]; then
  # it was off (preinstall.sh): the back USB port may be in use for the
  # network, and both do not fit (dsomod usbport)
  chmod -x /etc/init.d/S30_usb_serial.sh /etc/acm_module/acm_gadget.sh
  cp -p /etc/inittab /etc/inittab.new && sed '/ttyGS0/d' /etc/inittab > /etc/inittab.new \
    && put_file /etc/inittab '::sysinit:'
  rm -f /etc/dsomod/usb-console.off
  echo "    USB console stays off (dsomod menu > Tools > Back USB port)"
else
  grep -q 'ttyGS0' /etc/inittab || { cp -p /etc/inittab /etc/inittab.new \
    && { cat /etc/inittab; echo 'console::respawn:/sbin/getty -L ttyGS0 0 linux'; } > /etc/inittab.new \
    && put_file /etc/inittab '::sysinit:'; }
fi
true
