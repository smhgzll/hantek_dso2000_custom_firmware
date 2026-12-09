#!/bin/sh
# dsomod 70-network: network over the back USB port (USB_NET=ecm or rndis in
# /etc/dsomod/network.conf; off by default). The PC then sees a network adapter
# next to the scope's USBTMC interface; dsomod-net gives the scope's side a
# fixed address and the PC an address by DHCP.
#
# The function must be in the gadget before phoenix binds it: Hantek's
# /dso/etc/insmod_usb_driver (boot.sh, started by S31local.sh) adds gtmc to
# configs/c.1 and writes UDC, and a gadget cannot change after that without
# breaking the port's USB mode switch (see 10-usb-console). This script sorts
# after S30_usb_serial.sh and before S31local.sh, and runs in the foreground.
#
# NOT TESTED WITH A PC: the emulator's USB controller is host-only. Set
# USB_NET=0 and restart to get the stock back port back.
case "$1" in start) ;; *) exit 0 ;; esac
[ -f /tmp/dsomod-safeboot ] && exit 0      # safe mode (dsomod-boot): no dsomod services
CONF=/etc/dsomod/network.conf
v=$(sed -n 's/^USB_NET=//p' "$CONF" 2>/dev/null | tail -1)
case "$v" in ecm|rndis) ;; *) exit 0 ;; esac
en=$(sed -n 's/^ENABLED=//p' "$CONF" 2>/dev/null | tail -1)
[ "${en:-1}" = 0 ] && exit 0
[ -d /proc/sys/net/ipv4 ] || exit 0        # stock kernel: no TCP/IP, no ecm/rndis
OFF=/tmp/dsomod-usbnet.off       # why not; dsomod-net shows it
rm -f $OFF
CFS=/sys/kernel/config
grep -q " $CFS configfs" /proc/mounts || mount -t configfs none $CFS
G=$CFS/usb_gadget/g1
F=$G/functions/$v.usb0
# The controller has 5 IN endpoints for all functions. gtmc (USBTMC) takes 2,
# ecm/rndis 2, the USB serial console (10-usb-console) 2: all three do not
# fit. The gadget then fails to start ("usb_ep_autoconfig ... failed"), and in
# the emulator the front port stopped working too. So: not with the console,
# and not with any other function already in the configuration.
if [ -f /etc/init.d/S30_usb_serial.sh ] && [ -x /etc/acm_module/acm_gadget.sh ]; then
  echo "USB serial console is on" > $OFF
fi
for l in $G/configs/c.1/*; do
  [ -L "$l" ] || continue
  case "${l##*/}" in gtmc.*|$v.usb0) ;; *) echo "${l##*/} is in the USB gadget" > $OFF ;; esac
done
if [ -f $OFF ]; then
  echo "dsomod usbnet: off, $(cat $OFF) (too few USB endpoints for both)"
  exit 0
fi
mkdir -p $G/configs/c.1 2>/dev/null
if [ ! -d $F ]; then
  mkdir $F 2>/dev/null || { echo "dsomod usbnet: this kernel has no $v gadget function"; exit 0; }
fi
# the same two MAC addresses every boot, so the PC keeps the same adapter
M=/etc/dsomod/usbnet_mac
if [ ! -s $M ]; then
  for i in 1 2; do echo "02$(hexdump -n 5 -e '5/1 ":%02x"' /dev/urandom)"; done > $M.tmp && mv $M.tmp $M
fi
{ read -r host; read -r dev; } < $M
[ -n "$host" ] && echo "$host" > $F/host_addr 2>/dev/null
[ -n "$dev" ] && echo "$dev" > $F/dev_addr 2>/dev/null
# interface association descriptors (ecm, rndis, acm all use them) are only
# read by Windows when the device class says so (misc / common / IAD)
echo 0xef > $G/bDeviceClass
echo 0x02 > $G/bDeviceSubClass
echo 0x01 > $G/bDeviceProtocol
if [ "$v" = rndis ] && [ -d $G/os_desc ]; then
  # Microsoft OS descriptors: Windows binds its RNDIS driver by itself
  echo 1 > $G/os_desc/use
  echo 0xcd > $G/os_desc/b_vendor_code
  echo MSFT100 > $G/os_desc/qw_sign
  echo RNDIS > $F/os_desc/interface.rndis/compatible_id
  echo 5162001 > $F/os_desc/interface.rndis/sub_compatible_id
  [ -e $G/os_desc/c.1 ] || ln -s $G/configs/c.1 $G/os_desc/
fi
[ -e $G/configs/c.1/$v.usb0 ] || ln -s $F $G/configs/c.1/
echo "dsomod usbnet: $v function added (its usbN appears when phoenix starts the gadget)"
