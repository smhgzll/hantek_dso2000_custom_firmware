# fx2lafw (sigrok) for `dsomod la`

Firmware for USB logic analyzers built on the Cypress FX2 (CY7C68013A). These
analyzers have no firmware of their own: `dsomod la` loads one of these files into
the FX2's RAM each time the analyzer is plugged in.

The files are from **sigrok-firmware-fx2lafw 0.1.7** (2019-11-14), unchanged:

| File | For | sha256 |
|---|---|---|
| `fx2lafw-saleae-logic.fw` | 0925:3881, "Saleae Logic" and its clones | `dbb9fc37e9cceaa1034f6f68d99d752e0570f449b3a6c1b7dec45df28e614863` |
| `fx2lafw-cypress-fx2.fw` | 04b4:8613, a bare FX2 board without an EEPROM | `db2f52ff5d79b771b0251cc90ba096b20bbb9511c37a88bc3028c89d3458862b` |
| `fx2lafw-sigrok-fx2-8ch.fw` | 1d50:608c, sigrok's own FX2 board | `b667d878d5455f854bd912704c68cc2cf25702032e72ff825393409890a86e37` |
| `fx2lafw-cwav-usbeeax.fw` | 08a9:0014, "USBee AX" and its clones | `b96fcce1da66f0b96a1d02ecb94c72ca976f92410d205207b2d200be7fa1d6ed` |

They come from the binary release
`https://sigrok.org/download/binary/sigrok-firmware-fx2lafw/sigrok-firmware-fx2lafw-bin-0.1.7.tar.gz`
(sha256 `c876fd075549e7783a6d5bfc8d99a695cfc583ddbcea0217d8e3f9351d1723af`).

## Licence

fx2lafw is free software under the GNU General Public License, version 2 or later
([COPYING](COPYING)); some of its source files (fx2lib) are under the LGPL 2.1 or
later. The source of exactly this version is in this folder:
`sigrok-firmware-fx2lafw-0.1.7.tar.gz`, from
`https://sigrok.org/download/source/sigrok-firmware-fx2lafw/sigrok-firmware-fx2lafw-0.1.7.tar.gz`
(sha256 `a3f440d6a852a46e2c5d199fc1c8e4dacd006bc04e0d5576298ee55d056ace3b`). It
builds with sdcc; see its README.

The dsomod package installs the four `.fw` files and `COPYING` in
`/usr/share/dsomod/fx2lafw/` on the scope.
