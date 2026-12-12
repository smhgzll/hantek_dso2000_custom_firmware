# Plugins

A **plugin** adds to dsomod without rebuilding it. It is a folder with a manifest and any
of these parts:
* **menu items** in phoenix's own menus;
* **event handlers** (boot, USB stick in or out, a file saved, ...);
* **SCPI commands** of its own, `:PLUGin:NAME:...`;
* **measurements** shown in the wave area;
* **web page parts**: functions for the virtual channels, measurements, decoders and a
  card.

The parts on the scope are programs (shell scripts, or static ARM binaries), so a plugin
can be written without the toolchain. The web parts are a JavaScript file.

It is an [experimental feature](EXPERIMENTAL.md) (`PLUGINS`). While it is off, no plugin
runs and none of their items, cards or commands are shown.

Status: **tested in the suniv emulator only** ([Tests](#tests)), not on a real scope.

> **Trust.** A plugin's programs run in a [sandbox](#the-sandbox): a user id of their
> own, not root; no network and no USB stick unless the plugin asks for them; no access
> to the scope's settings, passwords, flash or hardware; limits on memory, time, files
> and processes. A plugin is installed and run only when it is [signed](#signatures)
> with a key that the scope trusts, unless you allow unsigned plugins. Its JavaScript
> still runs in the web page **with your login** and can call every API. Install only
> plugins whose source you have read or whose author you trust.

## Contents

* [Installing, turning on and off, removing](#installing-turning-on-and-off-removing)
* [The plugin folder](#the-plugin-folder)
* [Menu items](#menu-items)
* [Events](#events)
* [SCPI commands](#scpi-commands)
* [Measurements on the scope](#measurements-on-the-scope)
* [The web page](#the-web-page)
* [The sandbox](#the-sandbox)
* [Signatures](#signatures)
* [Limits](#limits)
* [Examples](#examples)
* [Tests](#tests)

## Installing, turning on and off, removing

First turn the feature on: dsomod menu → Tools → **Features** → Plugins, or
`dsomod feature on PLUGINS`, or the web page's Info → Features.

A plugin comes as a `.tar` file that holds its folder (`make plugins` in
`workspace/custom_fw` packs the [examples](#examples) this way). Install it in any of
these places:

| Where | Install | On / off | Remove |
|---|---|---|---|
| dsomod menu → Tools → **Plugins** | Install from USB: a `.tar` in the USB stick's top folder | select the plugin → Turn on / Turn off | select the plugin → Remove |
| web page → Info → **Plugins** | choose the `.tar`, Install (with "turn it on") | the checkbox | Remove |
| console | `dsomod plugin install FILE.tar [--enable]`, or a folder: `dsomod plugin install DIR` | `dsomod plugin enable NAME`, `disable NAME` | `dsomod plugin remove NAME` |

`dsomod plugin list` and `dsomod plugin info NAME` show the installed plugins, the parts
each one has, and its problem if it has one. The web API is in
[WEB_API.md](WEB_API.md#plugins-apiplugins).

* A plugin is installed **turned off**, unless you asked to turn it on.
* Installing a plugin that is already installed **replaces** it (an upgrade, or the same
  version again) and keeps it on or off. The old folder stays until the new one is in
  place.
* A plugin is refused when its manifest is wrong, when it needs a newer dsomod, or when a
  plugin that it needs is missing or too old. Nothing is changed then.
* A plugin cannot be turned off or removed while another plugin that is on (or, for
  removing, installed) needs it.
* Menu items change when phoenix starts again. Leaving the dsomod menu does that; on the
  web page, use Restart the scope app; at the console, `dsomod phoenix-restart`.
* A web page loads a plugin's JavaScript when it opens. One turned on later is loaded
  when you open the Info tab. One turned off stays in an open page until it is loaded
  again.

Plugins live in `/etc/dsomod/plugins/NAME/`; which of them are on is kept in
`/etc/dsomod/plugins.conf` (`PLUGIN_NAME=1`). Uninstalling dsomod removes both with
`/etc/dsomod`.

## The plugin folder

```text
hello/
  plugin.conf        the manifest (required)
  menu               menu items (menu.d format)
  event              run for events
  scpi               run for :PLUGin:HELLO:... commands
  measure            run for Measure > Plugin Meas
  www/web.js         loaded by the web page; other files in www/ are served too
  bin/...            anything else the plugin needs
```

A part is there when its file is there. `event`, `scpi` and `measure` must be executable.
In a `.tar`, the executable bit comes from the file's mode. A folder installed from a
FAT USB stick has no executable bits, so `event`, `scpi`, `measure` and the files in
`bin/` are made executable when they are installed.

### plugin.conf

`KEY=VALUE` lines, `#` comments:

| Key | | Meaning |
|---|---|---|
| `NAME` | required | 1 to 24 of `a-z 0-9 - _`, starting with a letter or digit; the same as the folder's name |
| `VERSION` | required | `MAJOR.MINOR.PATCH`, numbers only (`1.0.0`) |
| `TITLE` | | the name shown in lists (default: `NAME`) |
| `DESCRIPTION` | | one line |
| `AUTHOR` | | |
| `DSOMOD` | | the oldest dsomod version it works with (`0.9.0`). A dsomod built as `dev` takes any |
| `REQUIRES` | | other plugins it needs, comma separated: `pulse` or `pulse>=1.2.0` |
| `EVENTS` | | the events its `event` program wants, comma separated, or `*` for all |
| `NEEDS` | | what the [sandbox](#the-sandbox) should let through, comma separated: `network`, `usb` |

### How the programs run

`event`, `scpi`, `measure` and the menu items' commands run:
* in the plugin's [sandbox](#the-sandbox), as its own user, in its folder (read-only),
  with stdin from `/dev/null`;
* with `PATH=/usr/bin:/bin:/usr/sbin:/sbin`, `DSOMOD_PLUGIN` (the name),
  `DSOMOD_PLUGIN_DIR` (the folder), `DSOMOD_PLUGIN_DATA` (its data folder, the one place
  it can keep files) and `DSOMOD_VERSION` set;
* with a time limit: when it is over, the program is killed. Every process it started
  ends with it, also one it left in the background;
* with stderr (and for `event`, stdout too) in `/tmp/dsomod-plugin/NAME.log`, which is
  emptied when it grows over 64 KB.

The scope has busybox: `sh` is ash, not bash, and `awk`, `sed`, `grep` are busybox's. A
compiled program must be a static ARMv5TE binary (`arm-linux-gnueabi-gcc -static
-march=armv5te -mfloat-abi=soft`, as dsomod itself).

## Menu items

The `menu` file holds items in the [menu.d format](NATIVE_UI_INTEGRATION.md#adding-an-item):
buttons and choice items in phoenix's own menus. `%PLUGIN%` is replaced with the
plugin's folder, so `exec = %PLUGIN%/bin/hello` runs the plugin's own program.

```text
item
menu = utility_menu.xml
type = button
text = Hello
exec = %PLUGIN%/bin/hello
```

While the plugin is on, the file is copied to
`/etc/dsomod/menu.d/90-plugin-NAME.menu` with `feature = PLUGINS` added to every item,
so the items go when the feature is turned off. A `feature = NAME` line of the plugin's
own adds to that: the item then needs both.

A menu command runs on phoenix's UI thread: it must end within 3 s, print one short line
(the message phoenix shows) and must not use SCPI
([what the command must do](NATIVE_UI_INTEGRATION.md#what-the-command-must-do)).

* `exec` must be a program of the plugin (an absolute path after `%PLUGIN%` is
  replaced). The copy says `exec = /usr/bin/dsomod plugin exec NAME PROGRAM`, so it runs
  in the sandbox like the other parts, with 2.5 s.
* `state` (the file a choice item reads) must be a file in its data folder:
  `state = %DATA%/settings MODE`. phoenix reads it as root.

A line that breaks these rules becomes a comment in the copy, so the item does nothing.

## Events

When something happens, dsomod runs `event EVENT [ARG]` of every plugin that is on and
lists the event in `EVENTS`. It runs them one after another, in the background, each for
up to **10 s**.

| Event | When | ARG |
|---|---|---|
| `boot` | dsomod's services start at boot (phoenix is starting then too) | |
| `phoenix-start` | phoenix starts again later: `dsomod phoenix-restart`, leaving the dsomod menu, the web page's restart, the watchdog. Seen within about 2 s of its start; its screen and SCPI take some seconds more | |
| `network-up` | the web server starts listening: the network came up or was started again | |
| `usb-in` | a USB stick was mounted (also at boot, when the stick is mounted after dsomod's services start) | `/mnt/udisk` |
| `usb-out` | the USB stick went away | `/mnt/udisk` |
| `saved` | dsomod saved to the USB stick: Quick Save, or the segments of a segment capture | the file, or the folder of the segments |

`dsomod plugin event EVENT [ARG]` runs the handlers now, in the foreground, and says how
each one ended. A handler that runs over its time is killed, and the next one runs.

## SCPI commands

A command `:PLUGin:NAME:REST` (or `:PLUG:NAME:REST`; not case sensitive) runs the
plugin's `scpi` program with `REST` as its one argument, and its output is the answer.
It works wherever dsomod's SCPI goes: port 5025, the web page's SCPI tab and
`/api/scpi`, `dsomod scpi`, and `dsomod plugin scpi COMMAND`.

```text
:PLUGin:HELLO:GREET? Ann    ->  scpi "GREET? Ann"  ->  Hello, Ann
```

* The program gets the text after `NAME:` as it was sent; it decides what is a query and
  what the short forms are (the example's script shows one way).
* Its output, without the last line break, is the answer, up to 64 KB. A program that
  prints nothing gives no answer, like any SCPI command that is not a query.
* Time limit **10 s**: what it printed until then is the answer.
* `:PLUGin:NAME:...` for a plugin that is not installed, is off, or has no `scpi` program
  does not go to phoenix (it does not know `:PLUGin` either): a query is answered with
  `ERR no plugin NAME that is on with SCPI commands`, and other commands are dropped. While
  the feature is off, `:PLUGin` commands go to phoenix as before.
* A plugin's SCPI command does not go through phoenix, so it does not wait for phoenix's
  UI.

## Measurements on the scope

Measure → **Plugin Meas** (page 3) shows the measurements of every plugin that is on and
has a `measure` program, at the bottom left of the wave area, every 2 s.
`dsomod plugin measure 1` / `0` does the same from the console, and `dsomod plugin run`
prints them in the foreground.

Every 2 s, dsomod reads the record from phoenix and writes it as CSV, then runs each
`measure` program (up to **5 s** each) with:

| Variable | |
|---|---|
| `DSOMOD_CSV` | the file, `/tmp/dsomod-plugin/record.csv`: a header `t,CH1,CH2` (the channels that are on), then one line per sample: time in s, volts |
| `DSOMOD_FS` | the lines' sample rate |
| `DSOMOD_ROWS` | the number of lines; at most 20,000 (every k-th sample of a longer record) |
| `DSOMOD_CHANNELS` | the channels in the file, e.g. `CH1,CH2` |

The program prints lines of `name=value unit` pairs, separated by `;`, as the
[external module's](EXT_MODULE.md#protocol) `READ?` does:

```text
pulses=19
period=1 ms;freq=1 kHz
duty=25.0 %
```

Each pair becomes a line of the overlay (8 lines in all, with the title). A program that
fails or runs over its time shows `NAME: failed` or `NAME: timed out`.

The record is read as Quick Fetch reads it ([QUICK_FETCH.md](QUICK_FETCH.md)): while
phoenix hands it over, it pauses its acquisition for a moment, so Plugin Meas slows the
screen's update a little while it is on. Turning the feature off stops it.

## The web page

A plugin's `www/` folder is served at `/plugins/NAME/` (only while the plugin is on, files
up to 1 MB, names of `A-Z a-z 0-9 . _ -` that do not start with `.`). The page loads
`/plugins/NAME/web.js` once, and that script calls `dsomod.register()`:

```js
dsomod.register({
  processors: [{ name: "median", args: 2, fn(x, fs, n) { /* ... */ return y; } }],
  measures:   [{ name: "Duty", unit: "%", fn(x, fs) { return 25; } }],
  decoders:   [{ name: "Pulses", fn(x, fs) { return [{ a: 1000, b: 1250, text: "#1" }]; } }],
  card:       { title: "Hello", html: "<p>...</p>", init(el) { /* ... */ } },
});
```

| Part | Where | What `fn` gets and gives |
|---|---|---|
| `processors` | Analyzer → Virtual: a function in the expressions, e.g. `median(CH1, 5)` | `x` (a copy of the first argument, one value per sample), `fs`, then the other arguments as numbers. Gives one number, or one value per sample. `name`: `a-z 0-9 _`, not a name the page has already (`sin`, `avg`, `M1`...); `args`: 1 to 4 |
| `measures` | Analyzer → Plugins: a row, one column per channel | the samples in view (volts) and `fs`; gives a number (`NaN` or an error: `—`) |
| `decoders` | Analyzer → Plugins → Decoder: the marks under the waveform and a list | the whole record of the chosen channel and `fs`; gives `[{a, b, text}]`, sample numbers in `x` (at most 5000, text up to 40 characters) |
| `card` | Info: a card with the plugin's HTML | `init(el)` gets the card's body after the HTML is in it |

The page also gives:

| | |
|---|---|
| `dsomod.scpi(cmd)` | a promise of the answer text (`/api/scpi`), for the plugin's own `:PLUGin:` commands and any other |
| `dsomod.post(url, body)` | a POST to the scope's API with the login and the `X-DSO` header |
| `dsomod.toast(text)` | a message at the bottom of the page |
| `dsomod.record()` | the Analyzer's record in volts: `{fs, a, CH1, CH2}` (`a`: its first sample; a channel that is off is `null`), or `null` before a read or for the min/max overview |
| `dsomod.version` | |

Processors, measures and decoders need the record's samples, as the virtual channels do:
with only the min/max overview of a long record, zoom in. A part that is refused (a
taken name, no `fn`) is shown as a message; the others of the same call still work.

The script runs in the page with your login, like the page's own code: it can call every
API ([Trust](#plugins)).

## The sandbox

Every program of a plugin runs like this (`dsomod plugin sandbox` says what this kernel
allows):

| | |
|---|---|
| user | its own user id from 30001 up (kept in the plugin's `.dsomod`), never root; `no_new_privs`, so set-user-id programs (busybox) do not help |
| files | the root file system read-only; its own `/tmp` (4 MB), `/dev` (`null`, `zero`, `full`, `random`, `urandom`, the std streams) and `/proc` (its own processes only); `/etc/dsomod` holds only its folder (read-only) and its data folder `/etc/dsomod/plugin-data/NAME` (writable); `/sys`, `/run` and `/mnt` are empty |
| network | none: a network namespace of its own, where not even 127.0.0.1 answers; `NEEDS=network`: the scope's network, as a PC on the LAN has it |
| USB stick | none; `NEEDS=usb`: the stick, read-only |
| memory | 32 MB of address space per process |
| processes | 16; everything ends with the program |
| files | 1 MB per file; 1 MB in its data folder: a plugin that has more there is turned off |
| CPU | the part's time limit; `oom_score_adj` 1000, so it goes first when memory runs out |
| open files | 64 |

So a plugin cannot read the web or SSH passwords, `network.conf`, `/etc/shadow` or the
calibration; cannot write the flash, `/dev/mem`, the I2C bus or the frame buffer; cannot
use the scope's SCPI socket (it serves only root); and cannot leave a process running.
It can use CPU time within its limits, read the world-readable files of the root file
system, and with `NEEDS=network` reach the web page and port 5025 like any computer on
your network (with their passwords and `NET_ALLOW`).

## Signatures

A signed plugin has `plugin.sig` in its folder:

```text
key ed25519 <the public key, 64 hex digits>
sig <the signature, 128 hex digits>
```

The signature (Ed25519, [TweetNaCl](licenses/TweetNaCl.txt)) covers a list of every file
in the folder with its SHA-512 and whether dsomod makes it a program. A file added,
removed, renamed or changed after signing breaks it.

The scope trusts the public keys (`NAME.pub`: `ed25519 HEX`) in
`/etc/dsomod/plugin-keys` (added on the scope) and `/usr/share/dsomod/plugin-keys` (that
came with dsomod; dsomod has none yet). It checks the signature when a plugin is
installed and when it is turned on. A plugin changed on the scope after that (even by
root) cannot be turned on again until it matches.

On the PC (`make plugin-sign` in `workspace/custom_fw` builds `out/plugin-sign`):

```sh
out/plugin-sign keygen mykey             # mykey.key (secret, mode 600), mykey.pub
out/plugin-sign sign mykey.key ../plugins/hello
out/plugin-sign verify ../plugins/hello mykey.pub
make plugins PLUGIN_KEY=mykey.key        # out/plugins/*.tar, signed
```

On the scope, at the console or over SSH:

```sh
dsomod plugin key-add /mnt/udisk/mykey.pub     # trust a key
dsomod plugin keys                             # the trusted keys
dsomod plugin verify hello                     # a plugin against its signature
dsomod plugin key-remove mykey
```

Unsigned plugins, or plugins signed with a key that is not trusted, are refused unless
**Utility → System → Unsigned Plugins** is **Allowed** (or `dsomod plugin unsigned on`). They
then run in the same sandbox; `dsomod plugin list` marks them. The examples in
`workspace/plugins` are not signed: sign them with your key, or allow unsigned plugins.

## Limits

| | |
|---|---|
| plugins | 32 installed |
| a `.tar` | ustar, pax or GNU format; one top folder; regular files and folders only (no links, devices or absolute paths, no `..` or names starting with `.`); 256 files and 4 MB unpacked at most; uploaded from the web page up to 8 MB |
| menu items | 159 in all phoenix menus, dsomod's and the plugins' together (dsomod's own: 82, up to 93 with every optional feature on); 8 own menus, dsomod's three included |
| `event` | 10 s each, one after another |
| `scpi` | 10 s, 64 KB answer |
| `measure` | 5 s each, every 2 s; 20,000 lines of CSV; 8 lines on the screen |
| web files | 1 MB each |
| a program | the [sandbox](#the-sandbox)'s limits: 32 MB, 16 processes, 1 MB per file, `/tmp` 4 MB |
| data folder | 1 MB: more turns the plugin off |

## Examples

[`workspace/plugins`](../workspace/plugins) has two:

* **hello**: every part on the scope. Utility → **Hello** (page 4) shows how many events
  it has seen; its `event` program logs every event; `:PLUGin:HELLO:GREET? NAME`,
  `:PLUG:HELLO:EVENTS?` and `:PLUG:HELLO:LAST?` answer; its card on the web page asks them.
* **pulse**: the first channel's pulses. Its `measure` program (busybox awk) gives Vpp,
  the number of pulses, their width, period, frequency and duty in Plugin Meas. On the
  web page: the same as measures, a decoder that marks each pulse with its width, and
  `median(x, n)` for the virtual channels.

```sh
cd workspace/custom_fw
make plugins          # out/plugins/hello.tar, pulse.tar
make test-plugins     # their scripts and web.js on the PC (below)
```

## Tests

**On a PC** (`make test-plugins`, [`tests/plugin_test.py`](../workspace/custom_fw/tests/plugin_test.py)):
the manifests, `sh -n` on every script, `node --check` on every `web.js`; pulse's
`measure` with the PC's sh and awk on a 1 kHz, 25 % pulse train of 20,000 samples at
1 MSa/s (19 pulses, 250 µs, 1 kHz, 25.0 %; a flat line gives none); hello's SCPI answers;
each `web.js` run in node with a stand-in `dsomod.register()` on the same pulse train
(the same values; the decoder's 19 marks; `median(x, 3)` takes out a spike).
`make test-web` checks the page's side: what `register()` refuses, a processor in an
expression and its argument count, measures that fail, decoders' marks clamped and
sorted, cards.

**In the emulator** (suniv, dsomod 0.9.0, the examples as `.tar` files):

| Test | Result |
|---|---|
| install hello and pulse from `.tar`, `--enable` | installed and on; `event`, `scpi`, `measure`, `bin/hello` executable; menu file made with `feature = PLUGINS` |
| a plugin with `DSOMOD=0.9.0` on a 0.8.0 build | refused: "needs dsomod 0.9.0 or later" |
| bad `.tar` files: `..`, an absolute path, a symlink, a hard link, a device, two top folders, a hidden file, `NAME` not the folder's, no `plugin.conf`, a bad `VERSION`, 300 files, a damaged header | each refused with its reason; nothing left in the plugins folder, nothing written outside it |
| long names in pax and GNU format (a 154-character path) | installed; the file's content right |
| `REQUIRES=pulse>=2.0.0` with pulse 1.0.0; `REQUIRES=nothere` | refused ("needs pulse 2.0.0 or later (installed: 1.0.0)", "not installed") |
| `REQUIRES=pulse>=1.0.0, hello` | installed; then turning pulse off and removing hello refused; turning the needing plugin off, then pulse: done; turning it on again with pulse off: refused |
| Utility → Hello after `dsomod phoenix-restart` | on page 4; pressed: "Hello from a plugin. Events seen: 5 (last: ... phoenix-start)" |
| events | `boot` at boot, `phoenix-start` after a restart, `network-up` when the web server started, `usb-in` / `usb-out` when the emulator's stick was pulled and put back, `saved` with Quick Save's file |
| SCPI on port 5025, `dsomod scpi`, `dsomod plugin scpi` | `GREET? Net` → `Hello, Net`; `gree?` → `Hello, world`; an unknown plugin's query → `ERR no plugin ...` at once |
| a plugin whose `scpi`, `event` and `measure` hang (`sleep 30`, a busy loop, a background `sleep`) | killed after 10, 10 and 5 s with their process groups; SCPI answered with what it printed; Plugin Meas showed `slow: timed out` and went on |
| Measure → Plugin Meas | turned on from the menu: pulse's lines at the bottom left, above phoenix's own measurements, every 2 s |
| dsomod menu → Tools → Plugins | the list with On/Off; Install from USB with a `.tar` on the stick; turning off a plugin that another needs: refused with the reason |
| web page: Info → Plugins | the list, hello's card asking its SCPI commands, a 40 KB plugin uploaded in 4 parts, installed and turned on; its `web.js` loaded, its card reading a file of its `www/`; its processor named `sin` refused |
| web page: Analyzer → Plugins | pulse's measures for CH1 and CH2 (the same values as the scope's overlay: 9 pulses, 40 µs, 48.4 %, 12.07 kHz), the decoder's 9 marks under the waveform; `median(CH1, 5)` and `clip(CH1, 0, 0.5)` as virtual channels, `median(CH1)` refused (2 arguments) |
| web API | `..`, `%2e%2e`, hidden files and plugins that are off: 404; an upload at the wrong offset: 400; without the login: 401; with the feature off: 403 for every plugin request |
| feature off | no events, `:PLUGin` commands to phoenix, the API answers 403, a running Plugin Meas stops |

**Sandbox and signatures, in the emulator** (suniv, a probe plugin from
[`tests/platform/boxtest`](../workspace/custom_fw/tests/platform/boxtest), signed):

| Test | Result |
|---|---|
| the probe without `NEEDS` | user 30002; `/dev` only the safe nodes; `/sys`, `/run`, `/mnt` empty; `/etc/dsomod` only `plugins/boxtest` and `plugin-data`; `oom_score_adj` 1000; reading `/etc/shadow`, the web password, `network.conf`: refused; `/dev/mtd0`, `/dev/mem`, I2C, `fb0`, the EEPROM in `/sys`: not there; writing `/etc`, `/usr`, `/`, its own folder: refused; `/tmp` and its data folder: allowed; lowering its OOM score, signalling init: refused |
| limits | a 40 MB buffer refused, 8 MB allowed; a 2 MB file refused, 512 KB written; 12 of 24 background processes started (16 per user) |
| network | without `NEEDS`: only loopback, "Network is unreachable"; with `NEEDS=network`: the scope's interfaces, a connection refused by the port (so it got there) |
| SCPI socket | refused with and without `NEEDS=network` (root only) |
| a background job left by `event` | ended with it (its file was not written 4 s later) |
| 2 x 1000 KB in its data folder | the plugin was turned off |
| root changed a file of a signed plugin | `verify`: BAD; turning it on: refused; after the file was put back: good, on |
| `remove` | its folder and its data folder gone |
| a menu item | the copy runs `dsomod plugin exec hello .../bin/hello`; run as written: "Hello from a plugin. Events seen: ..." |
| Utility → System → Unsigned Plugins | in the System menu (phoenix's menu log); `0`/`1` refuse and allow, `plugins.conf` follows |

`tests/platform/plugsig_test.sh` (on the PC) signs the examples and catches a changed
byte, a file added, removed, renamed or made a program, a symlink, another key's
signature and damaged signature lines; OpenSSL verifies the signatures (Ed25519).

Not tested: a real scope; plugins with compiled programs; many plugins at once.
