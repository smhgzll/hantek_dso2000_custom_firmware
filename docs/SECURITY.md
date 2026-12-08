# Security

What protects a scope running dsomod, and what does not. All of this concerns the
network services of 70-network (web page, SSH, SCPI over TCP). Without the network
kernel and network settings, none of them runs.

**Treat the scope as a device for a trusted network.** The web page is plain HTTP, and
SCPI over TCP has no password unless you set one ([below](#scpi-over-tcp-password)),
as on most LAN instruments.

## Logins

| Login | How | Default |
|---|---|---|
| Web page | HTTP Basic, user `admin`, the password in `/etc/dsomod/web_password` | `admin`, which only reaches the "set a new password" form (below) |
| SSH `admin` (uid 0) | the web page's password; keys in `/root/.ssh/authorized_keys` | no password login until a new password is set; keys work |
| SSH `root` | keys in `/root/.ssh/authorized_keys` only (root has an empty password, which dropbear never accepts) | key only |
| Serial / USB console | root without a password, as on the stock firmware | unchanged |
| SCPI over TCP (port 5025) | optional password: `:SYSTem:PASSword "..."` first ([below](#scpi-over-tcp-password)) | no password; on when the web page is on; `SCPI_PORT=0` turns it off |

### First login: a new password

From 0.3.0, the default password `admin` is no longer a working login:

* **Web page.** With the default password, the page shows only a "Set a new password"
  form. The server answers only the page itself, `/api/status` and `POST /api/password`.
  Every other request gets `403`.
* **SSH.** With the default password, `admin`'s password hash is `*`, so no password logs
  in. Keys still do. `dsomod ssh-user` does this; dsomod-net runs it when SSH starts.
* **Other ways to set it:** `WEB_PASSWORD=` in `dsomod_wifi.txt` (removed from the stick
  after the import), or `dsomod password NEW` (or `dsomod password -` to read it from
  stdin) on the scope. The running web server reads the file again when it changes.
* **Rules:** 6 to 63 printable ASCII characters, not `admin`. The same rules apply to all
  three ways.
* **Forgotten:** the scope shows the password in dsomod menu → Network. Anyone with the
  scope in hand can read it there, and can also use the serial console.
* **Limit:** until a password is set, the first person on the network to open the page
  can choose it. Set it right after the first network setup, or put `WEB_PASSWORD=` in
  `dsomod_wifi.txt` from the start.

**Behaviour change:** a scope updated from 0.1.0/0.2.0 that still uses `admin`/`admin`
asks for a new password on the next visit to the web page. SSH logins with `admin`/`admin`
stop working until then.

## SCPI over TCP: password

SCPI over TCP (port 5025, `SCPI_PORT=`) can have a password. Without one it works as
before: anyone who can reach the port can control the scope, as on most LAN instruments.

| Setting | Password | Set with |
|---|---|---|
| Off (default) | none | `dsomod scpi-password off`; Utility → SCPI Password → Off |
| Web Login | the web page's password (user `admin`), whatever it is at the time | `dsomod scpi-password web`; Utility → SCPI Password → Web Login. Refused while the web page still has the default password |
| Own | a password of its own | `dsomod scpi-password set NEW` (or `set -` to read it from stdin); `dsomod scpi-password random` prints a new random one; Utility → SCPI Password → Own makes a new random one |

* **Stored as a hash.** An own password is kept only as a SHA-256 crypt hash (`$5$`, 5000
  rounds, random salt, as in `/etc/shadow`) in `/etc/dsomod/scpi_auth.conf` (mode 600).
  It cannot be shown again. The menu's Own choice therefore shows the new password once:
  for 60 s at the top of the wave area and in the message line. A phoenix menu has no
  text entry, so the menu can only make a random one (10 characters from
  `23456789abcdefghjkmnpqrstuvwxyz`, about 49 bits). With Web Login nothing new is
  stored: the check reads the web page's password file.
* **Rules** for `set`: 6 to 63 printable ASCII characters, not `admin`, as for the web
  page.
* `dsomod scpi-password` (no argument) says which setting is in use.

### Logging in

A new connection starts locked when a password is set. Send the password first:

```text
:SYSTem:PASSword "the-password"
:SYSTem:PASSword:CENable:STATe?        -> 1
```

| Command | Meaning |
|---|---|
| `:SYSTem:PASSword[:CENable] <password>` | unlocks this connection. The password is a SCPI string, `"..."` or `'...'` (a doubled quote stands for one quote), or the rest of the line without quotes. It must be the only command on its line |
| `:SYSTem:PASSword:CENable:STATe?` | `1` when this connection is unlocked or no password is set, else `0` |
| `:SYSTem:PASSword:CDISable [<password>]` | locks this connection again |
| `:SYSTem:ERRor[:NEXT]?`, `:SYSTem:ERRor:COUNt?`, `*CLS` | while locked: this connection's own errors (below) |

These names follow SCPI-1999's `SYSTem:PASSword` subsystem (also used by R&S
instruments). While a connection is locked, every other command is dropped and
`-203,"Command protected"` goes into the connection's error queue; a query gets no
answer, so the client times out, as SCPI has it for a refused query. Errors:

| Error | When |
|---|---|
| `-203,"Command protected;send :SYSTem:PASSword first"` | any other command while locked |
| `-224,"Illegal parameter value;wrong password"` | a wrong password; the answer comes after 1 s |
| `-203,"Command protected;locked out, try in N s"` | the address is locked out (below); the password is not checked |
| `-109,"Missing parameter;the password"` | no password after the command |
| `-102,"Syntax error;text after the password string"` | e.g. `:SYST:PASS "pw";*RST` |

* **Wrong passwords.** Each one costs 1 s on its connection. 5 wrong ones from one
  address within 10 min lock that address out for 30 s; each further lock-out doubles
  that, up to 16 min, until a right password resets it. 20 wrong ones from all addresses
  within a minute lock everyone out for 60 s. The counts are shared by all connections
  (`/tmp/dsomod-scpi-fails`, so a reboot clears them). The web server's log (dsomod-net's
  log) lists wrong passwords with the address.
* **A change of the setting locks open connections.** A connection that was opened
  without a password, or unlocked with the old one, is locked again at its next command
  after the setting changes.
* **The scope itself is not exempt.** Connections from 127.0.0.1 (a plugin, a script on
  the scope) need the password too. `dsomod scpi`, the web page's SCPI tab and `/api/scpi`
  do not go through port 5025 and are not affected: the web page has its own login.
* **No encryption.** The password crosses the network in clear, like everything else on
  port 5025. It keeps out people who do not know it; it does not protect against someone
  who can read the traffic. Use it on a trusted network, or through an SSH tunnel
  (`ssh -L 5025:127.0.0.1:5025 admin@SCOPE`).

From the Python SDK: `ScpiSocket(host, password=...)` sends the password and checks
`:SYSTem:PASSword:CENable:STATe?`. Test: `tests/platform/scpi_auth_test.py HOST PORT
PASSWORD [--lockout]`.

**Tested in the emulator only** (suniv, port 5025 forwarded to the host, with the
`web.c` hook that sends port 5025's lines through `scpi_net_filter()`): every row of the
tables above, the lock-out and its end after 30 s, and `dsomod scpi-password menu own`,
the command behind the menu's Own (new password on screen, about 1 s). The menu item
was shown with its state; pressing it could not be checked in that run, because the F
keys reached none of phoenix's menu items (phoenix's own items did not react either).

## The spec's list, item by item

| Item | State |
|---|---|
| First-boot password setup | **done**: the web page asks for one while the default is in use (emulator-tested) |
| No default `admin`/`admin` | **done**: the default reaches only the password form; SSH takes no password for `admin` until it is changed |
| Root SSH off by default | **done** (since 0.1.0): `root` logs in by key only |
| Public key authentication | **done**: `authorized_keys` next to `dsomod_wifi.txt` on the stick → `/root/.ssh/authorized_keys`; works for `root` and `admin` (same home folder; emulator-tested). `SSH_PASSWORD=0` allows keys only. |
| Service enable/disable | **done**: `SSH=0/1`, `WEB=0/1`, `SCPI_PORT=0`, `SSH_PASSWORD=0` in `dsomod_wifi.txt`; Utility → Network Off/On |
| SCPI access control | **done**: an optional password ([below](#scpi-over-tcp-password)), on or off (`SCPI_PORT=0`). Factory commands (`PRIVate:...`, generator `DDS:CAL:...`) are refused over the network and from the web page. |
| Firewall | **not possible yet**: the network kernel has no netfilter (`CONFIG_NETFILTER` is not set). It would need a new kernel package. |
| Web authentication | **done**: HTTP Basic |
| Session management | **none**: Basic auth has no sessions; the browser keeps the password until it is closed. After a password change the page reloads and the browser asks again. |
| CSRF protection | **done for POST**: every POST needs the header `X-DSO: 1`, which a page on another site cannot send without a CORS preflight that the server never allows. Some GETs have side effects: `/api/meas` turns measurements on in phoenix, and `/api/wave` pauses the acquisition for a moment. Writing an Arb slot is a POST. |
| Brute-force protection | **done**: web page: after 5 wrong passwords an address waits 30 s; the same wrong password sent again (an old browser tab) is not counted twice. SCPI: 1 s per wrong password, 5 wrong ones lock the address out for 30 s, doubling up to 16 min, and 20 from all addresses in a minute lock everyone out for 60 s |
| Config file permissions | **done**: `web_password`, `network.conf` (WiFi key as a WPA hash), `scpi_auth.conf` (the SCPI password as a hash) and `/etc/shadow` are mode 600 |
| Secret masking | **done for files and logs**: the WiFi password is stored only as a WPA hash, and `PASSWORD=` and `WEB_PASSWORD=` are blanked on the stick after the import. The web password is shown on the scope's own screen (dsomod menu → Network), on purpose. `/api/status` gives the serial number to logged-in users. |
| Firmware hash verification | **partly**: releases come with `SHA256SUMS`; check them on the PC. The scope does not check signatures (the UPK format has none). The kernel packages check the uImage header and CRC before flashing (`dsomod kernel check`). |
| Update compatibility checks | **partly**: `out/compatibility.json` lists the models and the phoenix version; the kernel packages refuse an image that is not a valid uImage for this scope. The main package does not check the model. |
| HTTPS | **not done**: see below |

## HTTPS

Not built in. The scope has a 408 MHz ARM926 without an FPU or crypto engine and 64 MB of
RAM. A TLS library would add a few hundred KB, and each new connection would need an
ECDHE handshake on that CPU. Neither cost has been measured. Instead:

* use the scope only on a trusted network, or in its own access point mode
  (`MODE=ap`, WPA2);
* or put a reverse proxy with HTTPS on a PC or router in front of it, and make the scope
  reachable only from that proxy.

An SSH tunnel (`ssh -L 8080:127.0.0.1:80 admin@SCOPE`) should also work, because
dropbear allows local port forwarding by default. It has not been tested.

## Reporting a problem

Open an issue in the repository. For something that should not be public yet, say so in
the issue title and leave out the details; we will ask for a private channel.
