# Network adapters and phones, step by step

[← Back to the README](../../README.md) · [Warnings](../../README.md#-warnings-and-risks-read-this-first) · unofficial, AI-generated firmware

Four ways to bring the scope into a network or onto the internet, all at the **front** USB port:

| | You need | Good for |
|---|---|---|
| [A WiFi adapter](#3-a-wifi-adapter) | a USB WiFi adapter with a driver here | the web page anywhere in the house |
| [A cable](#4-an-ethernet-adapter) | a USB Ethernet adapter and a router with a free socket | no password, no radio |
| [An Android phone](#5-an-android-phone) | the phone and its USB cable | no adapter at all |
| [An iPhone or iPad](#6-an-iphone-or-ipad) | the phone and its USB cable | no adapter at all |

> **What has really been tried.** On a real scope: only the TP-Link TL-WN722N **v1**. Everything else on this page was
> checked in the emulator without the real adapters and phones: the drivers load, the right one is chosen, and the way an
> Android phone presents itself works there up to the internet. **No other WiFi adapter, no Ethernet adapter, no Android
> phone and no iPhone has been plugged into a scope with it yet.** If you try one, please [report it](#8-report-an-adapter),
> also when it works.

The internet is used for the clock, for the weather on the [screen saver](../SCREENSAVER.md) and for time zones and names
you set yourself. The web page, SSH and SCPI only need the local network.

## 1. Does your adapter have a driver?

The name on the box is not enough: makers sell different chips under one name. What counts is the **USB ID**, two groups of
four characters such as `0bda:8174`.

1. Find the ID:
   - **Windows:** plug the adapter in, open Device Manager, right-click the adapter, **Properties → Details → Hardware Ids**.
     `USB\VID_0BDA&PID_8174` means `0bda:8174`.
   - **Linux:** `lsusb`
   - **macOS:** System Information → USB: Vendor ID and Product ID
   - **On the scope:** the [adapter report](#8-report-an-adapter) names it.
2. Search [the list of IDs](../ADAPTER_IDS.md) for it. The part of the list it stands in says which package you need.

The chips in short:

| Chip | Such as | Package |
|---|---|---|
| **WiFi 4** (2.4 GHz) | | |
| Atheros AR9271 | TP-Link TL-WN722N **v1** | main |
| Ralink RT2870, RT3070, RT5370, RT5572 | many small sticks | main |
| MediaTek MT7601U | many small sticks | main |
| Realtek RTL8188SU, RTL8191SU, **RTL8192SU**, RTL8712U | `0bda:8171`, `0bda:8172`, `0bda:8174` | **adapters** |
| Realtek RTL8188CUS, RTL8192CU, RTL8188EUS, RTL8188FTV, RTL8192EU, RTL8192FU, RTL8710BU | TP-Link TL-WN722N **v2/v3**, TL-WN725N v2, Edimax EW-7811Un | **adapters** (a few IDs also with main) |
| **WiFi 5** (2.4 and 5 GHz) | | |
| Realtek RTL8811AU, RTL8821AU, RTL8812AU, RTL8814AU | TP-Link Archer T2U Nano, T2U Plus | **adapters** |
| Realtek RTL8811CU, RTL8821CU, RTL8812BU, RTL8822BU, RTL8812CU, RTL8822CU, RTL8723DU | TP-Link Archer T3U, T3U Nano, T3U Plus, T4U v3 | **adapters** |
| MediaTek MT7610U, MT7612U | Alfa AWUS036ACM | **adapters** |
| **WiFi 6** (2.4 and 5 GHz) | | |
| MediaTek **MT7921AU** | Alfa AWUS036AXML, Comfast CF-952AX, Netgear A8000 and A7500, TP-Link Archer TXE50UH | **adapters** |
| **Ethernet** | | |
| Realtek RTL8152, RTL8153 (100 Mbit/s, 1 Gbit/s) | TP-Link UE300 | main |
| ASIX AX88172, AX88178, AX88772, AX88179 | many | main |
| Realtek RTL8155, RTL8156, RTL8157 (2.5 and 5 Gbit/s) | most 2.5 Gbit/s adapters | **adapters** |
| Aquantia AQC111, Microchip LAN75xx/78xx/95xx, Davicom DM96xx, MosChip, ADMtek Pegasus, RTL8150, SR9700, SR9800, CH9200 | | **adapters** |
| any adapter that follows CDC Ethernet, CDC NCM or RNDIS | | main |
| **Phones** | | |
| Android | | main |
| iPhone, iPad | | **adapters** |

**What does not work**

- **The other WiFi 6 and all WiFi 7 sticks** (MediaTek MT7902 and MT7925U, Realtek RTL8832AU/BU, RTL8852AU/BU, AIC8800).
  Their drivers need a much newer kernel than the scope's 5.2.
- **The 6 GHz band** of WiFi 6E. It needs a newer WiFi program than the scope's, which is from 2016.
- **A WiFi 6 stick beside another WiFi adapter.** The two need different WiFi parts of the kernel, and only one of them fits
  in at a time. Take one out; the scope changes over by itself within half a minute.
- **Networks that allow WPA3 only.** The scope's WiFi program (`wpa_supplicant` 2.6, from 2016) does not know WPA3; it joins
  with a WPA2 password. Set the router to "WPA2/WPA3" or use its guest network.
- **More speed.** A fast adapter does not make the scope faster: its USB port and its processor are the limit. What a WiFi 5
  or WiFi 6 adapter gives you is the 5 GHz band.

## 2. Install the packages

1. The scope needs dsomod **0.19.0 or later** and the **network kernel**. New to dsomod? Follow
   [the installation](../../README.md#installation) first. Updating? Install the new main package over the old one; the
   kernel stays as it is.
2. If the table above says **adapters** for yours: copy `dso3kb_dsomod_adapters.upk`, the **driver package**, from the [release](https://github.com/smhgzll/hantek_dso2000_custom_firmware/releases/tag/v0.19.0) to the USB stick and install it like
   every other package ([how](../../README.md#how-to-install-a-package)). Install it **after** the main package.
3. The scope restarts by itself. The stick then has `dsomod_adapters_install.log`.

The package needs about 10 MB of free space on the scope while it is installed, and takes about 4.4 MB for good.

| Message | Meaning |
|---|---|
| `FAILED: install dso3kb_dsomod_0.19.0.upk (or a newer one) first, then this package` | The main package is older or missing. Nothing was changed. Install the main package, then this one again. |
| `FAILED: not enough room on the flash to unpack the package (4348 KB were free)` | Nothing was changed. Make room (screenshots, waveforms and recordings saved on the scope) and install it again. |
| `NOTE: this kernel has no network - install the dsomod network kernel package` | The drivers are installed, but the scope still runs Hantek's kernel. Install `dso3kb_dsomod_kernel_net.upk`. |
| `NOTE: these drivers are for the network kernel; the firewall kernel cannot use them` | You run the self-built firewall kernel. It has its own drivers. |

You need this package once. It stays when you update dsomod later, and `dso3kb_dsomod_uninstall.upk` removes it with the
rest.

## 3. A WiFi adapter

1. Give the scope the name and password of your WiFi with a `dsomod_wifi.txt` on a USB stick:
   [step 5 of the installation](../../README.md#installation). You need this once.
2. Take the stick out and plug the adapter into the front port. For stick and adapter together use a USB hub, best one with
   its own power supply.
3. Wait 10 to 20 seconds. Then press **Utility → System → Net Info** (page 1, **F4**). It says `WiFi`, the name of your network, and the
   address of the web page, such as `http://192.168.1.20/`.

Some adapters first show up as a CD with a Windows driver on it. The scope ejects that CD by itself; the adapter comes back
as a network adapter a few seconds later. (Not tried with a real one.)

## 4. An Ethernet adapter

1. Plug the adapter into the front port and the cable into your router.
2. If you have never set up a network on this scope: **Utility → System → Network** (page 1, **F2**) **→ On**. The message is
   `Network on: for a cable or a phone (WiFi: dsomod_wifi.txt)`. No file on a stick is needed.
3. Wait 10 seconds and press **Net Info**. It says `Wired` and the address.
4. Open the address in a browser. If you never set a password, the page asks you to choose one.

## 5. An Android phone

The phone shares its internet, from mobile data or from its own WiFi, over the USB cable.

1. On the scope, once: **Utility → System → Network → On**.
2. Connect the phone to the **front** port with a cable that carries data, not only power. The phone starts to charge. Better
   use a USB hub with its own power supply: how much current the scope's port can give is not known.
3. On the phone open **Settings → Network & internet → Hotspot & tethering** and turn on **USB tethering**. On Samsung phones
   it is **Settings → Connections → Mobile Hotspot and Tethering**. The switch can only be turned on while the cable is in.
4. Wait 10 seconds and press **Net Info** on the scope. It says `Wired` and the address the phone gave.
5. To see the scope's web page, type that address into the phone's browser (not tried yet).

The switch goes off when you pull the cable. Turn it on again the next time. If mobile data is used, it costs data volume; the
scope itself needs very little (the time, the weather).

## 6. An iPhone or iPad

This needs the adapters package. An iPhone only talks to devices it trusts, so there is one more step the first time.

1. On the scope, once: **Utility → System → Network → On**.
2. On the iPhone open **Settings → Personal Hotspot** and turn on **Allow Others to Join**. If there is no Personal Hotspot,
   your mobile plan does not allow it.
3. Unlock the iPhone and connect it to the **front** port, best through a USB hub with its own power supply.
4. The first time ever, the scope makes its keys: `iPhone: making the keys for the pairing (once), please wait`. This took
   about 25 seconds in the emulator.
5. The scope says `iPhone: unlock it and tap Trust on its screen`. On the iPhone tap **Trust** and enter its code.
6. The scope says `iPhone: paired`. Wait 10 seconds and press **Net Info**: `Wired` and an address.

The next time only steps 2 and 3 are needed. The scope keeps its keys and the phones it knows in `/var/lib/lockdown`, which
only root can read.

| Message on the scope | What to do |
|---|---|
| `An iPhone needs one more package: dso3kb_dsomod_adapters.upk` | [Install it](#2-install-the-packages). |
| `iPhone: unlock it, unplug it and plug it in again` | The phone was locked. Unlock it before you plug it in. |
| `iPhone: not paired. Unplug it, plug it in and tap Trust` | "Don't Trust" was tapped, or nothing at all. |
| `iPhone: turn on Settings > Personal Hotspot > Allow Others to Join` | The phone trusts the scope, but its hotspot is off. |

## 7. If it does not work

| You see | Reason and what to do |
|---|---|
| `USB adapter 0bda:8174 needs one more package: dso3kb_dsomod_adapters.upk` (with the ID of yours) | [Install that package](#2-install-the-packages), then plug the adapter in again. |
| `USB adapter 0e8d:7961 does not work beside the other WiFi adapter: take that one out` (with the ID of yours) | A WiFi 6 stick and another WiFi adapter are plugged in. Take out the one you do not want and wait half a minute. |
| Net Info: `No TCP/IP in this kernel: install the network kernel` | Install `dso3kb_dsomod_kernel_net.upk`. Read [the warnings](../../README.md#-warnings-and-risks-read-this-first) first. |
| Net Info: `No network settings: turn on Network, or use dsomod_wifi.txt` | Cable or phone: **Utility → System → Network → On**. WiFi: the file on the stick. |
| Net Info: `Network is off` | **Utility → System → Network → On** |
| Net Info: `No network adapter plugged in` | The scope sees no adapter it can use. Look for the ID in [the list](../ADAPTER_IDS.md). If it is there, try another socket of the hub or plug it in directly, then make an [adapter report](#8-report-an-adapter). Android: USB tethering is off. |
| Net Info shows `Wired` without an address | The cable has no link, or the router gave no address. |
| It worked until you added `DRIVERS=` to `dsomod_wifi.txt` | That line turns the automatic choice off, and only the drivers in it are loaded. Leave it out. |

## 8. Report an adapter

Works or not, a report helps the next person: nobody here owns these adapters.

1. Plug the adapter in and wait 20 seconds. Take it out again if you have no hub: the scope remembers what it saw until it is
   switched off.
2. Plug a USB stick in and press **Utility → System**, go to the **last page**, then **Adapter Report**.
3. After about two seconds the scope says `Adapter report saved: dsomod_adapters.txt`. (`Adapter report: no USB stick` means that the stick is not in
   or not ready yet: wait a moment and press again.)
4. Open an [issue](https://github.com/smhgzll/hantek_dso2000_custom_firmware/issues), write what works, and attach the file.

The file holds the adapter's ID and name, its driver and what the kernel said. Serial numbers, MAC addresses and the names of
WiFi networks are taken out; look through it before you send it all the same.

How the drivers are built and chosen: [design notes](../../workspace/custom_fw/docs/NETWORK.md#drivers-by-the-adapters-id-and-phones-0190),
[the drivers' origins and licences](../../workspace/custom_fw/kernel/netdrv/README.md).
