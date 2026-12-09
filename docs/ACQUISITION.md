# Acquisition: memory depth, captures and segments

This page describes how the scope captures: memory depth and sample rate, what happens
between two captures, and why the scope has no segmented memory, with numbers for the
dead time.

> [!IMPORTANT]
> Nothing on this page was measured on a real scope. Each fact is marked as one of these:
>
> - **(code)**: read from phoenix 20250418, Hantek's scope application.
> - **(emulator)**: measured in the dsomod emulator ([emulator.md](emulator.md)). Its FPGA is
>   a model written from the same code, so its timing is not the scope's.
> - **(inferred)**: a conclusion from the facts above.

How phoenix talks to the FPGA (registers, bulk reads, the SPI port) is described in
[FPGA_INTERFACE.md](FPGA_INTERFACE.md).

## Memory depth and sample rate

Acquire → memory depth offers 4K, 40K, 400K, 4M and 8M points (code). The FPGA has two
memories (code):

- **4K and 40K** go into a small ring in the FPGA that holds 40K samples of both channels.
- **400K and more** go into the 8 MiB deep memory: 4M points per channel with two channels,
  8M with one.

The highest sample rate depends on the memory and the number of channels on (code):

| Memory | One channel | Two channels |
|---|---|---|
| 4K, 40K | 1 GSa/s | 500 MSa/s |
| 400K and more | 250 MSa/s | 125 MSa/s |

