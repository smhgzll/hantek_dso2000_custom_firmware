# runs on the scope before rootfs/ is copied (sourced, cwd = this mod's package dir).
# A USB console that was there before dsomod (e.g. DavidAlfa's USB_Console
# package, found on a real DSO2D15) is the owner's: remember it, so that
# uninstalling dsomod leaves it in place.
if [ ! -f /etc/dsomod/mods/10-usb-console.uninstall ] && [ -f /etc/acm_module/acm_gadget.sh ]; then
  touch /etc/dsomod/usb-console.preexisting
  echo "    USB console was already installed: uninstall will keep it"
fi
# A console that is off (dsomod usbport / dsomod menu > Tools > Back USB port,
# or the older switch that only cleared S30_usb_serial.sh's x bit) stays off:
# copying rootfs/ makes the files executable again. install.sh reads the mark.
rm -f /etc/dsomod/usb-console.off
if [ -f /etc/acm_module/acm_gadget.sh ] && \
   { [ ! -x /etc/acm_module/acm_gadget.sh ] || [ ! -x /etc/init.d/S30_usb_serial.sh ]; }; then
  mkdir -p /etc/dsomod && touch /etc/dsomod/usb-console.off
fi
true
