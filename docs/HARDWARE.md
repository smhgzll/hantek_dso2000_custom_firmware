# What is inside the scope

[← Back to the README](../README.md) · [Warnings](../README.md#-warnings-and-risks-read-this-first) · unofficial, AI-generated firmware

Two of the large chips say little about themselves: one has its marking ground off, the other
carries a name that leads nowhere, `LEMONTREE 2090`. This is what we worked out from
Hantek's own files, from a published teardown and owners' board photos, from a
[schematic](https://github.com/pecostm32/Hantek_DSO2000) that another owner traced, and from the FPGA's
bitstream, decoded with [Project Apicula](https://github.com/YosysHQ/apicula).

| Part | What it is | How sure |
|---|---|---|
| **Processor** | Allwinner F1C200s: one ARM926 core at 408 MHz, 64 MB of RAM in the package, no graphics unit. It runs Linux and Hantek's application and drives the screen | certain |
| **`LEMONTREE 2090`** | the FPGA: a Gowin GW2AR-18 with 64 Mbit of memory in the package. It takes the samples and does the trigger and the generator | the family is certain (the chip ID in the bitstream); the exact type is very likely |
| **The chip without a marking** | the ADC: most likely a Mxtronics MXT2002, a copy of TI's ADC08D500 with two 8-bit converters of 500 MSa/s | likely: pins, supply and outputs fit, the FPGA programs it like an ADC08D500, and no TI part fits all of that. Nobody has read the marking |
| **Generator** (D models) | a DAC902E, 12 bits, 165 MSa/s, fed by the FPGA | from a teardown; the bitstream agrees |
| **Flash** | 128 MB SPI NAND: W25N01GV, on newer scopes GD5F1GQ5 | certain |

What follows from it:

- **1 GSa/s with one channel** comes from both converters taking turns on the same input. The
  FPGA asks the ADC for it whenever only one channel is on. Whether the two match
  well is not measured yet; [`dsomod_rate.py`](../workspace/tools/dsomod_rate.py) tells it from a saved record.
- **The gain calibration is a setting of the ADC**, its full-scale range, and not a
  calculation in software.
- **There is no secret custom chip** as far as we can see: the FPGA loads its design from a file on the
  flash at every start. dsomod never changes that design. It is not in this repository, only in
  Hantek's official update, which the main package carries unchanged.
- **Overclocking does not make the scope sample faster**, because the FPGA does the sampling.

We have not measured the FPGA or the ADC on a real board. The pages below say where each fact
comes from.

| Document | What is in it |
|---|---|
| [FPGA_INTERFACE.md](FPGA_INTERFACE.md) | [which chip is which](FPGA_INTERFACE.md#which-chip-is-which-inferred), with all the evidence; every register the software uses; the bitstream; what the FPGA writes into the ADC |
| [STOCK_ISSUES.md](STOCK_ISSUES.md#hardware-notes) | notes on the board, and the list of reported problems |
| [ACQUISITION.md](ACQUISITION.md) | memory depth, sample rate, the dead time between captures |
| [TRIGGER.md](TRIGGER.md) | how the trigger works, and what the hardware cannot do |
| [CALIBRATION.md](CALIBRATION.md), [GENCAL.md](GENCAL.md) | where the calibration of the channels and of the generator is kept |
| [PHOENIX_HOOKS.md](PHOENIX_HOOKS.md) | Hantek's application from inside: every place dsomod hooks into |
| [RECOVERY.md](RECOVERY.md#how-the-scope-starts) | how the scope starts, and the layout of the flash |
| [upk-format.md](upk-format.md) | the format of Hantek's update files |