phoenix fills the screen's 16 divisions with the record. So the rate is about
depth / (16 × time/div), up to the highest rate. When the rate reaches the highest rate, the
record is longer than the screen. Examples (emulator, matching phoenix's own display):

| Memory | Time base | Rate | Record |
|---|---|---|---|
| 40K, two channels | 200 µs/div | 12.5 MSa/s | 3.2 ms (the screen) |
| 400K, two channels | 200 µs/div | 125 MSa/s | 3.2 ms (the screen) |
| 4M, two channels | 200 µs/div | 125 MSa/s | 32 ms (ten screens) |
| 8M, one channel | 200 µs/div | 250 MSa/s | 32 ms (ten screens) |

phoenix draws the screen from 4000 points per channel. When the screen holds more than
4000 samples, the FPGA makes a min/max summary of them for it (code). A whole record is read only on request:
Quick Fetch, `:WAVeform:DATA:ALL?` and the dsomod features built on them
([QUICK_FETCH.md](QUICK_FETCH.md)).

## One capture after the other

phoenix's acquisition thread runs this loop (code):

1. **Arm.** A write to one FPGA register starts a capture. The FPGA first fills the part
   of the record before the trigger (phoenix shows `ARM`), then waits for the trigger
   (`READY`), then fills the part after it.
2. **Wait.** phoenix reads the FPGA's status register to see whether the capture is
   complete. In Auto with a record shorter than 0.1 s it polls without a pause. Otherwise
   (Normal, or longer records) it looks once per frame and, while nothing came, redraws
   the last record.
3. **Read.** It reads the screen's 4000 points per channel over SPI, plus the trigger
   position. When the screen holds no more than 4000 samples these are the samples
   themselves; above that they are the FPGA's summary. While running, phoenix never reads
   more than about 4000 samples per channel per capture.
4. **Process.** Interpolation, math, measurements, pass/fail and the decoder results for
   this capture.
5. **Queue.** It puts the result into a queue of two frames for the display. While the
   queue is full, it waits in steps of 30 ms.
6. Back to 1. A setting change made meanwhile waits 0.5 s more before the next arm.

The FPGA does not capture during steps 2 to 5: after a capture, it waits for the next arm.
It has one capture memory, no second capture in flight and no double buffering (code). So
the scope sees the signal only for the length of one record per loop. The rest is dead
time. The code has no fixed figure for it: it depends on how fast the display takes frames.

The only gap-free mode is **roll and scan** (the slow time bases, 100 ms/div and up): the
FPGA keeps writing its ring, and phoenix reads the new part each time (code).

## No segmented memory

Segmented memory (also called sequence or history mode on other scopes) keeps many short
records, one per trigger, with very little dead time between them, because the FPGA
re-arms itself into the next part of its memory. The 20250418 code was searched for it,
and nothing was found (code):

- **The FPGA keeps one record.** Every read of captured data names a memory address and a
  length, never a segment or frame number. The addresses come from the FPGA's "capture
  ended" and "triggered" registers, which describe one capture.
- **The FPGA re-arms only when phoenix asks.** The arm command is a single register
  write with no count. phoenix sends it once per loop, after the previous record was read
  and queued.
- **No register counts triggers or stamps their time.** The read registers that are not
  status are the trigger's sub-sample position, frequency and period counters, minimum
  and maximum values, the voltmeter's sums, and the end address of the serial decoder's
  event memory.
- **The only memory with many entries is the decoder's event memory.** Its entries point
  at samples inside the current record. They are not separate captures.
- **"Segment" in phoenix means something else.** The name is used for the time window of
  one displayed frame. The resource strings "Segment" and "50/40/30 Frames" exist, but no
  code or menu uses them.
- **phoenix's recorder logs measurements, not waveforms.** It stores one value per
  channel per frame, and never reads FPGA memory.

So segments are only possible in software: capture, read, capture again. dsomod's
**Acquire → Segments** does that ([EXPERIMENTAL.md](EXPERIMENTAL.md#segmented-memory)).

## Dead time

The time between two captures, from the smallest possible to what dsomod's Segments gets:

| Path | Dead time | Source |
|---|---|---|
| Refill before the trigger | half the record with the trigger in the middle: 2 µs at 4K and 1 GSa/s, 16 ms at 4M and 125 MSa/s | inferred: the FPGA fills the part before the trigger after every arm (step 1) |
| SPI transfer of the screen's points, both channels | at least 1.3 ms: 2 × 4016 bytes at 50 MHz | code (phoenix opens the SPI port at 50 MHz) |
| SPI transfer of a whole record, both channels | at least 13 ms at 40K, 128 ms at 400K, 1.3 s at 4M | the bytes at 50 MHz. Each 4000-byte piece is a transfer of its own and costs phoenix's GPIO calls too ([FPGA_INTERFACE.md](FPGA_INTERFACE.md#the-register-port)), so the real time is longer. phoenix reads whole records only from a stopped capture |
| phoenix's own loop | not known for a scope. The loop waits for the display (step 5), so most likely tens of ms (inferred) | In the emulator 11 captures a second at 4K were seen earlier; with the FPGA log on, at a host load of 13: 3.1 a second at 4K and 500 µs/div; at 200 µs/div 2.1 at 4K, 1.9 at 40K, 1.8 at 400K, 1.6 at 4M. These numbers show QEMU's speed, not the scope's |
| dsomod Segments | 0.7–2.0 s at 4K, 2.4–3.5 s at 40K | emulator ([EXPERIMENTAL.md](EXPERIMENTAL.md#segmented-memory)) |

dsomod's Segments is far slower than phoenix's own loop for three reasons:
- it presses Single for each record;
- it asks phoenix every 100 ms whether the capture has stopped;
- it reads the whole record through phoenix's record command, which pauses phoenix's
  acquisition while it runs.

### What could be faster (not done)

A hook inside phoenix's acquisition thread could copy each frame at step 4. The dead time
would then be phoenix's own loop instead of about a second. Two limits apply:

- With 4K memory that frame is the whole record. When the screen holds more than 4000
  samples it is the FPGA's min/max summary, not the record.
- The hook would sit at a fixed address in phoenix 20250418. Like dsomod's other hooks
  ([PHOENIX_HOOKS.md](PHOENIX_HOOKS.md)), it would have to check the code there first and
  stay off on any other phoenix.

A separate program cannot do the reads itself while phoenix runs. phoenix's lock on the
SPI port exists only inside phoenix, so the two programs' transfers would mix (code).

This is not implemented.

## Checks done (emulator)

- The memory depth and rate tables above: phoenix's record header and the record's own
  samples at every depth ([QUICK_FETCH.md](QUICK_FETCH.md#checks-done-emulator)).
- The dead time of dsomod's Segments: its own timestamps
  ([EXPERIMENTAL.md](EXPERIMENTAL.md#segmented-memory)).
- phoenix's loop rate: the arms counted in the emulator's FPGA log over 20 s, one arm per
  loop. At 200 µs/div the loop was about a quarter slower at 4M than at 4K in the
  emulator.
