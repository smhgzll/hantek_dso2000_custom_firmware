# the adapters package's files (sourced by the dsomod uninstall package, after
# 70-network's part, which takes the whole module folder with it)
kv=$(cat /usr/share/dsomod-net/kernel_release 2>/dev/null)
rm -rf /usr/share/dsomod-net/adapters /lib/firmware/rtw88 /lib/firmware/mediatek /var/lib/lockdown
rm -f /usr/bin/dsomod-usbmuxd /lib/firmware/mt7662.bin /lib/firmware/mt7662_rom_patch.bin
for f in rtl8188eufw rtl8188fufw rtl8192fufw rtl8710bufw_SMIC rtl8710bufw_UMC rtl8712u; do
  rm -f "/lib/firmware/rtlwifi/$f.bin"
done
rmdir /lib/firmware/rtlwifi 2>/dev/null
[ -n "$kv" ] && rm -rf "/lib/modules/$kv/kernel/drivers/net/adapters"
true
