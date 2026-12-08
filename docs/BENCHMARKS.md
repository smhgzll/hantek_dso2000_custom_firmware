# Benchmarks

**No benchmarks have been run on a real scope yet.** This page holds measured numbers
only. Each one says where it was measured and how. Emulator figures say nothing about
the speed of a real scope: the suniv emulator runs the ARM code under QEMU's TCG, on a PC,
at a different speed.

## Real scope

Nothing measured yet. Planned:

* boot time to the first trace;
* phoenix's free RAM and CPU load at idle and with the network on;
* web screen frames per second over WiFi;
* SCPI queries per second, network vs. USB;
* the time each native menu command takes.

## Emulator (suniv, QEMU)

| What | Result | How |
|---|---|---|
| `dsomod native network 1` | 0.70 s | `time` in the guest console, network already set up (2026-12-07) |
| Web screen frame, compressed | 8 to 17 KB per frame | sizes of `/api/screen` answers while traces were moving (2026-12-06) |
| Logic analyzer, real Saleae Logic clone passed through (`HOSTUSB`) | 200 kHz completed; 500 kHz, 1 MHz, 2 MHz stopped (FIFO) | `dsomod la capture -n 1M` in the guest (2026-12-08). QEMU's usb-host path, not the scope |
| Logic analyzer, highest rate the guest kept up with | 500 kHz in 2 of 2 runs; 1 MHz in 1 of 3; 2 MHz never | `FX2LA=realtime`, `dsomod la capture -n 1M`, analyzer alone on the port (2026-12-08). Says nothing about the real scope's USB host |

## How to add a result

* Say what was measured, on what (scope model, or emulator and host), the dsomod version,
  the date and the exact command.
* Keep real-scope and emulator results in separate tables.
* Give the raw numbers, not just a verdict.
