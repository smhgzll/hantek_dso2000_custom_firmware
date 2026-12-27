# Drivers for more network adapters and for phones

Linux 5.2, the scope's kernel, is from 2019. These drivers are newer than it, or were never in it.
`../build_netdrv.sh` builds them as modules for the network kernel; the kernel itself is not built again.
[The guide](../../../../docs/guides/network-adapters.md) says which adapter needs which.

| `src/` | Chips | Where from | Licence |
|---|---|---|---|
| `r92su.tar.xz` | RTL8188SU, RTL8191SU, RTL8192SU, RTL8712U | [jschultz/rtl8192su](https://github.com/jschultz/rtl8192su), commit `f2e915dafb19d6749113a508852ef981ff7ae01d` (the work of Christian Lamparter and others) | GPL-2.0-or-later and GPL-2.0, see each file |
| `rtl8xxxu.tar.xz` | RTL8188CU/EU/FU, RTL8192CU/EU/FU, RTL8710BU, RTL8723AU/BU | Linux 6.12.123 | GPL-2.0 |
| `rtw88.tar.xz` | RTL8723DU, RTL8811AU/CU, RTL8812AU/BU/CU, RTL8814AU, RTL8821AU/CU | [lwfinger/rtw88](https://github.com/lwfinger/rtw88), commit `f1dd7c3a5b87478ab23c3dbb1f8f0d6b82f3f71c` | GPL-2.0 or BSD-3-Clause |
| `r8152.tar.xz` | RTL8152, RTL8153, RTL8155, RTL8156, RTL8157 (100 Mbit/s to 5 Gbit/s Ethernet) | Realtek's r8152 2.22.1 as in [wget/realtek-r8152-linux](https://github.com/wget/realtek-r8152-linux), commit `113695b1a1b31f08d0c84370d29f3752802d8c3c` | GPL-2.0 |
| `ipheth.tar.xz` | iPhone and iPad (Personal Hotspot over USB) | Linux 6.12.123 | BSD-3-Clause or GPL-2.0 |

* `src/` holds the authors' files unchanged, but only those that are compiled.
* `patches/` holds what makes them fit Linux 5.2, `compat.h` the functions that 5.2 does not have.
* `kbuild/` says what is built out of them.

The script also builds drivers out of Linux 5.2's own source that the scope's kernel configuration leaves out:
other USB Ethernet chips (ASIX AQC111, Microchip LAN75xx/78xx/95xx, Davicom, MosChip, Pegasus, RTL8150, SR9700/9800,
CH9200), Android phones (`rndis_host`, `cdc_ncm`, `cdc_ether`) and MediaTek's MT7610U and MT7612U (`mt76`).

## WiFi 6: `wifi6/`

MediaTek's driver for the MT7921AU (`mt7921u`) needs a newer WiFi stack than Linux 5.2 has.
`wifi6/backports-6.1.145-mt7921u.tar.xz` is [backports](https://backports.docs.kernel.org) 6.1.145-1 from
[kernel.org](https://cdn.kernel.org/pub/linux/kernel/projects/backports/stable/v6.1.145/) (GPL-2.0, the driver ISC),
with the drivers left out that are not built. `../build_wifi6.sh` builds it.

* It brings its own `cfg80211` and `mac80211`. They export the same functions as the kernel's, so only one of the two pairs
  can be loaded. They are called `w6_cfg80211`, `w6_mac80211` and so on here, so that `modprobe` cannot mix them up.
* **One correction:** this code calls `kfree_rcu()` with nothing to free, which newer kernels allow. Linux 5.2 crashes there, each
  time an adapter is taken out. `build_wifi6.sh` gives it a `kfree_rcu()` that looks first.
* `dsomod-net` unloads one pair and loads the other when another adapter is plugged in (`wifi_stack`).
* The USB IDs of four more sticks were taken over from today's Linux.
* `w6_hwsim.ko` makes two WiFi adapters out of nothing, for the emulator. It is not in the package.
