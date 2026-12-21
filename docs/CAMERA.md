# Camera: a USB microscope on the scope's screen

**Utility → Apps → Camera** shows the live picture of a USB microscope camera on the scope's LCD, so you can look at a solder joint or read the print on a small part without a PC. You can stop the picture, make it 2 or 4 times as large, turn it, and save it.

Status (version 0.15.0):

* It works **in the emulator**, with a virtual camera that sends the recorded pictures of a real one ("DV15 USB", `4c4a:4755`, a cheap microscope camera): 15 pictures a second, all keys, saving, pulling out and plugging in, lost packets, a camera that sends nothing.
* The picture decoder was compared with a PC's on made-up pictures, damaged ones and the real camera's own ([how it was tested](#how-it-was-tested)).
* **On a real DSO2D15** (2026-12-21) with that same camera alone in the front port: **9 sharp pictures a second**, 11 when there is little to see in them, for 220 seconds: 1982 pictures shown, 7 broken ones left out, 6 of them while the best speed was being found. A picture was saved in the scope. The port's power was enough for this camera.
  Before the driver asked the camera for [fewer packets](#fewer-packets) it was 5 to 7.5 a second.
  Not tried there yet: the button on the cable, other cameras, a hub.
* **Brightness, Contrast and Color are computed in the scope**, so they work with every camera. That real camera, for example, offers the three settings but answers none of the driver's questions about them, neither at the scope nor at a PC.

## What you need

* **A camera that needs no driver of its own on a PC** (a "UVC" camera) and sends **Motion-JPEG**. Nearly all cheap USB microscopes and webcams do. On Linux `v4l2-ctl --list-formats` must show `MJPG`. A camera with only `YUYV` pictures says `This camera has no Motion-JPEG pictures`.
  WiFi microscopes and those that need a program of the maker's do not work.
* **dsomod's network kernel** (`dso3kb_dsomod_kernel_net.upk`, or the firewall kernel) and the dsomod package 0.15.0 or later: the driver's modules belong to that kernel. Hantek's own kernel has no camera driver, and the screen then says `No camera driver`.
* **The front USB port.** The camera takes the place of the WiFi adapter. Both at once do not work with the AR9271 adapter, not even on a hub: the scope's USB chip can listen in three places at a time, and each of the two needs more than one ([why](#room-for-the-packets)).
  A hub helps when the port does not give the camera enough power, or for a stick beside it. Take one **with its own power supply**: a microscope camera with its lamps takes up to 500 mA. A hub and a camera together have not been tried.

The scope uses 640 × 480 pictures, or the next larger ones the camera has. That is as much as its screen can show. A camera that can do 1920 × 1080 is not sharper here.

## Step by step

### The camera in the place of the WiFi adapter

1. If a WiFi adapter is in the front port: note that the web page, SSH and SCPI over the network stop when you take it out, and come back when it is in again.
2. Press **Utility**, then the button next to **Apps**, then the page button under the menu until **Camera** is there. Press the button next to it. The oscilloscope stops and the camera's screen opens: **No camera yet** (with the WiFi adapter in the port) or **Plug in the camera**.
3. Take the WiFi adapter out and plug the camera in. **Starting the camera…** appears, and after two or three seconds the picture.
4. Turn the camera's focus ring slowly until the picture is sharp, and its lamp wheel until it is bright enough. If it is still too dark, press **Brightness** and choose with **V0**.
5. When you are done, press **Close** or the **Menu** key. The oscilloscope comes back as you left it. Now the WiFi adapter can go back in; the network is there again after some seconds.

You can also plug the camera in first and then open the screen. The order does not matter, and pulling the camera out while the picture runs does no harm: the screen waits for it to come back.

### Saving pictures

Press **Save** on the screen, the scope's **Save** key, or the button on the camera's cable if it has one. The message at the bottom says where the picture went:

* **With a USB stick** (on a hub): `Saved on the USB stick: dsomod_cam_001.jpg`.
* **Without one:** `Saved in the scope: cam_001.jpg (1 of 40)`. The scope keeps up to 40 of them.

To get them out of the scope, one of these:

* **With a stick:** pull the camera out, plug the stick in, press the page button and then **To USB**. `3 pictures moved to the USB stick` tells you that they are there, and no longer in the scope.
* **With the web page:** put the WiFi adapter back, open the page and click **Camera**. They are listed at the right; a click saves one to your computer.

The file is exactly what the camera sent, 640 × 480, whatever the zoom is.

## The screen's keys

| Key | What it does |
|---|---|
| **F1** Picture | `Live` or `Frozen`: the picture stops, so that you can look at it in peace and zoom into it |
| **F2** Zoom | `1x`, `2x`, `4x` |
| **F3** Brightness | 0 to 100 %; at 50 % the picture is as the camera sent it. Press again for the next value, or turn **V0** |
| **F4** Save | saves the picture |
| **F5** Close | back to the oscilloscope |
| page button | the second page: **Contrast** and **Color** (50 %: as the camera sent it; Color 0 % is black and white), **Flicker** (`Off`, `50 Hz`, `60 Hz`: against stripes from lamps on the mains), **Turn** (`180°`: upside down, when the camera stands the other way round) and **To USB**. Flicker is a setting of the camera's; a camera that does not have it leaves the key empty |
| **Run/Stop**, **Single**, pressing **V0** | freeze and go on |
| **time base** or **V0** knob | zoom in and out |
| **horizontal** and **vertical position** knobs | move the part you see, when zoomed |
| pressing the time base knob | back to 1x |
| **Save/Recall** | saves the picture |
| **Menu** | closes the list that is open, else the screen |

With a [mouse](USB_INPUT.md) on a hub: the wheel zooms, dragging moves the picture, a double click goes back to 1x, and the keys can be clicked.

The bar at the top (pictures a second, zoom, `LIVE` or `FROZEN`) goes away after a few seconds, so that nothing covers the picture; any key brings it back. Turn, Brightness, Contrast, Color and Flicker are remembered.

Brightness, Contrast and Color change **what you see on the LCD**. A saved picture and the one on the web page stay exactly as the camera sent them, and a frozen picture can still be changed. They cannot bring back what the camera did not see: when it is too dark, more light helps more.

With a camera that the scope sees for the first time, the line at the bottom says `The best speed for this camera is being found…` for some seconds. The picture goes on meanwhile; it may stand still for a moment.

## The web page

The tab **Camera** opens and closes the screen on the scope, shows the camera's last picture about twice a second, and has Freeze, Save, Zoom and Turn. `.jpg` saves the picture you see to your computer. The live part needs the camera and a network adapter at the same time, which the scope's USB chip does not manage with the adapter that was tried (AR9271); in the emulator, too, only one of them is connected at a time.
So what the tab is good for today: opening the screen from the PC, and the list of the pictures saved in the scope once the adapter is back.

## If something does not work

| What you see | What it means and what to do |
|---|---|
| **Camera** is not in Apps | Look at the menu's other page. If it is not there either, the scope has an older version: the dsomod menu shows the version at the top right |
| `No camera driver` | The scope runs Hantek's kernel or an older dsomod. Install the dsomod package 0.15.0 and the network kernel package ([README](../README.md)) |
| `Plug in the camera`, but it is in | The scope does not see it at all. Pull it out and plug it in again; try it on a PC. If its lamps do not light, the port does not give it power |
| `No camera yet` with the name of something else | The front port has another device in it, for example the WiFi adapter |
| `The camera does not answer` | The scope noticed that something was plugged in, but got no reply. A bad plug or cable, or too little power: use a hub with its own power supply |
| `The port's power gave way: …` | The camera takes more current than the port gives. A hub with its own power supply helps |
| `It sends nothing yet. Another USB buffer is tried (2 of 4).` | dsomod tries another place in the USB controller for the camera's packets. That takes 3 seconds each |
| `The camera does not work`: `… it sends no picture, with any of the 4 USB buffers.` | None of them worked. Send the log ([below](#files-and-commands)); it says what the kernel saw |
| `This camera has no Motion-JPEG pictures.` | It sends only uncompressed pictures, too many bytes for this port. Another camera |
| `The driver does not know this camera.` | It has its own way of sending pictures and needs its maker's driver |
| The picture is blurred | The focus ring. A microscope is sharp only at one distance, often a few millimetres |
| Dark stripes that wander | **Flicker** on page 2: `50 Hz` in Europe, `60 Hz` in America |
| The picture stops for a moment, or jerks | Packets were lost; a picture with a hole is left out. Close other web pages of the scope |
| `Not saved: 40 pictures are in the scope. …` | Move them to a stick with **To USB**, or delete them over SSH |
| `Not saved: the scope's memory is nearly full` | Less than 4 MB are free in the scope's flash |

## Files and commands

| | |
|---|---|
| `/tmp/dsomod-cam.log` | what happened since the screen was opened: the device, the buffer, every 5 s the pictures a second, lost ones, the time for decoding, the processor |
| `/etc/dsomod/cam-last.log` | the same, kept in the flash when the camera is pulled out, when it fails and when the screen closes. No serial number in it |
| `/etc/dsomod/pictures/cam_NNN.jpg` | the pictures saved in the scope |
| `/etc/dsomod/cam.conf` | Turn, Brightness, Contrast, Color, Flicker; `CAMERA` and `PACE`: the last camera and how much less often it is asked for packets (0 to 3). Without these two lines the speed is found again |

Over [SSH](../README.md):

```sh
dsomod cam status            # what is at the port, and what the screen does
dsomod cam log               # the last log
dsomod cam do save           # as the key: freeze, live, save, zoom1, zoom2, zoom4, turn, close
dsomod cam off               # closes the screen
```

`dsomod native open-cam` opens it, as the menu does. The web page's endpoints are in [WEB_API.md](WEB_API.md#camera-apicam).

## How it works

phoenix, Hantek's program, does not run while the camera's screen is open, as with the [Logic Analyzer](LOGIC_ANALYZER.md): the processor is needed, and so is the memory.

1. The kernel's own driver **uvcvideo** (with videodev and videobuf2, all from the network kernel's source, 5.2.0) is loaded when the screen opens and taken out again when it closes. Nothing of it stays in memory, and the kernel on the flash is not changed.
2. [`cam.c`](../workspace/custom_fw/src/dsomod/cam.c) asks for Motion-JPEG pictures at 15 a second (some cameras send 30 all the same). It has two buffers: while one picture is drawn, the next one is fetched, and those in between are passed over.
3. [`mjpeg.c`](../workspace/custom_fw/src/dsomod/mjpeg.c) decodes them: a JPEG decoder of dsomod's own, integers only, straight into the LCD's 16 bit pixels. Zoomed, only the part that is seen is computed. A picture in which data is missing is found by its length and not shown. Brightness, contrast and color are in its tables, so they cost nothing per pixel.
4. The picture goes to the LCD by itself; the menu beside it is drawn only when it changes.

### Room for the packets

A USB 2.0 camera like this one sends its pictures only in **isochronous packets of 1024 bytes**. The scope's USB controller has three endpoints besides the one for control, and the kernel gives each of them a buffer of 512 bytes for each direction, so the driver finds no place for the camera and refuses it ("int hwep alloc failed").

The module [`dsomod_usbfifo`](../workspace/custom_fw/kernel/cam/dsomod_usbfifo.c) joins the send and the receive buffer of one endpoint that nobody uses into one receive buffer of 1024 bytes. If no picture comes, dsomod tries the next of four places: endpoint 3, endpoint 2, the place of endpoint 1's buffers, and behind all the others.
The registers get their old values back when the module is taken out, and at the latest when the scope is switched off. The other endpoints, for example those of a WiFi adapter on the same hub, are not touched.

Read on a real DSO2D15: Linux believes that this chip has **five** endpoints, but only 1, 2 and 3 exist. The size and address registers of 4 and 5 read 0 after the driver has written them. While the module is loaded, the kernel does not choose the two that are not there.
Endpoint 1 is kept for bulk transfers, so two are left, and an AR9271 WiFi adapter receives on both of them. A camera needs two as well: one for its pictures and one for its button.

### Fewer packets

The controller has no DMA for this, so the processor fetches each packet itself. The camera wants to be asked 8000 times a second, each time is an interrupt of about 70 µs, and nine of ten packets are empty: on the real scope that took more than half of the processor, and decoding a picture took twice as long as without it.

So the driver, a copy of the kernel's with [a small patch](../workspace/custom_fw/kernel/cam/uvcvideo-pace.patch), asks less often, in two ways:

* **While no buffer waits, it asks for nothing.** The next picture is fetched while the last one is being decoded; then the camera is left alone until the program has a buffer again. After such a rest the driver begins with the next picture's start, never in the middle of one. While the picture is frozen there are no packets at all.
* **It asks 2, 4 or 8 times less often than the camera says**, if the camera puts up with it. Between two questions the camera must keep what it has made, and how much it can keep is written nowhere. So a new camera is tried: 2.5 s as often as it says, then half as often, and so on until too many pictures break. The pace with the most whole pictures stays and is remembered; of those that are about as good, the one that asks most often, because it has room for pictures with more bytes.
  If more than a few pictures break later, because a sharper picture has more bytes, the scope goes one step back by itself.

## How it was tested

* **The decoder** (`make test-cam`): made-up pictures with full, half and quarter color resolution, grey, with restart marks, odd sizes and without Huffman tables, against the PC's decoder (Pillow, libjpeg); parts of a picture, zoomed, turned, with other brightness, contrast and color; 4000 damaged pictures without a crash;
  and a real camera's stream: 34 of 34 pictures of 640 × 480 and 30 of 30 of 1920 × 1080.
* **The reader** (`cam.c`) on a PC with the real camera ([`cam_host.c`](../workspace/custom_fw/tests/cam/cam_host.c)): 281 of 282 pictures whole; the one that was not is the first after plugging in, which the camera cuts off. It sends 30 pictures a second even when asked for 15.
* **The screen**: drawn in every theme on a PC and looked at.
* **The emulator** has a virtual camera (`UVCCAM=FILE`, [emulator README](../workspace/custom_fw/emu/suniv/README.md)) with the same USB descriptors as the real one, and its USB controller has the same three endpoints and cuts packets that are longer than the endpoint's buffer, as the real one would. Tried there: swapping the network adapter for the camera
  and back while the screen is open, every key, the camera's button, saving, one packet in 700 lost (the pictures with holes are left out), a camera that sends nothing (four buffers, then the message), and that phoenix and the network come back.
* **Fewer packets, in the emulator**: a camera that waits for the host gives the same 15 pictures a second at every pace, with 7350 to 915 interrupts a second, none broken. One that sends 60 pictures a second and can keep 8000 bytes: 4 times less often broke its pictures, so it ended at half as often, with 29 whole pictures a second (23 at the camera's own pace) and none broken in 275.
  The same with a wrong pace in `cam.conf`: corrected after 0.4 s. With the rests switched off, a similar camera gave 13 to 15 pictures a second in place of 19 to 22. The emulator's processor is faster than the scope's, so these numbers show that it works, not how fast the scope is.
* **A real DSO2D15** (2026-12-21), without a camera: the modules load into the network kernel that was on it and leave no trace when they are taken out, all four buffers are accepted by the chip (with the WiFi driver released for some seconds) and put back, the screen opens beside a plugged-in WiFi adapter and says so, phoenix comes back.
  `mjpeg.c` decoded 14 pictures of 640 × 480 a second there.
* **The same scope with the camera** (2026-12-21, by its owner, from the log), first before the driver asked for fewer packets: 16 to 22 pictures a second arrived, every third one was shown, 5 to 7.5 a second. A sharp picture has 40 to 53 KB and takes 140 to 165 ms to decode, 70 ms without the camera's interrupts: 8000 of them a second take more than half of the processor. No error of the driver's in 199 s; the first buffer was the right one.
  Then with fewer packets: 1900 interrupts a second, 103 ms for the same sharp pictures of 50 KB, 9 of them a second. Four paces were tried live (11.0, 11.9, 12.1 and 11.8 pictures a second, with a plain picture of 20 to 28 KB). The scope took the last one, 8 times less often, as it was about as good.
  When the picture became sharp 25 seconds later, the camera sent nothing for 1.5 s at that pace; the scope searched again and stayed at half as often, with one more broken picture in the last 170 s. That is why it now takes the most frequent of the paces that are about as good (this rule was tried in the emulator only).

## Licence

The driver modules are built from the Linux kernel's source (GPL-2.0) with [`build_cam.sh`](../workspace/custom_fw/kernel/build_cam.sh), uvcvideo with dsomod's patch; `dsomod_usbfifo` is dsomod's own, GPL-2.0 as well.
