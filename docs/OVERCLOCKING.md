# Overclocking: safe limits

[← Back to the README](../README.md) · [Warnings](../README.md#-warnings-and-risks-read-this-first) · unofficial, AI-generated firmware

> [!WARNING]
> The limits below come from community reports on the EEVblog forum (DavidAlfa and other
> owners). They are not guarantees: every chip is different.
>
> | | Stock | Safe limit | Risky |
> |---|---|---|---|
> | **CPU** | 408 MHz | **648 MHz** | 672–720 MHz: often freezes |
> | **RAM** (DDR PLL) | 312 MHz | **stock**; at most 336 MHz | 360 MHz and up: crashes, mostly from a cold start |
>
> The RAM clock is half the DDR PLL value: 156 MHz stock, 168 MHz at 336.

- **The gain is small.** Sampling runs in the FPGA, so overclocking only makes the menus
  and the screen respond faster.
- **RAM errors are the dangerous ones.** A CPU that is too fast usually just freezes.
  RAM errors can corrupt data silently, and the scope may write that data to flash.
- **Go up one step at a time.** Use the scope for a while at each step, because a freeze
  can come minutes later. Test RAM changes from a cold start, for example in the morning.
- **Profiles.** **Profile** in the menu sets both clocks at once. None of them changes the
  RAM clock: a RAM step stays your own choice.

  | Profile | CPU | RAM (DDR PLL) | Why |
  |---|---|---|---|
  | stock | 408 MHz | 312 MHz | Hantek's clocks |
  | mild | 552 MHz | 312 MHz | 4 steps (96 MHz) under the safe limit |
  | strong | 648 MHz | 312 MHz | the safe limit from the table above |

  Any other setting shows as `custom`.
- **Use the menu's options to test:**
  - **Apply now** applies the setting until the next power-off.
  - **Stability test (60 s)** checks the clocks that run now: integer work with known
    answers, and RAM patterns written and read back. An error puts the stock clocks back
    at once. A pass only means no error was seen in that minute, not that the clock is
    stable.
  - **Save + enable at boot** applies it 30 s after every start.
- **Trial starts.** After **Save + enable at boot**, the next 3 starts are trials. In each,
  the overclock waits until the [boot counter](RECOVERY.md#the-boot-counter) has
  confirmed the start (phoenix up and stable), then runs the stability test in the
  background. It turns overclocking off if:
  - the test finds an error (the stock clocks come back at once);
  - the start ends within 10 minutes, by a crash or a power-off.

  So keep the scope on for at least 10 minutes in each of the 3 trial starts. After them,
  the setting is confirmed and only the first 2 minutes of a start are watched.
- **Menu warnings:** CPU steps above 648 MHz are shown in yellow, and RAM steps above
  336 MHz show a warning. When the failsafe turned overclocking off, the Overclock page
  says why.
- **The failsafe cannot catch everything.** Once a setting is confirmed, a crash within
  120 s of applying it still turns overclocking off at the next start; a later freeze
  is not caught.
- **To skip overclock at boot**, put an empty `DISABLE_OC` file on a USB stick.
- **From the command line:** `dsomod oc status`, `dsomod oc profile [NAME [boot]]`,
  `dsomod oc test [SECONDS]`, `dsomod oc stock`. The timings (`BOOT_DELAY`,
  `STABLE_SECS`, `TRIAL_SECS`, `TEST_SECS`, `CONFIRM_WAIT`) are in
  `/etc/dsomod/oc.conf`.
- **Tested in the emulator only.** The emulator models the clock registers (not a faster
  CPU), so the profiles, the trial starts, the failsafe (a start cut short, a failed test)
  and the menu were checked there. Whether a profile runs on your scope is not known until
  you try it.
