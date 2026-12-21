# Camera, step by step

[← Back to the README](../../README.md) · [Warnings](../../README.md#-warnings-and-risks-read-this-first) · unofficial, AI-generated firmware

Since 0.15.0. Tested in the emulator and with one camera on a real DSO2D15, where it shows about 9 sharp pictures a second.

![A USB microscope over a small board; the scope above it shows the chip with its print](../../gallery/dso2d15-camera.jpeg)

**You need** a USB microscope or webcam that works on a PC without a driver of its own, and dsomod's **network kernel** (`dso3kb_dsomod_kernel_net.upk`). The camera takes the place of the WiFi adapter in the front port: the scope's USB chip does not manage both at once, not even on a USB hub.

## 1. Open it

1. Press **Utility**, then the button next to **Apps**. Press the page button under the menu until you see **Camera**, then press the button next to it.
2. The oscilloscope stops and the camera's screen opens. With the WiFi adapter still in the port it says **No camera yet**, else **Plug in the camera**.
3. Take the WiFi adapter out, if there is one, and plug the camera in. **Starting the camera…** appears, and after two or three seconds the picture.
4. The first time with a camera, the line at the bottom says `The best speed for this camera is being found…`. Leave it alone for about ten seconds: the scope tries how it gets the most pictures, and remembers it.
5. Turn the focus ring of the camera slowly until the picture is sharp. Its lamp wheel makes it brighter.

## 2. Look

| Key | What it does |
|---|---|
| **F1** Picture, or **Run/Stop** | stops the picture (`Frozen`) and lets it run again (`Live`) |
| **F2** Zoom, or the **time base** knob | 1x, 2x, 4x |
| **horizontal** and **vertical position** knobs | move the part you see, when it is zoomed |
| **F3** Brightness, then **V0** | brighter or darker; 50 % is the picture as the camera sent it |
| page button | page 2: Contrast, Color (0 % is black and white), Flicker (against stripes from lamps), Turn (upside down), To USB |

## 3. Save a picture

Brightness, Contrast and Color change only what you see on the scope. The file is the picture as the camera sent it.

1. Press **F4** (**Save**), the scope's **Save** key, or the button on the camera's cable. The line at the bottom says `Saved in the scope: cam_001.jpg (1 of 40)`, or `Saved on the USB stick: …` if there is one.
2. To get the pictures onto a stick: pull the camera out, plug the stick in, press the page button and then **To USB**. It says `3 pictures moved to the USB stick`.
3. Or put the WiFi adapter back, open the scope's web page, click **Camera**, and click the picture in the list at the right.

## 4. Close it

Press **F5** (**Close**) or **Menu**. The oscilloscope comes back. Put the WiFi adapter back in: after some seconds the web page is there again.

## If something does not work

| What you see | What it means and what to do |
|---|---|
| **Camera** is not in Apps | Look at the other page of the menu. If it is not there either, the scope has an older version: the dsomod menu shows the version at the top right |
| `No camera driver` | The scope runs Hantek's kernel: install `dso3kb_dsomod_kernel_net.upk` ([read this first](../../README.md#-warnings-and-risks-read-this-first)) |
| `Plug in the camera`, but it is in | The scope does not see it. Pull it out and plug it in again, and try it on a PC. No light in its lamps: no power |
| `The camera does not answer`, `The port's power gave way` | A bad contact, or it takes more power than the port has. Use a USB hub with its own power supply |
| `It sends nothing yet. Another USB buffer is tried (2 of 4).` | Wait: it tries four ways, 3 seconds each |
| `The camera does not work` | None of the four worked. The scope keeps a log: put the WiFi adapter back, and `dsomod cam log` over SSH shows it. Please send it with an [issue](https://github.com/smhgzll/hantek_dso2000_custom_firmware/issues) |
| `This camera has no Motion-JPEG pictures.` | It sends only uncompressed pictures. Another camera |
| The picture is too bright, too dark or grey | Set **Brightness**, **Contrast** and **Color** back to 50 %, then use the lamp wheel |
| The picture is blurred | The focus ring; a microscope is sharp at one distance only |
| Dark stripes wander over it | Page 2, **Flicker**: `50 Hz` in Europe, `60 Hz` in America |

Everything else, with how it works: [docs/CAMERA.md](../CAMERA.md).
