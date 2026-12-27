# The iPhone program: dsomod-usbmuxd

An iPhone gives its Personal Hotspot over USB only to a computer that it trusts. This program asks for that trust
("Trust This Computer?" on the phone), remembers it, and switches the phone to the configuration with the network in it.
The kernel's `ipheth` does the rest. `dsomod-net` starts it while an iPhone is plugged in and stops it afterwards.

It is `usbmuxd` with everything it needs, in one static file (1.3 MB):

| `src/` | Version | Licence |
|---|---|---|
| [usbmuxd](https://github.com/libimobiledevice/usbmuxd) | commit `78a75a31a6c016782a7aeb82cc14b331a7adbc83` | GPL-2.0 or GPL-3.0 |
| [libimobiledevice](https://github.com/libimobiledevice/libimobiledevice) | 1.4.0 | LGPL-2.1-or-later |
| [libimobiledevice-glue](https://github.com/libimobiledevice/libimobiledevice-glue) | 1.3.3 | LGPL-2.1-or-later |
| [libusbmuxd](https://github.com/libimobiledevice/libusbmuxd) | 2.1.1 | LGPL-2.1-or-later |
| [libplist](https://github.com/libimobiledevice/libplist) | 2.9.1 | LGPL-2.1-or-later |
| [libusb](https://github.com/libusb/libusb) | 1.0.30 | LGPL-2.1-or-later |
| [Mbed TLS](https://github.com/Mbed-TLS/mbedtls) | 2.28.10 | Apache-2.0 or GPL-2.0-or-later |

The archives hold the authors' files. `patches/` holds two changes:

* **The keys are made once.** A pairing needs two RSA keys. The scope's processor needs half a minute or more for them, and
  the phone would wait in the middle of the pairing. They are made before the phone is spoken to and kept in
  `/var/lib/lockdown`, readable for root only.
* **The certificates start two days earlier**, and never before 2026: the scope may not know the time yet.

Build: `make iphone` in `workspace/custom_fw`. Result: `build/iphone/dsomod-usbmuxd`.

**It has never spoken to a real iPhone.** What was tried: it makes and keeps the keys on an ARM processor in an emulator,
its certificates are right, and `dsomod-net` starts and stops it.
