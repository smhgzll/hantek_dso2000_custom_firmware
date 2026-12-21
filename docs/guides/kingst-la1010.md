# Kingst LA1010, step by step

[← Back to the README](../../README.md) · [Warnings](../../README.md#-warnings-and-risks-read-this-first) · unofficial, AI-generated firmware

This sets up the [Kingst LA1010](../LOGIC_ANALYZER.md#kingst-la1010-experimental), a USB logic analyzer, on the
scope's front USB port. Steps 1 to 3 are needed only once. The driver is **experimental**: these steps were gone
through in the emulator with Kingst's real download and a virtual analyzer. One owner of a real LA1010 has used the driver so far, with 0.12.6: a capture at 4 MHz
with a trigger, and I2C decoded.

**You need**

- a scope with **dsomod 0.12.4 or newer**. In 0.12.2 and 0.12.3 the menu item used below does nothing. The version
  is at the top right of the dsomod menu and of the Logic Analyzer screen;
- the LA1010 and its USB cable;
- a USB stick formatted as FAT32, with 100 MB free (256 MB if you make the backup of step 1 as well). If Windows
  offers only exFAT, take a stick of 32 GB or less;
- any computer with internet, to download one file. It can run Windows, macOS or Linux; nothing is installed on it.

The scope has one front USB port, so the stick and the analyzer take turns. Behind a USB hub both fit, and you can
skip the swapping.

## Step 1: install dsomod 0.12.4 or newer

If it is not on the scope yet: make a [backup](../../README.md#first-installation), copy `dso3kb_dsomod_0.15.0.upk` to the stick
and install it as described in [How to install a package](../../README.md#how-to-install-a-package). The network kernel is not
needed for the analyzer.

## Step 2: copy Kingst's program to the stick

The LA1010 forgets its firmware whenever it loses power, so the scope has to send it each time. That firmware
belongs to Kingst and cannot be part of dsomod, but it is inside Kingst's own program, KingstVIS, and the scope can
take it out of there.

1. Open [Kingst's download page](http://www.qdkingst.com/en/download) and click **for Linux**. Take the Linux one
   even if your computer runs Windows or macOS: the scope reads this one only.
2. You get one file of about 29 MB, for example `KingstVIS_v3.6.6.tar.gz`. **Do not open, unpack or install it.**
   (Safari on a Mac may turn it into `KingstVIS_v3.6.6.tar` by itself. That works too.)
3. Copy the file to the stick, not into a folder. Leave `KingstVIS` in its name.
4. Eject the stick on the computer.

## Step 3: let the scope take the files out

1. Switch the scope on and wait until it shows its normal screen. Plug the stick into the front USB port. A small
   stick symbol appears at the bottom right of the screen.
2. Press **Decode**. The Decode menu opens at the right edge of the screen. The type at the top (UART, LIN, CAN,
   SPI, IIC) does not matter.
3. Go to the menu's second page: the bottom of the menu then shows `2/2` or `2/3`. Press the button next to **Logic
   Analyzer**.
4. The scope's normal screen closes and the Logic Analyzer screen opens. It finds the file by itself. At the lower
   left you see:

   ```
   KingstVIS on the USB stick: unpacking KingstVIS, 35 %. Leave the stick in
   ```

5. Wait for this line in green. It took half a minute in the emulator; the time on a real scope is not known.

   ```
   The LA1010's files are taken out of KingstVIS. Now plug in the Kingst analyzer
   ```

The files are now stored in the scope. They stay there when you switch it off and when you update dsomod; only
uninstalling dsomod removes them. You can delete the KingstVIS file from the stick.

They take about 0.6 MB of the scope's memory (with KingstVIS 3.6.6). The 29 MB download is not unpacked into the
scope: only the 6 MB program in it is written to the USB stick for a moment, and deleted again.

## Step 4: connect the analyzer

1. Leave the Logic Analyzer screen open. Take the stick out and plug the LA1010 into the same port. Within a few
   seconds the screen shows `Kingst LA (experimental)`. `no firmware yet` behind it is normal: the firmware is sent
   with the first capture.
2. Connect the analyzer's **GND** to the ground of your circuit first, then its inputs **0 to 7** to the signals.
   They are D0 to D7 on the scope; inputs 8 to 15 are not read. Look up in Kingst's manual which voltages the inputs
   take.

## Step 5: the first capture

1. Turn the **V0** knob to select a line on the left and the **horizontal position** knob to change it. For a first
   try:

   | Line | Set it to |
   |---|---|
   | Rate | `1 MHz` |
   | Buffer (Samples before 0.14.0) | `100k`, which is 100 ms at 1 MHz |
   | Trigger | `none` |
   | Decode | `off`, or the protocol on your wires. Below it you then choose the channels and, for UART, the baud rate |

2. Press **RUN/STOP**. The first capture takes a few seconds longer. Then the screen says `Captured` and draws D0 to
   D7, with the decoded bytes under their channel.
3. Look around: the **time base** knob zooms, the **trigger level** knob moves the view, and since 0.14.0 the keys **F1** to **F5** beside the screen do too
   ([a long capture, step by step](logic-analyzer-long-capture.md#a-long-capture-on-the-logic-analyzer-step-by-step)).
4. To keep the capture, leave it on the screen, put the stick back in, select **Save to USB** and press the V0 knob.
   The scope writes `dsomod_la_001.sr`, which [PulseView](https://sigrok.org/wiki/PulseView) opens on a PC.
5. **MENU** closes the screen, and the normal oscilloscope starts again.

No circuit at hand? Connect input 0 to the scope's probe compensation output and GND to the ground next to it: D0
should show a steady square wave. If it stays flat, its voltage may not cross the analyzer's threshold of 1.4 V.

From now on only steps 4 and 5 are needed. To see the lanes next to CH1 and CH2 on the normal screen, switch on
**Decode → D0-D7** instead of opening the Logic Analyzer screen.

## If something does not work

| What you see | What to do |
|---|---|
| Nothing happens when you press Logic Analyzer | The scope has dsomod 0.12.2 or 0.12.3. Update (step 1) |
| There is no Logic Analyzer in the Decode menu | dsomod is not installed, or you are on the menu's first page |
| The screen opens, but says nothing about KingstVIS | The stick or the file was not found: is `KingstVIS` in the file's name, is it outside of folders, is the stick FAT32? Take the stick out and plug it in again |
| `unpacking it needs … MB free on the stick` | Delete something from the stick, or use another one |
| `the download is damaged or not complete` | Download the file again |
| `there is no program KingstVIS in it`, `there are no analyzer files in it` | It is not the Linux version. Click **for Linux** on Kingst's page |
| `its list of files is not understood`, `its files are not where its list says`, `it has no files for the LA1010` | dsomod cannot read this version of KingstVIS. 3.6.6 is known to work. Please report which version you have |
| `Needs Kingst's own files, once` | The analyzer is plugged in, but step 3 has not been done |
| `No logic analyzer on the front USB port` | The scope does not see the LA1010. Try another cable, and a USB hub with its own power supply |
| `dsomod drives only the LA1010 so far` | It is another Kingst model, such as an LA1016 or LA2016. Those do not work |
| `the FPGA did not take its file`, or another error after RUN | Unplug the analyzer, plug it in again and press RUN. If it fails again, please report the text |
| `the analyzer stopped after … samples` or a signal that looks wrong | Set a lower Rate |

Please report how it went, also when everything works: only one owner has told so far. What to write down is in
[Trying it and reporting](../LOGIC_ANALYZER.md#trying-it-and-reporting). Everything else about the screen, the
trigger and the decoders is in [LOGIC_ANALYZER.md](../LOGIC_ANALYZER.md).
