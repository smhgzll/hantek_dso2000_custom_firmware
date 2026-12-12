# MQTT client

dsomod can send the scope's measurements and state to an MQTT broker (Mosquitto, Home
Assistant, Node-RED and others). It is an MQTT 3.1.1 client of its own, inside the
`dsomod` program, with optional TLS. It is an experimental feature, off until turned on,
and it needs the network mod (70-network) and a network kernel.

Tested in the suniv emulator only, against Mosquitto 2.0.11 (see [Tested](#tested)).

## Turning it on

1. Turn the feature on: dsomod menu → Tools → Features → `MQTT client`, or
   `dsomod feature on MQTT`. phoenix shows the two menu items after its next start
   (`dsomod phoenix-restart`).
2. Give it a broker: put `dsomod_mqtt.txt` on a USB stick ([below](#settings)) and plug
   it in, or use `dsomod mqtt set BROKER 192.0.2.10` on a console.
3. Utility → System → **MQTT** → On.

The client runs while the scope has a network address. `dsomod-net` starts it, and
starts it again within 2 s if it stops. Utility → System → **MQTT Info** says how it is going in
one line: `MQTT: 192.0.2.10, 42 sent`, `MQTT on: waiting for the network`, or the last
error.

## Settings

`dsomod_mqtt.txt` on a USB stick holds `KEY=VALUE` lines. Lines starting with `#` are
comments. `dsomod-net` imports the file each time it changes. Every line is checked
first, and if any is wrong nothing changes; the message box says whether the import
worked. The settings are kept in `/etc/dsomod/mqtt.conf` (mode 0600, because it holds
the password). `dsomod mqtt set KEY VALUE` changes one setting with the same checks.
After a change the client starts again.

```
# dsomod_mqtt.txt
BROKER=192.0.2.10
PORT=1883
USER=scope
PASS=secret
EVERY=10
QOS=1
```

| Key | Default | Meaning |
|---|---|---|
| `ENABLED` | `0` | Utility → System → MQTT: the client runs while the network is up |
| `BROKER` | (none) | the broker's host name or IPv4 address |
| `PORT` | 1883, with TLS 8883 | the broker's port |
| `TLS` | `0` | `1`: TLS ([below](#tls)) |
| `CA` | `/etc/dsomod/mqtt-ca.pem` | with TLS: the CA certificate(s), PEM, that signed the broker's certificate |
| `CA_FILE` | | only in `dsomod_mqtt.txt`: a file next to it, copied to `/etc/dsomod/mqtt-ca.pem` |
| `TLS_NAME` | `BROKER` | with TLS: the name in the broker's certificate. Needed when `BROKER` is an address |
| `USER`, `PASS` | (none) | login, if the broker asks for one |
| `CLIENT_ID` | `dsomod-` and 8 random hex digits | made once and kept; 1–23 letters, digits, `-`, `_` |
| `TOPIC` | `dsomod/<host name>` | the prefix of every topic; no `+` or `#` |
| `EVERY` | `10` | seconds between measurement messages, 1–3600 |
| `QOS` | `0` | `0` or `1` |
| `KEEPALIVE` | `60` | seconds, 10–600 |
| `COMMANDS` | `0` | `1`: take [commands](#commands) from `TOPIC/cmd` |

Values may not contain `#` (it starts a comment in the settings file), or spaces at the
start or the end.

## Topics

| Topic | Retained | When | Payload |
|---|---|---|---|
| `TOPIC/status` | yes | on connecting; on a clean stop; from the broker if the connection is lost (the will) | `online` or `offline` |
| `TOPIC/meas` | no | every `EVERY` seconds, while phoenix has measurement values | the measurements on the scope's screen, as below |
| `TOPIC/state` | yes | after connecting, and when it changes (looked at every `EVERY` seconds, at least 5) | as below |
| `TOPIC/cmd` | | with `COMMANDS=1` only: what the scope listens to | a command |
| `TOPIC/cmd/result` | no | after each command | `ok run`, `refused: ...`, `error ...` |

`TOPIC/meas` holds the measurements ticked in Measure → Type, in their order, as the
logger writes them ([LOGGER.md](LOGGER.md)). The values come from the same frame. The
unit is the one `:MEASure:CHANnel<n>:ITEM?` answers in. `null` means no value. `time` is
the scope's clock in Unix seconds.

```json
{"time":1796840208,"meas":[{"ch":"CH1","name":"PKPk","unit":"V","value":0.72},
 {"ch":"CH1","name":"Freq","unit":"Hz","value":1000}]}
```

`TOPIC/state` comes from phoenix's SCPI answers (`:RUNning?`, `:TIMebase:SCALe?`,
`:TRIGger:SWEep?`, `:CHANnel<n>:DISPlay?`, `:SCALe?`, `:COUPling?`). Scales are in V/div
and s/div. If one answer does not come, nothing is sent that time.

```json
{"running":true,"timebase":5e-06,"sweep":"AUTO","ch1_on":true,"ch1_scale":0.2,
 "ch1_coupling":"DC","ch2_on":true,"ch2_scale":1,"ch2_coupling":"DC"}
```

## Commands

Off unless `COMMANDS=1`. Only these are taken, in any case, with spaces ignored:

| Command | What it does |
|---|---|
| `run` | `:RUNning ON` |
| `stop` | `:RUNning OFF` |
| `single` | presses Single on the front panel |
| `meas` | sends `TOPIC/meas` now |
| `state` | sends `TOPIC/state` now, even if it has not changed |

Anything else is refused with a message on `TOPIC/cmd/result`. A retained message on
`TOPIC/cmd`, which the broker hands over when the client subscribes, is ignored, so an
old `stop` does not stop the scope at every reconnect. Anyone who may publish to
`TOPIC/cmd` on the broker can run these commands: give the broker a login and access
rules before turning commands on.

## TLS

With `TLS=1` the connection is encrypted with BearSSL, the library dsomod's HTTPS uses.
The broker's certificate must chain to a certificate in the `CA` file, and its name must
match `TLS_NAME` (or `BROKER`). BearSSL does not check IP addresses in certificates, so
with an address as `BROKER`, set `TLS_NAME` to the certificate's DNS name. There is no
way to turn the checks off.

The certificate's dates are checked against the scope's clock. Without NTP the clock may
be wrong, and the connection then fails with "the certificate is not valid at the
scope's time": turn on NTP ([NETWORK.md](../workspace/custom_fw/docs/NETWORK.md#time-from-ntp-phase-3-050))
or set the clock.

Without TLS the password goes over the network in clear text, as MQTT sends it.

## How it behaves

* Clean session; the will is `offline` on `TOPIC/status`, retained, at the QoS in `QOS`.
* QoS 1: one message waits for its PUBACK at a time. Without PUBACK after 10 s it is sent
  again with DUP set; after 3 sends the connection is made again. A measurement due
  meanwhile is skipped. A message still without PUBACK when the connection ends is not
  sent again; the state is sent again after every reconnect. QoS 2 is not used.
* Keep-alive: a PINGREQ when nothing was sent for ¾ of `KEEPALIVE`. No PINGRESP within
  `KEEPALIVE` seconds: the connection is made again.
* After a failure it tries again after 2 s, then 4, 8 … up to 60 s apart.
* The state is in `/tmp/dsomod-mqtt/state`; `dsomod mqtt status` shows it and the
  settings, with the password hidden.
* Uninstalling the network mod removes `mqtt.conf` and `mqtt-ca.pem`.

## Commands on the console

```
dsomod mqtt info              one line (Utility → System → MQTT Info)
dsomod mqtt status            the client's state and the settings
dsomod mqtt switch 0|1        Utility → System → MQTT
dsomod mqtt set KEY VALUE     one setting
dsomod mqtt import FILE       a settings file, as from the stick
dsomod mqtt run               the client in the foreground (dsomod-net normally runs it)
```

## Tested

In the suniv emulator, with QEMU's USB network adapter, against Mosquitto 2.0.11 in a
container:

* anonymous, QoS 0: `status`, `meas` and `state` arrive with the values on the screen;
* login with QoS 1; a wrong password gives "refused: not authorised";
* commands `stop`, `run`, `single`, an unknown one (refused), ` Run ` (case and spaces);
  a retained `stop` is ignored after a reconnect;
* `kill -9` of the client: the broker sends the will `offline`, and `dsomod-net` starts
  the client again;
* the broker stopped and started: errors with growing waits, then connected again;
* TLS with an RSA certificate from an EC P-256 CA: works once the clock is right. Errors
  checked: the clock behind the certificate's dates, an address without `TLS_NAME`, a
  wrong `TLS_NAME`, a CA file from another CA, an unknown host name;
* import from a file with `CA_FILE`; settings refused: `#` in a value, a topic with `#`,
  `EVERY=0`;
* Utility → System → MQTT Off and On, MQTT Info's message; the feature flag off stops the client.

Not tested: a real scope, a broker on the network, Wi-Fi, long runs.
