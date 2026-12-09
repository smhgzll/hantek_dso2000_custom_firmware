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
if [ -f /etc/dsomod/usb-console.preexisting ]; then
  # installed before dsomod: not ours to remove. It was on then (it has no
  # switch of its own), so turn it on again if dsomod turned it off.
  rm -f /etc/dsomod/usb-console.preexisting
  chmod +x /etc/init.d/S30_usb_serial.sh /etc/acm_module/acm_gadget.sh 2>/dev/null
  grep -q 'ttyGS0' /etc/inittab || { cp -p /etc/inittab /etc/inittab.new \
    && { cat /etc/inittab; echo 'console::respawn:/sbin/getty -L ttyGS0 0 linux'; } > /etc/inittab.new \
    && put_file /etc/inittab '::sysinit:'; }
else
  rm -rf /etc/acm_module /etc/init.d/S30_usb_serial.sh
  cp -p /etc/inittab /etc/inittab.new && sed '/ttyGS0/d' /etc/inittab > /etc/inittab.new \
    && put_file /etc/inittab '::sysinit:'
fi
true
