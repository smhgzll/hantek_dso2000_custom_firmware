# The Terminal

A root shell in three places: on the scope's own screen with a USB keyboard, on the web
page, and, as before, over SSH. With two small programs made for it: `dsomod top` (what
runs on the scope) and `dsomod fetch` (the scope in one picture).

New in 0.11.0. Tested in the emulator; on a real scope so far only the web page's tab. [Below](#tests) is
what was tried.

A root shell can break the scope's software: there is no undo for `rm`. The ways back are in
[RECOVERY.md](RECOVERY.md).

## On the scope

Plug a USB keyboard into the front port and

* press **Ctrl+Alt+T** while the scope runs, or
* open the dsomod menu → **Terminal**.

phoenix stops while the Terminal is open and starts again when it closes, as with every
screen of dsomod's own. The scope does not measure meanwhile. To type commands while it
measures, use the web page or SSH.

| | |
|---|---|
| Size | 88 columns × 25 rows, JetBrains Mono, 256 colours |
| Close | `exit`, Ctrl+D, Ctrl+Alt+T, the Menu key on the panel, or with a mouse the **x** at the top right |
| Scroll back | V0 knob, mouse wheel, or Shift+Page Up / Page Down; 500 lines are kept |
| Keyboard layout | **Ctrl+Alt+K** goes to the next one: US, Turkish Q, German, French, UK |

The layout is kept in `/etc/dsomod/terminal.conf` (`KEYBOARD=us`, `tr`, `de`, `fr`, `uk`).
Before the first choice it follows `COUNTRY` in the WiFi settings (TR, DE, AT, FR, GB),
else US. Keys that wait for a second key on a PC (`^`, `´`, `~` on some layouts) type their
sign at once.

While the Terminal is open, the keyboard types letters and does not press panel keys
([USB_INPUT.md](USB_INPUT.md)). Without a keyboard the screen says so, and the Menu key
closes it.

`dsomod term` opens the same screen from SSH or the USB console.

## On the web page

The **Terminal** tab. The scope goes on measuring.

* The size follows the window. Copy: mark the text, Ctrl+C (without marked text Ctrl+C goes
  to the program). Paste: Ctrl+V.
* Buttons for keys a phone does not have (Ctrl+C, Esc, Tab, arrows), **Tasks** (runs
  `dsomod top`), **Save** (the text as a file) and **Close**.
* Two terminals at most, over all browsers. Leaving the page ends the shell and what runs in
  it. So does a browser that is gone for 2½ minutes.
* The browser keeps Ctrl+W, Ctrl+T and Ctrl+N for itself.

