# Security

What protects a scope running dsomod, and what does not. All of this concerns the
network services of 70-network (web page, SSH, SCPI over TCP). Without the network
kernel and network settings, none of them runs.

**Treat the scope as a device for a trusted network.** The web page is plain HTTP, and
SCPI over TCP has no password, as on most LAN instruments.

## Logins

| Login | How | Default |
|---|---|---|
| Web page | HTTP Basic, user `admin`, the password in `/etc/dsomod/web_password` | `admin`, which only reaches the "set a new password" form (below) |
| SSH `admin` (uid 0) | the web page's password; keys in `/root/.ssh/authorized_keys` | no password login until a new password is set; keys work |
| SSH `root` | keys in `/root/.ssh/authorized_keys` only (root has an empty password, which dropbear never accepts) | key only |
| Serial / USB console | root without a password, as on the stock firmware | unchanged |
| SCPI over TCP (port 5025) | none | on when the web page is on; `SCPI_PORT=0` turns it off |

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

## The spec's list, item by item

| Item | State |
|---|---|
| First-boot password setup | **done**: the web page asks for one while the default is in use (emulator-tested) |
| No default `admin`/`admin` | **done**: the default reaches only the password form; SSH takes no password for `admin` until it is changed |
| Root SSH off by default | **done** (since 0.1.0): `root` logs in by key only |
| Public key authentication | **done**: `authorized_keys` next to `dsomod_wifi.txt` on the stick → `/root/.ssh/authorized_keys`; works for `root` and `admin` (same home folder; emulator-tested). `SSH_PASSWORD=0` allows keys only. |
| Service enable/disable | **done**: `SSH=0/1`, `WEB=0/1`, `SCPI_PORT=0`, `SSH_PASSWORD=0` in `dsomod_wifi.txt`; Utility → Network Off/On |
| SCPI access control | **partly**: on or off (`SCPI_PORT=0`) only. No password, no address list. Factory commands (`PRIVate:...`, generator `DDS:CAL:...`) are refused over the network and from the web page. |
| Firewall | **not possible yet**: the network kernel has no netfilter (`CONFIG_NETFILTER` is not set). It would need a new kernel package. |
| Web authentication | **done**: HTTP Basic |
| Session management | **none**: Basic auth has no sessions; the browser keeps the password until it is closed. After a password change the page reloads and the browser asks again. |
| CSRF protection | **done for POST**: every POST needs the header `X-DSO: 1`, which a page on another site cannot send without a CORS preflight that the server never allows. Some GETs have side effects: `/api/meas` turns measurements on in phoenix, and `/api/wave` pauses the acquisition for a moment. Writing an Arb slot is a POST. |
| Brute-force protection | **done**: after 5 wrong passwords an address waits 30 s; the same wrong password sent again (an old browser tab) is not counted twice |
| Config file permissions | **done**: `web_password`, `network.conf` (WiFi key as a WPA hash) and `/etc/shadow` are mode 600 |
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
