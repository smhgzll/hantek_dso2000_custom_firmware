# rtl-sdr's tuner driver

`tuner_r82xx.c`, `tuner_r82xx.h` and `rtlsdr_i2c.h` are unmodified files of [rtl-sdr](https://github.com/osmocom/rtl-sdr) 2.0.2 (commit 619ac31, 2024-04-23), Copyright (C) 2013 Mauro Carvalho Chehab, Steve Markgraf and others. GPL-2.0-or-later, see [COPYING](COPYING).

They set the R820T, R820T2 and R828D tuners of RTL2832U sticks. [`rtl.c`](../dsomod/rtl.c) in dsomod is their other half: it talks to the RTL2832U over Linux' usbfs, without libusb. The order of its register writes, the filter and the list of known sticks are from rtl-sdr's `librtlsdr.c` (Copyright (C) 2012-2014 Steve Markgraf, Dimitri Stolnikov and others, same licence).
