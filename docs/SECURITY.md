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

The web page's **Terminal** tab ([TERMINAL.md](TERMINAL.md)) is a root shell behind the web page's
login, which is also SSH's login for `admin` (uid 0). It is there only while SSH takes that
password: `SSH=0` or `SSH_PASSWORD=0` takes it away as well, and so does `WEB_TERMINAL=0` alone.
With the default password there is no terminal. The difference to SSH is the line: the web
page over plain HTTP sends the password and what you type readable for others in the network. Use
[HTTPS](#https) or SSH where that matters.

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
| Off (default) | none | `dsomod scpi-password off`; Utility → System → SCPI Lock → Off |
| Web Login | the web page's password (user `admin`), whatever it is at the time | `dsomod scpi-password web`; Utility → System → SCPI Lock → Web Login. Refused while the web page still has the default password |
| Own | a password of its own | `dsomod scpi-password set NEW` (or `set -` to read it from stdin); `dsomod scpi-password random` prints a new random one; Utility → System → SCPI Lock → Own makes a new random one |

* **Stored as a hash.** An own password is kept only as a SHA-256 crypt hash (`$5$`, 5000
  rounds, random salt, as in `/etc/shadow`) in `/etc/dsomod/scpi_auth.conf` (mode 600).
  It cannot be shown again. The menu's Own choice therefore shows the new password once:
  for 60 s at the top of the wave area and in the message line. Choosing Off or Web
  Login, or setting another password, takes it off the screen at once (and out of the
  overlay file, `/tmp/dsomod-overlay`). A phoenix menu has no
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
* **The scope itself is not exempt.** Connections from 127.0.0.1 (a plugin with
  `NEEDS=network`, a script on the scope) need the password too. `dsomod scpi`, the web page's SCPI tab and `/api/scpi`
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

## Who may connect: NET_ALLOW

`NET_ALLOW=` in `dsomod_wifi.txt` limits the network services to some addresses:

```text
NET_ALLOW=192.168.1.0/24 10.0.0.5
```

* IPv4 addresses and `a.b.c.d/N` blocks, separated by spaces (commas also work). Up to 32
  entries and 500 characters. Host bits of a block are ignored (`192.168.1.9/24` is
  `192.168.1.0/24`).
* **Empty or missing: every address** may connect, as before.
* **The scope itself (127.0.0.0/8) is always allowed**, whatever the list says.
* The import (`dsomod-net import`, a stick with `dsomod_wifi.txt`) refuses a list with an
  entry that is not an address or a block, and keeps the old settings. A list in
  `network.conf` (edited by hand) in which no entry is valid allows only the scope itself:
  a typo never opens the services to everyone.
* `dsomod net-allow` shows the list in use; `dsomod net-allow ADDR...` says whether each
  address may connect. Code: `netacl.c` (`net_allow_ok()`, used by every service).
* **Locked out?** The serial / USB console and a new `dsomod_wifi.txt` on a USB stick
  still work: the import replaces the list (no `NET_ALLOW` line: everyone again).

**Web page and SCPI over TCP.** With `NET_ALLOW` set, dsomod's web server checks the
address of every new connection on its web port (80, `WEB_PORT=`) and on SCPI over TCP
(5025, `SCPI_PORT=`) right after accepting it. When the address is not on the list, it
closes the connection at once, without an answer: no login prompt, no 429 counter,
nothing read. The scope itself (127.0.0.1) is always allowed. So an SSH tunnel
(`ssh -L 8080:127.0.0.1:80 admin@SCOPE`) still reaches the page from an address that is
not listed, if SSH itself lets that address in. The list in use is shown on the web
page's Info tab (Allowed addresses) and in `/api/status` (`net_allow`). The list is read
again when `network.conf` changes.

**SSH.** The scope's SSH server is the stock dropbear 2017.75. It has no configuration
file (no `AllowUsers` or `Match` as in OpenSSH's `sshd_config`), and its
`authorized_keys` options do not include `from=`. So while `NET_ALLOW` is set,
dsomod-net does not start dropbear as a daemon. Instead `dsomod net-gate -p 22 --
dropbear -i ...` listens on port 22, checks each new connection's address, and starts
`dropbear -i` (dropbear's inetd mode) for that one connection only when it is allowed.
A refused connection is closed at once; the log (`/tmp/dsomod-net/log`) gets one line
every 10 s at most. The gate also allows at most 10 connections at once and 4 from one
address (dropbear's own limits on unauthenticated connections do not apply in inetd
mode). Without `NET_ALLOW`, dropbear runs as before. Turning the list on or off (a new
import) restarts SSH. A change of the list itself applies to the next connection.
Sessions that are already open stay open.

**It is not a firewall.** The network kernel has no netfilter, so the ports still answer a
TCP handshake from every address, and a refused client sees the connection closed. The
firewall kernel adds a packet filter that uses the same list ([below](#the-firewall)). Other
programs that listen on the network (mDNS on UDP 5353, DHCP) do not check the list, and
neither would a program of a plugin or a script that opens a port of its own.

**Tested in the emulator only** (USB ethernet to the host). Web port and port 5025: a
connection from an address that is not listed is closed without an answer. SSH: with a
list that leaves the host out, the connection is closed before the SSH banner and the
log names the address; with a list that has it, a key login works through the gate
(`dropbear -i`). A change of the list in `network.conf` applied to the next connection
without a restart. The import refuses a list with a bad entry (`10.1.1.1/40`, `any`).

### The firewall

`FIREWALL=1` in `dsomod_wifi.txt` puts a packet filter in front of the scope's services. It
needs the firewall kernel, `dso3kb_dsomod_kernel_fw.upk` ([kernel.md](kernel.md#the-firewall-kernel)):
netfilter's core is built into the kernel and cannot come as a module. With the network
kernel, `dsomod-net status` shows `FIREWALL=unavailable: ...` and nothing changes.

`dsomod-firewall` (70-network) makes the rules from `network.conf` and loads them with
`iptables-restore`, all at once, when `dsomod-net` starts and after each import. Incoming
IPv4 only (the kernels have no IPv6); outgoing traffic is not filtered:

1. loopback, and replies to the scope's own connections: let in; broken packets
   (connection tracking says INVALID): dropped;
2. ping: 5 a second; DHCP (UDP 67 and 68: the scope as a client, and its own server in
   access point mode or on the back USB port); mDNS (UDP 5353) with `MDNS=1`;
3. SSH (22) with `SSH=1`, the web page (`WEB_PORT`), SCPI (`SCPI_PORT`, unless 0) and HTTPS
   (`HTTPS_PORT`, with `HTTPS=1`): from `NET_ALLOW`'s addresses only when it is set, else
   from anyone;
4. SSH: at most 6 new connections a minute from one address;
5. everything else: dropped, and the kernel log gets `dsomod-fw drop: ...` at most 6
   times a minute.

`dsomod-firewall status` lists the rules with their counters. `FIREWALL=0`, the default,
removes them. The check inside the services (`NET_ALLOW`) stays too.

**Tested in the emulator only** (USB ethernet; the host's connections come through QEMU's
user network). `FIREWALL=1` without a list: the web page answered (401). With a list that
left the host out: the connection got no answer, and the drop rule's counter and the
kernel log showed the SYN. With the host added: the web page answered again. Nine SSH
connections in a row: the first six got dropbear's banner, the rest were dropped.
`FIREWALL=0` emptied the filter table.

## The spec's list, item by item

| Item | State |
|---|---|
| First-boot password setup | **done**: the web page asks for one while the default is in use (emulator-tested) |
| No default `admin`/`admin` | **done**: the default reaches only the password form; SSH takes no password for `admin` until it is changed |
| Root SSH off by default | **done** (since 0.1.0): `root` logs in by key only |
| Public key authentication | **done**: `authorized_keys` next to `dsomod_wifi.txt` on the stick → `/root/.ssh/authorized_keys`; works for `root` and `admin` (same home folder; emulator-tested). `SSH_PASSWORD=0` allows keys only. |
| Service enable/disable | **done**: `SSH=0/1`, `WEB=0/1`, `WEB_TERMINAL=0/1`, `SCPI_PORT=0`, `SSH_PASSWORD=0` in `dsomod_wifi.txt`; Utility → System → Network Off/On and Web Server Off/On |
| SCPI access control | **done**: an optional password ([below](#scpi-over-tcp-password)), on or off (`SCPI_PORT=0`). Factory commands (`PRIVate:...`, generator `DDS:CAL:...`) are refused over the network and from the web page. |
| Address list | **done**: `NET_ALLOW=` limits the web page, SCPI over TCP and SSH to the addresses and blocks listed ([below](#who-may-connect-net_allow)). A check inside the services, not a firewall |
| Firewall | **done, emulator only**: `FIREWALL=1` with the firewall kernel package (`dso3kb_dsomod_kernel_fw.upk`): only the services, DHCP, mDNS and ping get in, from `NET_ALLOW`'s addresses when set ([below](#the-firewall)). The network kernel has no netfilter |
| Web authentication | **done**: HTTP Basic |
| Session management | **none**: Basic auth has no sessions; the browser keeps the password until it is closed. After a password change the page reloads and the browser asks again. |
| CSRF protection | **done for POST**: every POST needs the header `X-DSO: 1`, which a page on another site cannot send without a CORS preflight that the server never allows. Some GETs have side effects: `/api/meas` turns measurements on in phoenix, and `/api/wave` pauses the acquisition for a moment. Writing an Arb slot is a POST. |
| Brute-force protection | **done**: web page: after 5 wrong passwords an address waits 30 s; the same wrong password sent again (an old browser tab) is not counted twice. SCPI: 1 s per wrong password, 5 wrong ones lock the address out for 30 s, doubling up to 16 min, and 20 from all addresses in a minute lock everyone out for 60 s |
| Config file permissions | **done**: `web_password`, `network.conf` (WiFi key as a WPA hash), `scpi_auth.conf` (the SCPI password as a hash) and `/etc/shadow` are mode 600 |
| Secret masking | **done for files and logs**: the WiFi password is stored only as a WPA hash, and `PASSWORD=` and `WEB_PASSWORD=` are blanked on the stick after the import. The web password is shown on the scope's own screen (dsomod menu → Network), on purpose. `/api/status` gives the serial number to logged-in users. |
| Firmware hash verification | **partly**: releases come with `SHA256SUMS`; check them on the PC. The scope does not check signatures (the UPK format has none). The kernel packages check the uImage header and CRC before flashing (`dsomod kernel check`). |
| Update compatibility checks | **partly**: `out/compatibility.json` lists the models and the phoenix version; the kernel packages refuse an image that is not a valid uImage for this scope. The main package does not check the model. |
| HTTPS | **done, off by default**: `HTTPS=1` in `dsomod_wifi.txt` ([below](#https)) |

## HTTPS

Off by default. With `HTTPS=1` in `dsomod_wifi.txt`, the web server serves the same page
and API over TLS 1.2 (BearSSL) on `HTTPS_PORT` (443). With `HTTPS_REDIRECT=1`, browsers
that come to `http://` are sent there before any password is asked for. How it works and
what it costs: [WEB_API.md](WEB_API.md#https). The settings:
[NETWORK.md](../workspace/custom_fw/docs/NETWORK.md#https-090).

* The scope makes its own key and self-signed certificate, so browsers warn. Before you
  accept it, compare the fingerprint with the one the scope gives:
  * the dsomod menu → Network shows the first 11 of its 32 bytes;
  * the network log (Show log) and `dsomod web --cert` (USB console or SSH) give all of it.

  Do not compare it with the Info tab of a page that came over that same connection.
* Your own certificate: `https.crt` and `https.key` next to `dsomod_wifi.txt`. The import
  checks that they belong together. It leaves the files on the stick, so take the key
  off afterwards.
* Still plain text: SCPI over TCP (port 5025), and port 80 unless `HTTPS_REDIRECT=1`.
  SSH is encrypted anyway.

Without HTTPS, or for SCPI:

* use the scope only on a trusted network, or in its own access point mode
  (`MODE=ap`, WPA2);
* or put a reverse proxy with HTTPS on a PC or router in front of it, and make the scope
  reachable only from that proxy.

An SSH tunnel (`ssh -L 8080:127.0.0.1:80 admin@SCOPE`) should also work, because
dropbear allows local port forwarding by default. It has not been tested.

## MQTT

The MQTT client (experimental, off by default, [MQTT.md](MQTT.md)) only connects out to
the broker in its settings; it opens no port on the scope. Its password is kept in
`/etc/dsomod/mqtt.conf`, readable by root only. Without `TLS=1` the password and the
data cross the network in clear text. With TLS, the broker's certificate and name are
always checked. Commands from the broker (run, stop, single) are off unless
`COMMANDS=1`; then anyone who may publish to the scope's `cmd` topic can use them, so the
broker needs a login and access rules.

## Reporting a problem

Open an issue in the repository. For something that should not be public yet, say so in
the issue title and leave out the details; we will ask for a private channel.
