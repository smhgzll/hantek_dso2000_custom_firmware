if [ -f /etc/dsomod/usb-console.preexisting ]; then
  # installed before dsomod: not ours to remove. It was on then (it has no
  # switch of its own), so turn it on again if dsomod turned it off.
  rm -f /etc/dsomod/usb-console.preexisting
  chmod +x /etc/init.d/S30_usb_serial.sh /etc/acm_module/acm_gadget.sh 2>/dev/null
  grep -q 'ttyGS0' /etc/inittab || \
    echo 'console::respawn:/sbin/getty -L ttyGS0 0 linux' >> /etc/inittab
else
  rm -rf /etc/acm_module /etc/init.d/S30_usb_serial.sh
  sed -i '/ttyGS0/d' /etc/inittab
fi
true
