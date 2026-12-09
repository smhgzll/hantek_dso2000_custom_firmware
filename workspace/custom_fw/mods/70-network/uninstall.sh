/usr/sbin/dsomod-net stop >/dev/null 2>&1
if [ -f /etc/mdev.conf ]; then
  grep -vxF -e '# dsomod 70-network: stock wlan rule below would loop forever in mount.sh' \
            -e "$(printf 'wlan[0-9]*\t0:0\t0660')" /etc/mdev.conf > /etc/mdev.conf.new \
    && mv /etc/mdev.conf.new /etc/mdev.conf
fi
rm -f /usr/sbin/dsomod-net /usr/sbin/dsomod-firewall /etc/init.d/S98network.sh /etc/init.d/S30usbnet.sh \
      /etc/init.d/S01kmodset.sh /etc/dsomod/usbnet_mac /lib/firmware/ath9k_htc/htc_9271-1.4.0.fw \
      /lib/firmware/rt2870.bin /lib/firmware/regulatory.db /lib/firmware/regulatory.db.p7s \
      /lib/firmware/mt7601u.bin
for f in rtl8192cufw_A rtl8192cufw_B rtl8192cufw_TMSC rtl8192eu_nic rtl8723aufw_A rtl8723aufw_B \
         rtl8723aufw_B_NoBT rtl8723bu_nic; do rm -f "/lib/firmware/rtlwifi/$f.bin"; done
rmdir /lib/firmware/ath9k_htc /lib/firmware/rtlwifi 2>/dev/null
kv=$(cat /usr/share/dsomod-net/kernel_release 2>/dev/null)
# the firewall kernel's set mounted over it (S01kmodset.sh) is not ours: unmount it first
[ -n "$kv" ] && grep -q " /lib/modules/$kv " /proc/mounts && { umount "/lib/modules/$kv" 2>/dev/null || umount -l "/lib/modules/$kv"; }
[ -n "$kv" ] && [ -f "/lib/modules/$kv/modules.dep" ] && rm -rf "/lib/modules/$kv"
# the SSH login "admin" (dsomod ssh-user), only if it is ours
if grep -q '^admin:x:0:0:dsomod admin:' /etc/passwd 2>/dev/null; then
  grep -v '^admin:' /etc/passwd > /etc/passwd.dsomod && mv /etc/passwd.dsomod /etc/passwd
  grep -v '^admin:' /etc/shadow > /etc/shadow.dsomod && chmod 600 /etc/shadow.dsomod && mv /etc/shadow.dsomod /etc/shadow
fi
# Hantek's sshd / rpcbind init scripts parked by install.sh
for s in /etc/dsomod/parked-init/S*; do [ -f "$s" ] && mv "$s" /etc/init.d/; done
rmdir /etc/dsomod/parked-init 2>/dev/null
# mDNS: dsomod's service files out, Hantek's back
rm -f /etc/avahi/services/dsomod-*.service
for f in /etc/dsomod/parked-avahi/*.service; do [ -f "$f" ] && mv "$f" /etc/avahi/services/; done
rmdir /etc/dsomod/parked-avahi 2>/dev/null
rm -f /usr/share/dsomod/menu.d/70-network.menu /usr/share/dsomod/menu.d/74-mqtt.menu
# MQTT's settings hold a password, like network.conf
rm -f /etc/dsomod/mqtt.conf /etc/dsomod/mqtt-ca.pem
rm -rf /tmp/dsomod-mqtt
rm -rf /usr/share/dsomod-net /etc/dsomod/network.conf /etc/dsomod/ssh /etc/dsomod/web_password /tmp/dsomod-net
true
