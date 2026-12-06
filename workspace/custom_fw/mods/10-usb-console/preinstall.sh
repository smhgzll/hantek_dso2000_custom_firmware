# runs on the scope before rootfs/ is copied (sourced, cwd = this mod's package dir).
# A USB console that was there before dsomod (e.g. DavidAlfa's USB_Console
# package, found on a real DSO2D15) is the owner's: remember it, so that
# uninstalling dsomod leaves it in place.
if [ ! -f /etc/dsomod/mods/10-usb-console.uninstall ] && [ -f /etc/acm_module/acm_gadget.sh ]; then
  touch /etc/dsomod/usb-console.preexisting
  echo "    USB console was already installed: uninstall will keep it"
fi
true
