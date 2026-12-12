# dsomod_web: the scope's web API from Python

`dsomod_web.py` is one file that uses only Python's standard library (Python 3.8 or
newer). It works with a Hantek DSO2000 that runs dsomod 0.8.0 or newer with the network
kernel. The API it uses is described in [docs/WEB_API.md](../../../docs/WEB_API.md).

Copy the file next to your script, or add this folder to `sys.path`.

## Log in

The user is `admin`. The password is the web page's password, which the scope's DSOMOD
menu shows under Network. The command line tool takes it from `--password`, from the
`DSOMOD_PASSWORD` environment variable, or from a prompt.

The scope locks out an address for 30 s after a few wrong passwords.

## HTTPS

When the scope has HTTPS on ([WEB_API.md](../../../docs/WEB_API.md#https)), give the host
as `https://...` and the SHA-256 fingerprint of the scope's certificate. Read the
fingerprint on the scope itself (`dsomod web --cert` on its console or over SSH), not over
the network you want to protect:

```python
s = Scope("https://192.168.1.50", password="...",
          fingerprint="56:F7:B1:BC:...:8D:6A")   # 64 hex digits, colons optional
```

The module then takes only the certificate with that fingerprint and raises `ScopeError`
for any other (a different scope, a new certificate, or someone in between). It does not
check the certificate's issuer or names: the fingerprint is the check. Without a
fingerprint, an `https://` host gets Python's normal checks: a certificate from a CA your
system trusts, or one in the file given as `cafile=`.

```text
dsomod_web.py https://192.168.1.50 fingerprint        # what the scope shows: compare it
dsomod_web.py https://192.168.1.50 --fingerprint 56:F7:... scpi ":TIMebase:SCALe?"
```

On the command line the fingerprint can also come from the `DSOMOD_FINGERPRINT`
environment variable. With HTTP redirected to HTTPS on the scope, an `http://` host gets
`ScopeError` 301 naming the `https://` address. The module does not follow redirects, so
a redirect cannot lead it to an address it did not check. That `http://` request has
already sent the password in clear, though: give `https://` from the start.
`ScpiSocket` (port 5025) stays plain text.

## From Python

```python
from dsomod_web import Scope

s = Scope("192.168.1.50", password="...")      # "host:port" when it is not port 80

w = s.wave()                    # the record in the scope's memory
print(w.n, w.fs, w.channels)    # samples per channel, Sa/s, [1, 2]
volts = w.volts(1)              # CH1 in volts
t = w.times()                   # seconds from the first sample
w.to_csv("rec.csv")

w = s.wave(a=1000, b=2000)                  # a window of the record
w = s.wave(pts=1000, max_points=1000)       # a 1000-point min/max overview if it is longer
s.wave_raw("rec.bin")           # phoenix's own record file (workspace/tools/dsomod_wave.py)

s.screenshot("screen.png")
print(s.scpi(":TIMebase:SCALe?"))
print(s.scpi_batch([":CHANnel1:SCALe?", ":CHANnel2:SCALe?"]))
print(s.measure(1, ["FREQuency", "VPP", "RMS"]))    # phoenix's own measurements
s.key("run")                    # a front panel key (KEYS); knobs: "tbase+", "multi-", ...
```

The arbitrary waveform generator is only on DSO2D models:

```python
import math
from dsomod_web import ARB_N

print(s.arb_status())                       # the ARB1..ARB4 slots and the built-in shapes
v = s.arb_read(2)                           # 4096 values, -1..1 (-Amp/2..+Amp/2)
v = s.arb_shape("gauss")                    # made by the scope, as Wave Gen > Arb Shape
v = s.arb_formula("sin(2*pi*x)^3")          # made by the scope, as "dsomod arb write -e"
s.arb_write(3, [math.sin(2 * math.pi * i / ARB_N) ** 3 for i in range(ARB_N)], name="sin^3")
```

`arb_write` takes any number of values from 2 upwards for one period and resamples them to
4096. Values outside -1..1 are cut. Writing sets the generator's Wave to that slot. The
generator's own Amp, Frequency and Offset settings apply to it.

The USB logic analyzer on the scope's front port ([LOGIC_ANALYZER.md](../../../docs/LOGIC_ANALYZER.md)):

```python
print(s.la_status())                        # analyzers, rates, the largest capture
c = s.la_capture(rate=4000000, n=2000000, trig="7f", pre=10, wait=10)   # D7 falling
print(c.n, c.rate, c.trig, c.device)        # trig: the trigger's sample (None without one)
level, edges = c.edges(2)                   # D2: its first level, the samples where it changes
c.save_sr("spi.sr")                         # for PulseView and sigrok-cli
c.save_bin("spi.bin")                       # one byte a sample, D0 = bit 0
```

`trig` takes the console's conditions: `r` rise, `f` fall, `e` either edge, `=0` / `=1`
level, several at once separated by commas. A trigger that does not come within `wait`
seconds raises `ScopeError` with status 504.

The scope's spectrum analyzer, when the experimental feature `SPECTRUM` is on
([SPECTRUM_SCPI.md](../../../docs/SPECTRUM_SCPI.md) lists the settings and actions):

```python
s.spectrum_set(MODE="ch1", CENTER=10e6, SPAN=2e6, UNIT="dBuV")   # MODE="off" turns it off
time.sleep(3)                               # a new range needs a new capture
t = s.spectrum_trace()                      # the traces on the scope's screen
f, level = t.peak()                         # the highest point of trace 1
t.to_csv("spectrum.csv")                    # frequency and every row that is on
s.spectrum_do("peak")                       # the active marker to the highest peak
print(s.spectrum_status()["last"]["MK1"])   # "frequency,level"
```

A trace has one point per pixel of the scope's graph, so `peak()` is exact to one point;
the marker is interpolated between the FFT's bins. Without a running analyzer
`spectrum_trace` raises `ScopeError` 404.

An error answer raises `ScopeError`. Its `status` attribute holds the HTTP status and its
`message` attribute holds the scope's text.

SCPI straight over TCP port 5025, as on LAN instruments, without HTTP and without the web
password:

```python
from dsomod_web import ScpiSocket

with ScpiSocket("192.168.1.50", password="...") as t:   # leave out password when none is set
    print(t.query(":TIMebase:SCALe?"))
    t.write(":CHANnel1:SCALe 1V")
```

`password` is the scope's SCPI password, when one is set
([SECURITY.md](../../../docs/SECURITY.md#scpi-over-tcp-password)). A wrong one raises
`ScopeError` with status 403 after about 1 s; five wrong ones lock the PC's address out for
30 s or longer.

`status()` returns dsomod's status. That status includes the scope's serial number, so
don't post its output.

## Command line

```
dsomod_web.py SCOPE wave                      a summary of the record
dsomod_web.py SCOPE wave --csv rec.csv        the record as CSV (time, volts)
dsomod_web.py SCOPE wave --raw rec.bin        phoenix's own record file
dsomod_web.py SCOPE screenshot screen.png
dsomod_web.py SCOPE scpi ":TIMebase:SCALe?" ":CHANnel1:SCALe?"
dsomod_web.py SCOPE meas -c 1 FREQuency VPP RMS
dsomod_web.py SCOPE key run
dsomod_web.py SCOPE arb status
dsomod_web.py SCOPE arb read 2 arb2.csv
dsomod_web.py SCOPE arb write 2 wave.csv --name "my wave"
dsomod_web.py SCOPE la                        the logic analyzer
dsomod_web.py SCOPE la capture -r 4M -n 2M -t 7f -o spi.sr
dsomod_web.py SCOPE spectrum                  the spectrum analyzer's settings and results
dsomod_web.py SCOPE spectrum set MODE ch1 CENTER 10M SPAN 2M
dsomod_web.py SCOPE spectrum trace spec.csv   its traces as CSV
```

## Examples

| Script | What it does |
|---|---|
| [examples/spectrum.py](examples/spectrum.py) | the strongest frequencies of a channel (needs numpy) |
| [examples/log_meas.py](examples/log_meas.py) | phoenix's measurements to CSV once a second |
| [examples/arb_harmonics.py](examples/arb_harmonics.py) | a sum of harmonics into an ARB slot |

## Several scopes

[`dsomod_multi.py`](dsomod_multi.py) (experimental) works several scopes at once:
`status`, `same` (set the others like the first), `single` (arm all, wait for every
trigger, read every record) and `read`, with `--align CH` to put the records on one time
axis through a signal that every scope sees on channel CH. There is no shared clock or
trigger: see [docs/EXPERIMENTAL.md](../../../docs/EXPERIMENTAL.md#several-scopes).
`python3 -I test_multi.py` tests it without a scope.

## Limits

- Each record read pauses the scope's acquisition and its screen for a moment. The scope
  keeps reads at least 0.5 s apart.
- `wave()` holds the whole answer in memory as Python lists. For a few million samples,
  use `wave_raw()` and numpy instead.
- Tested against the dsomod emulator (QEMU, 4K-point records). It has not been tested on
  a real scope yet.
