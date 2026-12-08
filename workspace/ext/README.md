# dsomod external module

An ESP32 or RP2040 board as dsomod's external module (experimental feature `EXT`). The
user guide, the protocol and the test results are in
[docs/EXT_MODULE.md](../../docs/EXT_MODULE.md).

| Path | What |
|---|---|
| `protocol_v1.txt` | the protocol's test vectors: a command and a regular expression for its answer |
| `firmware/dsomod_ext/` | the reference firmware, an Arduino sketch for RP2040 (arduino-pico) and ESP32 (core 2.x, 3.x) |
| `firmware/dsomod_ext/ext_proto.*` | the protocol itself, plain C++ without Arduino calls |
| `firmware/test/` | the protocol tested on a PC with a fake board; stand-in Arduino headers to type-check the sketch |
| `sim/dsomod_ext_sim.py` | a simulated module (Python, standard library): on TCP, on a socket such as the emulator's serial adapter, or against the vectors |

The scope's side is
[`workspace/custom_fw/src/dsomod/ext.c`](../custom_fw/src/dsomod/ext.c).

Tests, in `workspace/custom_fw`: `make test-ext`.
