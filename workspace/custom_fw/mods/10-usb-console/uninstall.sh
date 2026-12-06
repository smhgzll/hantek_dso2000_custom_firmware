if [ -f /etc/dsomod/usb-console.preexisting ]; then
  # installed before dsomod: not ours to remove
  rm -f /etc/dsomod/usb-console.preexisting
else
  rm -rf /etc/acm_module /etc/init.d/S30_usb_serial.sh
  sed -i '/ttyGS0/d' /etc/inittab
fi
