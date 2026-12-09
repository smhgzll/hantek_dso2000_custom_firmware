# Boot splash

While the scope starts, dsomod shows its own picture: the dsomod mark (the pulse of the
status bar's logo on a small screen) and the word "dsomod" with the version, in the
colours of the display theme in use ([THEME_SPECIFICATION.md](THEME_SPECIFICATION.md)),
and "Starting the oscilloscope…" at the bottom. phoenix draws over it when its own screen
comes up. Everything in it is drawn by code (`splash.c`, the fonts of
[FONTS.md](FONTS.md)); it holds no Hantek picture and no other third-party mark.

Status: **tested in the emulator only** (suniv, [emulator.md](emulator.md)).

## How it works

| Step | What |
|---|---|
| `/etc/init.d/S05dsomod-splash.sh` | starts `dsomod splash boot` in the background near the start of rcS, seconds before `S31local.sh` starts phoenix; rcS does not wait for it |
| `dsomod splash boot` | reads `SPLASH` in `/etc/dsomod/dsomod.conf` and the theme, draws the picture into `/dev/fb0` once, and exits |
| phoenix | draws its own screen over it when it starts |

The program draws once and exits: nothing keeps running, nothing holds the framebuffer
and nothing reads keys (the keypad's driver is loaded by phoenix). It ends itself after
5 seconds at the most. It does nothing when phoenix already runs, and it leaves the
screen alone when phoenix came up while it drew, so the two never draw at the same time.
Without it, the kernel's logo stays on the screen until phoenix draws.

What the screen shows from power-on (the emulator's U-Boot step does the same as the
scope's U-Boot; [emu/suniv/README.md](../workspace/custom_fw/emu/suniv/README.md), "Boot
screens"):

| | What | From |
|---|---|---|
| 1 | U-Boot's boot logo | U-Boot: 800 × 480 raw from the flash's boot partition |
| 2 | stripes, briefly | the kernel starting in the memory U-Boot showed |
| 3 | Hantek's logo | the kernel (`sun4i-drm`, the logo built into the kernel image; [kernel.md](kernel.md), patch 0002) |
| 4 | the dsomod splash | `S05dsomod-splash.sh`, early in rcS |
| 5 | phoenix | `S31local.sh` |

The same picture is shown when the dsomod menu closes ("Restarting…" or "Starting the
oscilloscope…") until the reboot or phoenix takes the screen
([OWN_SCREENS.md](OWN_SCREENS.md)).

With the "no mods" boot level (`/tmp/dsomod-nomods`, made by `S04dsomod-boot.sh`) the
splash is not drawn. In safe mode (`/tmp/dsomod-safeboot`) the bottom line says
"SAFE MODE:" and the reason, and how to leave safe mode.

## Turning it off

```
dsomod splash off        # SPLASH=0 in /etc/dsomod/dsomod.conf
dsomod splash on         # SPLASH=1 (also when the key is missing)
dsomod splash            # on or off
dsomod splash show TEXT  # draw it now, with TEXT at the bottom (phoenix must be stopped)
```

`on` and `off` change only the `SPLASH=` line of `dsomod.conf`; the rest of the file
stays as it is.

## Boot time

Measured in the emulator (instance 4, the current network kernel), splash on and off
taking turns, three boots each, while other emulators ran on the same PC (host load
average 10 to 17 on 12 cores):

| | splash on | splash off |
|---|---|---|
| rcS from `S04` to `S30` (just before phoenix's `S31local.sh`) | 4.22 s (4.30, 4.28, 4.09) | 3.43 s (3.53, 3.80, 2.96) |
| kernel's first line to phoenix's `init_calibration_result` | 45.7 s (50.5, 46.9, 39.6) | 44.5 s (49.0, 46.9, 37.8) |
| `dsomod-splash: drawn in` | 989 – 1046 ms | – |

The splash runs beside rcS on the one CPU, so the scripts after it get about 0.8 s less
of it in the emulator. From the kernel to phoenix the difference (1.2 s) is smaller than
the spread between boots. With nothing else running, a first `dsomod splash show` after
the page cache was dropped took 0.6 to 0.8 s in all, of which 0.4 to 0.5 s drawing; the
same command again drew in 0.12 s: most of the cost is reading the program and its data
from the flash the first time. These are the emulator's timings, not the scope's.
`SPLASH=0` takes the cost away.

## Not done: a dsomod picture in U-Boot or in the kernel

Until rcS runs, U-Boot and the kernel own the screen and show Hantek's logo (steps 1 to 3
above). A dsomod picture there would mean:

- U-Boot: a new picture in the flash's boot partition (mtd0, the raw 800 × 480 image at
  0x200000, next to U-Boot itself). Writing that partition is the riskiest write on the
  scope: after a mistake there, only FEL mode might bring the scope back, and FEL
  probably does not work on newer scopes ([RECOVERY.md](RECOVERY.md)). The emulator
  cannot test changes to the boot partition.
- the kernel: another `logo.h` in the dsomod kernel (`kernel/boot_logo.py`), which only
  reaches the scope as a separate kernel package ([kernel.md](kernel.md)), and only for
  scopes that run that kernel.

dsomod's normal packages never write the boot loader or the kernel, so neither is done.
