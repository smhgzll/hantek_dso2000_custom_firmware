# runs on the scope (sourced by do_update.sh). rootfs/ is already copied to /.
if [ -f /etc/dsomod/usb-console.off ]; then
  # it was off (preinstall.sh): the back USB port may be in use for the
  # network, and both do not fit (dsomod usbport)
  chmod -x /etc/init.d/S30_usb_serial.sh /etc/acm_module/acm_gadget.sh
  sed -i '/ttyGS0/d' /etc/inittab
  rm -f /etc/dsomod/usb-console.off
  echo "    USB console stays off (dsomod menu > Tools > Back USB port)"
else
  grep -q 'ttyGS0' /etc/inittab || \
    echo 'console::respawn:/sbin/getty -L ttyGS0 0 linux' >> /etc/inittab
fi
true