**Who gets it.** The login is the web page's, the same as for SSH as `admin`, which is root
too. So the tab follows SSH: it is there while `SSH=1` and password logins are allowed. With
`SSH=0` or `SSH_PASSWORD=0` (keys only) there is no terminal on the web page either.
`WEB_TERMINAL=0` in `dsomod_wifi.txt` takes it away in every case, `WEB_TERMINAL=1` puts it
there in every case. With the password still `admin`, the web page gives nobody a terminal:
it asks for a new password first. Over plain HTTP the password and everything you type can
be read by others in the network; SSH and [HTTPS](WEB_API.md#https) are encrypted
([SECURITY.md](SECURITY.md)).

## dsomod top

What runs on the scope, how much of the processor and memory it takes, and a way to end it.
On the scope's Terminal, the web page's (the Tasks button) and over SSH.

| Key | |
|---|---|
| arrows, Page Up / Down, Home, End | choose a process |
| `k` or Delete | end it. It asks first: `y` ends it, `9` ends it at once (SIGKILL), any other key does not |
| `c` `m` `t` `p` | order by processor, memory, time used, number |
| `a` | show the kernel's own threads too |
| `+` `-` | look less or more often (every 2 s at the start) |
| `h` | the keys; `q` or Ctrl+C: quit |

* `CPU%` is a part of the whole processor over the last interval. `RAM MB` is what the
  process has in memory; pages that several processes share count for each of them.
* The memory bar: green is in use, blue is the file cache, which the kernel gives back when
  a program needs it.
* `init` and the kernel's threads cannot be ended. phoenix can: the watchdog starts
  it again after about 10 s ([RECOVERY.md](RECOVERY.md#the-watchdogs)).
* `dsomod top -b` prints the list once as text, `-n 5 -d 10` five times every 10 s.

## dsomod fetch

`neofetch` needs bash, and the scope has only busybox's `sh`. `dsomod fetch` shows the same
kind of picture: dsomod's mark, then model, firmware, kernel, uptime, processor, memory, flash,
theme and whether the scope runs. It leaves out the serial number and every address, so the
picture can be shown to others.

## How it works

* [`vt.c`](../workspace/custom_fw/src/dsomod/vt.c): the terminal itself. Bytes go in, a grid
  of cells comes out. It knows what `xterm` programs on a scope need: colours (16, 256 and
  24-bit, shown as the nearest of 256), scroll regions, the alternate screen, line drawing,
  UTF-8, insert and delete, tabs. `TERM` is `xterm`. It does not know wide (East Asian)
  characters, right-to-left text or mouse reports.
* The scope's screen ([`term_ui.c`](../workspace/custom_fw/src/dsomod/term_ui.c)) and the web
  page use the same engine. For the page it runs on the scope
  ([`term_web.c`](../workspace/custom_fw/src/dsomod/term_web.c)), in a process of its own for
  each terminal, and sends only the rows that changed ([WEB_API.md](WEB_API.md#terminal-apiterm)).
  The page only draws them. 200,000 lines of output became 91 KB for the page.
* The shell runs on a pseudo terminal ([`pty.c`](../workspace/custom_fw/src/dsomod/pty.c)),
  as a login shell in `/root`.
* The keyboard: `dsomod usbkeys` holds all USB keyboards for the panel's keys. The Terminal
  writes its process number into `/tmp/dsomod-usbkeys/raw`; `usbkeys` lets the keyboards go,
  and takes them again when the file or the process is gone. So a Terminal that crashes does
  not leave the scope without its keys.
* Ctrl+Alt+T leaves a request for `dsomod watch`, which opens the screen as it opens the
  dsomod menu.
* Glyphs: [FONTS.md](FONTS.md#the-terminals-font).

## Tests

`make test-term` in `workspace/custom_fw` (on the PC, 200 checks):

* the engine, sequence by sequence; 300,000 random sequences (also with address and
  undefined-behaviour sanitizers, once, by hand);
* 60 screens of random output compared with what `tmux` shows for the same bytes;
* the keyboard layouts (compared once, by hand, with the PC's own: no difference in letters,
  Shift and AltGr);
* a real shell, and a web session with its answers;
* the whole Terminal screen with a made-up LCD, panel and keyboard;
* the keyboard hand-over of `usbkeys` with made-up devices;
* `dsomod top` with a made-up `/proc`.

The firmware's own ARM program ran in a container under `qemu-user` with Chrome in front of
it: typing, Turkish letters, paste, Ctrl+C, history, a phone's width, a third terminal
refused, no shell left after closing the page or stopping the web server.

In the suniv emulator (2026-12-13, phoenix 20250418, the network kernel, an emulated USB
keyboard): the Terminal opened with Ctrl+Alt+T and from the dsomod menu; `ls`, `less`, `vi`,
busybox's `top`, `dsomod top` and `dsomod fetch` in it; the Turkish layout; after `exit` phoenix came back
and the keyboard worked the panel again. The web tab beside the running scope, over HTTP and HTTPS
(a typed letter came back after 16 to 43 ms). With the web page closed the web server took
0.03 % of the emulated processor in a minute.

On a real DSO2D15 (2026-12-13, 0.11.0, over WiFi): the web page's Terminal tab, with `dsomod fetch`
and `dsomod top` in it.

**Not tried yet** on a real scope: the Terminal on its own screen, and real keyboards.
